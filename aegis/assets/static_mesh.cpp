module aegis.assets;
import std;
import :upload;
import aegis.core;
import aegis.rhi;

namespace aegis::assets
{
namespace
{
struct BufferSource
{
    std::string_view label;
    std::span<const std::byte> bytes;
    rhi::BufferUsage extraUsage{ rhi::BufferUsage::None };
};
}

extern "C++" // StaticMesh is attached to the global module (aegis.assets.data, :asset_types)
{
auto StaticMesh::create(rhi::Device& device, const MeshData& data, std::string_view name)
    -> std::expected<std::shared_ptr<StaticMesh>, Error>
{
    if (data.vertices.empty() || data.indices.empty() || data.meshlets.empty())
        return makeError(ErrorCode::InvalidData, std::format("Mesh '{}' has no vertices, indices or meshlets", name));
    if (!data.skinWeights.empty() && data.skinWeights.size() != data.vertices.size())
        return makeError(ErrorCode::InvalidData, std::format("Mesh '{}' has {} skin weights for {} vertices", name, data.skinWeights.size(), data.vertices.size()));

    std::array<BufferSource, BufferCount> sources{
        BufferSource{ "Vertices", std::as_bytes(std::span{ data.vertices }) },
        BufferSource{ "Indices", std::as_bytes(std::span{ data.indices }), rhi::BufferUsage::Index },
        BufferSource{ "Meshlets", std::as_bytes(std::span{ data.meshlets }) },
        BufferSource{ "MeshletVertices", std::as_bytes(std::span{ data.meshletVertices }) },
        BufferSource{ "MeshletPrimitives", std::as_bytes(std::span{ data.meshletPrimitives }) },
        BufferSource{ "MeshData", {} }, // Filled below, once the other addresses are known
    };

    std::array<rhi::BufferHandle, BufferCount> buffers{};
    std::size_t created{ 0 };
    const auto freeCreated = [&] {
        for (std::size_t i = 0; i < created; ++i)
            device.free(buffers[i]);
    };

    // The primitive stream is bytes; round every size up so copies stay 4-byte aligned.
    for (; created < BufferCount; ++created)
    {
        const auto& source = sources[created];
        const auto size = created == MeshDataBlock ? sizeof(GpuData) : core::alignTo(source.bytes.size(), 4);
        auto buffer = device.createBuffer({
            .name = std::format("{}{}", name, source.label),
            .size = size,
            .usage = rhi::BufferUsage::Storage | rhi::BufferUsage::ShaderDeviceAddress |
                     rhi::BufferUsage::TransferDst | source.extraUsage,
            .memory = rhi::MemoryUsage::GpuOnly,
        });
        if (!buffer)
        {
            freeCreated();
            return makeError(buffer.error(), std::format("Failed to create {} buffer of mesh '{}'", source.label, name));
        }
        buffers[created] = *buffer;
    }

    const GpuData gpuData{
        .vertices = device.get(buffers[Vertices]).deviceAddress(),
        .indices = device.get(buffers[Indices]).deviceAddress(),
        .meshlets = device.get(buffers[Meshlets]).deviceAddress(),
        .meshletVertices = device.get(buffers[MeshletVertices]).deviceAddress(),
        .meshletPrimitives = device.get(buffers[MeshletPrimitives]).deviceAddress(),
        .vertexCount = static_cast<std::uint32_t>(data.vertices.size()),
        .indexCount = static_cast<std::uint32_t>(data.indices.size()),
        .meshletCount = static_cast<std::uint32_t>(data.meshlets.size()),
        .bounds = data.bounds,
    };
    sources[MeshDataBlock].bytes = std::as_bytes(std::span{ &gpuData, 1 });

    for (std::size_t i = 0; i < BufferCount; ++i)
    {
        // An unaligned tail (the byte-sized primitive stream) is uploaded padded with zeros.
        auto bytes = sources[i].bytes;
        std::vector<std::byte> padded;
        if (bytes.size() % 4 != 0)
        {
            padded.assign(bytes.begin(), bytes.end());
            padded.resize(core::alignTo(bytes.size(), 4));
            bytes = padded;
        }

        if (auto uploaded = detail::uploadBlocking(device, buffers[i], bytes); !uploaded)
        {
            freeCreated();
            return makeError(uploaded.error(), std::format("Failed to upload {} of mesh '{}'", sources[i].label, name));
        }
    }

    std::optional<rhi::BufferHandle> skinWeights;
    if (!data.skinWeights.empty())
    {
        const auto bytes = std::as_bytes(std::span{ data.skinWeights });
        auto buffer = device.createBuffer({
            .name = std::format("{}SkinWeights", name),
            .size = bytes.size(),
            .usage = rhi::BufferUsage::Storage | rhi::BufferUsage::ShaderDeviceAddress | rhi::BufferUsage::TransferDst,
            .memory = rhi::MemoryUsage::GpuOnly,
        });
        if (!buffer)
        {
            freeCreated();
            return makeError(buffer.error(), std::format("Failed to create SkinWeights buffer of mesh '{}'", name));
        }
        if (auto uploaded = detail::uploadBlocking(device, *buffer, bytes); !uploaded)
        {
            device.free(*buffer);
            freeCreated();
            return makeError(uploaded.error(), std::format("Failed to upload SkinWeights of mesh '{}'", name));
        }
        skinWeights = *buffer;
    }

    return std::shared_ptr<StaticMesh>{ new StaticMesh{ device, buffers, skinWeights, gpuData } };
}

StaticMesh::StaticMesh(rhi::Device& device, std::array<rhi::BufferHandle, BufferCount> buffers, std::optional<rhi::BufferHandle> skinWeights,
    const GpuData& gpuData) :
    m_device{ device },
    m_buffers{ buffers },
    m_skinWeights{ skinWeights },
    m_gpuData{ gpuData }
{
}

StaticMesh::~StaticMesh()
{
    for (const auto buffer : m_buffers)
        m_device.free(buffer);
    if (m_skinWeights)
        m_device.free(*m_skinWeights);
}

auto StaticMesh::skinWeightsAddress() const -> rhi::DeviceAddress
{
    return m_skinWeights ? m_device.get(*m_skinWeights).deviceAddress() : 0;
}

auto StaticMesh::meshDataAddress() const -> rhi::DeviceAddress
{
    return m_device.get(m_buffers[MeshDataBlock]).deviceAddress();
}
}
}
