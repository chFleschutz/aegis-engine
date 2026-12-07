module;
#include <cassert>

module aegis.render_graph;
import std;
import aegis.core;
import aegis.rhi;

namespace aegis::render_graph
{
namespace
{
// Per-frame copies start on this boundary; generous, since shaders reach them by address.
constexpr std::size_t perFrameAlignment{ 256 };
}

ResourcePool::ResourcePool(rhi::Device& device, const ResourceDeclarations& declarations, rhi::Extent2D output,
    std::uint32_t framesInFlight) :
    m_device{ device },
    m_declarations{ declarations },
    m_output{ output },
    m_framesInFlight{ framesInFlight }
{
    assert(framesInFlight > 0 && "A frame graph needs at least one frame in flight");
}

ResourcePool::~ResourcePool()
{
    for (const auto& created : m_created)
    {
        if (const auto* texture = std::get_if<CreatedTexture>(&created))
        {
            for (const auto& views : texture->mipViews)
            {
                for (const auto view : views)
                    m_device.free(view);
            }
            for (const auto& image : texture->textures)
            {
                if (image.image.isValid())
                    rhi::freeTexture(m_device, image);
            }
        }
        else if (const auto* buffer = std::get_if<CreatedBuffer>(&created))
        {
            m_device.free(buffer->buffer);
        }
    }
}

auto ResourcePool::actual(ResourceId handle) const -> std::uint32_t
{
    assert(handle.index < m_targets.size() && "Invalid frame graph resource handle, or used before compile");
    return m_targets[handle.index];
}

auto ResourcePool::textureAt(std::uint32_t entry, bool previous) const -> const rhi::Texture&
{
    if (const auto* imported = std::get_if<ImportedTexture>(&m_created[entry]))
    {
        assert(imported->texture && "Imported frame graph texture is not bound (FrameGraph::bind)");
        return *imported->texture;
    }
    const auto* created = std::get_if<CreatedTexture>(&m_created[entry]);
    assert(created && "Frame graph resource is not a texture");
    return created->textures[imageIndex(*created, previous)];
}

auto ResourcePool::imageIndex(const CreatedTexture& created, bool previous) const -> std::size_t
{
    if (created.lifetime != Lifetime::History)
        return 0;
    const auto current = m_frame % 2;
    return previous ? 1 - current : current;
}

auto ResourcePool::mipView(ResourceId handle, std::uint32_t mip) const -> rhi::ImageViewHandle
{
    const auto* created = std::get_if<CreatedTexture>(&m_created[actual(handle)]);
    assert(created && "Frame graph resource is not a texture the graph creates");
    const auto& views = created->mipViews[imageIndex(*created, m_previous[handle.index])];
    assert(mip < views.size() && "The frame graph texture has no view of this mip (it has one mip, or fewer than 'mip')");
    return views[mip];
}

auto ResourcePool::updateMipViews(std::uint32_t entry) -> std::expected<void, Error>
{
    auto& created = std::get<CreatedTexture>(m_created[entry]);
    const auto& declared = m_declarations.entries()[entry];
    if (std::get<TextureDesc>(declared.info).mipLevels <= 1)
        return {};
    for (std::size_t i = 0; i < (created.lifetime == Lifetime::History ? 2u : 1u); ++i)
    {
        const auto& image = m_device.get(created.textures[i].image);
        auto& views = created.mipViews[i];
        // A recreated image can have fewer mips than the old one (a tiny extent clamps the chain).
        while (views.size() > image.mipLevels())
        {
            m_device.free(views.back());
            views.pop_back();
        }
        for (std::uint32_t mip = 0; mip < image.mipLevels(); ++mip)
        {
            const auto name = std::format("{}Mip{}", declared.name, mip);
            const rhi::ImageView::Desc desc{
                .name = name,
                .range = { .baseMipLevel = mip, .mipLevelCount = 1 },
                .usage = created.usage,
            };
            auto view = mip < views.size() ? m_device.replace(views[mip], created.textures[i].image, desc)
                                           : m_device.createImageView(created.textures[i].image, desc);
            if (!view)
                return makeError(ErrorCode::ResourceCreationFailed,
                    std::format("Failed to create a mip view of frame graph texture '{}'", declared.name), view.error());
            if (mip == views.size())
                views.push_back(*view);
        }
    }
    return {};
}

auto ResourcePool::texture(ResourceId handle) const -> const rhi::Texture&
{
    return textureAt(actual(handle), m_previous[handle.index]);
}

auto ResourcePool::isFreshAt(std::uint32_t entry) const -> bool
{
    const auto* created = std::get_if<CreatedTexture>(&m_created[entry]);
    return created && created->lifetime != Lifetime::Frame && created->fresh;
}

auto ResourcePool::isFresh(ResourceId handle) const -> bool
{
    return isFreshAt(actual(handle));
}

auto ResourcePool::beginFrame(std::uint32_t frameIndex) -> void
{
    assert(frameIndex < m_framesInFlight && "Frame index out of range: it picks one of the frames in flight");
    m_frameIndex = frameIndex;
    for (auto& created : m_created)
    {
        auto* buffer = std::get_if<CreatedBuffer>(&created);
        if (!buffer || buffer->memory != rhi::MemoryUsage::CpuRead)
            continue;
        buffer->hostCopy.resize(buffer->size);
        m_device.get(buffer->buffer).read(buffer->hostCopy.data(), buffer->size, buffer->stride * frameIndex);
    }
}

auto ResourcePool::endFrame() -> void
{
    m_frameIndex.reset();
    for (auto& created : m_created)
    {
        if (auto* texture = std::get_if<CreatedTexture>(&created))
            texture->fresh = false;
    }
    ++m_frame;
}

auto ResourcePool::bind(ResourceId handle, const rhi::Texture& texture) -> void
{
    auto* imported = std::get_if<ImportedTexture>(&m_created[actual(handle)]);
    assert(imported && "Frame graph resource is not an imported texture");
    imported->texture = texture;
}

auto ResourcePool::bind(ResourceId handle, rhi::ImageViewHandle view) -> void
{
    bind(handle, rhi::Texture{ .image = {}, .view = view });
}

auto ResourcePool::bind(ResourceId handle, rhi::BufferHandle buffer) -> void
{
    auto* imported = std::get_if<ImportedBuffer>(&m_created[actual(handle)]);
    assert(imported && "Frame graph resource is not an imported buffer");
    imported->buffer = buffer;
}

auto ResourcePool::storageDescriptor(ResourceId handle) const -> rhi::StorageImageDescriptor
{
    return *m_device.get(texture(handle).view).storageDescriptor();
}

auto ResourcePool::format(ResourceId handle) const -> rhi::Format
{
    const auto& info = m_declarations.entries()[actual(handle)].info;
    if (const auto* imported = std::get_if<ImportedTextureDesc>(&info))
        return imported->format;
    const auto* desc = std::get_if<TextureDesc>(&info);
    assert(desc && "Frame graph resource is not a texture");
    return desc->format;
}

auto ResourcePool::extent(ResourceId handle) const -> rhi::Extent2D
{
    const auto& found = texture(handle);
    // An imported image bound by its view alone (a swapchain image) has no image handle.
    if (!found.image.isValid())
        return m_device.get(found.view).extent().toExtent2D();
    return m_device.get(found.image).extent().toExtent2D();
}

auto ResourcePool::buffer(ResourceId handle) const -> const rhi::Buffer&
{
    if (const auto* imported = std::get_if<ImportedBuffer>(&m_created[actual(handle)]))
    {
        assert(imported->buffer && "Imported frame graph buffer is not bound (FrameGraph::bind)");
        return m_device.get(*imported->buffer);
    }
    const auto* created = std::get_if<CreatedBuffer>(&m_created[actual(handle)]);
    assert(created && "Frame graph resource is not a buffer");
    return m_device.get(created->buffer);
}

auto ResourcePool::bufferOffset(ResourceId handle) const -> std::size_t
{
    assert(m_frameIndex && "Per-frame buffer lookups are valid only while FrameGraph::execute records a frame");
    if (std::holds_alternative<ImportedBuffer>(m_created[actual(handle)]))
        return 0;
    const auto* created = std::get_if<CreatedBuffer>(&m_created[actual(handle)]);
    assert(created && "Frame graph resource is not a buffer");
    return created->stride * *m_frameIndex;
}

auto ResourcePool::bufferAddress(ResourceId handle) const -> rhi::DeviceAddress
{
    return buffer(handle).deviceAddress() + bufferOffset(handle);
}

auto ResourcePool::write(ResourceId handle, std::span<const std::byte> data, std::size_t offset) const -> void
{
    const auto copyOffset = bufferOffset(handle); // Asserts outside a recorded frame, even with nothing to write
    if (data.empty())
        return;
    buffer(handle).write(data.data(), data.size(), copyOffset + offset);
}

auto ResourcePool::read(ResourceId handle) const -> std::span<const std::byte>
{
    std::ignore = bufferOffset(handle); // Asserts outside a recorded frame
    const auto* created = std::get_if<CreatedBuffer>(&m_created[actual(handle)]);
    assert(created && created->memory == rhi::MemoryUsage::CpuRead && "Frame graph buffer is not declared with access::hostRead");
    return created->hostCopy;
}

auto ResourcePool::bufferSize(ResourceId handle) const -> std::size_t
{
    if (std::holds_alternative<ImportedBuffer>(m_created[actual(handle)]))
        return buffer(handle).size();
    const auto* created = std::get_if<CreatedBuffer>(&m_created[actual(handle)]);
    assert(created && "Frame graph resource is not a buffer");
    return created->size;
}

auto ResourcePool::resizeBuffer(ResourceId handle, std::size_t size) -> std::expected<void, Error>
{
    const auto target = actual(handle);
    auto* created = std::get_if<CreatedBuffer>(&m_created[target]);
    const auto* desc = std::get_if<BufferDesc>(&m_declarations.entries()[target].info);
    assert(desc && created && "Frame graph resource is not a created buffer");

    auto resized = createBuffer(m_declarations.entries()[target].name, { .size = size, .perFrame = desc->perFrame },
        created->usage, created->memory);
    if (!resized)
        return std::unexpected{ resized.error() };

    m_device.free(created->buffer);
    *created = *resized;
    if (created->memory == rhi::MemoryUsage::CpuRead)
        created->hostCopy.assign(created->size, std::byte{ 0 }); // What read returns until the next frame: the new buffer's zeros
    return {};
}

auto ResourcePool::createBuffer(const std::string& name, const BufferDesc& desc, rhi::BufferUsage usage,
    rhi::MemoryUsage memory) const -> std::expected<CreatedBuffer, Error>
{
    const auto stride = desc.perFrame ? core::alignTo(desc.size, perFrameAlignment) : 0;
    auto buffer = m_device.createBuffer({
        .name = name,
        .size = desc.perFrame ? stride * m_framesInFlight : desc.size,
        .usage = usage,
        .memory = memory,
    });
    if (!buffer)
        return makeError(ErrorCode::ResourceCreationFailed, std::format("Failed to create frame graph buffer '{}'", name), buffer.error());
    if (memory == rhi::MemoryUsage::CpuRead)
    {
        // Read from the host before the GPU first wrote it: zeros, not whatever the memory held.
        const auto& created = m_device.get(*buffer);
        const std::vector<std::byte> zeros(created.size());
        created.write(zeros.data(), zeros.size());
    }
    return CreatedBuffer{ .buffer = *buffer, .stride = stride, .usage = usage, .memory = memory, .size = desc.size };
}

auto ResourcePool::textureDesc(std::uint32_t entry, rhi::ImageUsage usage) const -> rhi::Texture::Desc
{
    const auto& declared = m_declarations.entries()[entry];
    const auto& desc = std::get<TextureDesc>(declared.info);
    return {
        .name = declared.name,
        .extent = rhi::Extent3D{ detail::textureExtent(desc, declared.scope ? scopeExtent(*declared.scope) : m_output) },
        .format = desc.format,
        .usage = usage,
        .mipLevels = desc.mipLevels,
    };
}

auto ResourcePool::scopeExtent(std::uint32_t scope) const -> rhi::Extent2D
{
    assert(scope < m_scopeExtents.size() && "Invalid frame graph scope, or used before compile");
    return m_scopeExtents[scope].value_or(m_output);
}

auto ResourcePool::resize(rhi::Extent2D output) -> std::expected<void, Error>
{
    m_output = output;
    // Textures of a scope with an extent of its own don't follow the output.
    return recreateFollowing([this](std::optional<std::uint32_t> scope) { return !scope || !m_scopeExtents[*scope]; });
}

auto ResourcePool::resize(std::uint32_t scope, rhi::Extent2D extent) -> std::expected<void, Error>
{
    assert(scope < m_scopeExtents.size() && "Invalid frame graph scope, or used before compile");
    m_scopeExtents[scope] = extent;
    return recreateFollowing([scope](std::optional<std::uint32_t> of) { return of == scope; });
}

auto ResourcePool::recreateFollowing(const std::function<bool(std::optional<std::uint32_t>)>& inScope) -> std::expected<void, Error>
{
    for (std::uint32_t i = 0; i < m_created.size(); ++i)
    {
        auto* created = std::get_if<CreatedTexture>(&m_created[i]);
        const auto& entry = m_declarations.entries()[i];
        if (!created || !detail::followsOutput(std::get<TextureDesc>(entry.info)) || !inScope(entry.scope))
            continue;
        for (std::size_t image = 0; image < (created->lifetime == Lifetime::History ? 2u : 1u); ++image)
        {
            if (auto recreated = rhi::recreateTexture(m_device, created->textures[image], textureDesc(i, created->usage)); !recreated)
                return makeError(ErrorCode::ResourceCreationFailed,
                    std::format("Failed to recreate frame graph texture '{}'", m_declarations.entries()[i].name), recreated.error());
        }
        if (auto views = updateMipViews(i); !views)
            return views;
        created->fresh = true; // The new images hold nothing of the previous frame
    }
    return {};
}

auto ResourcePool::createResources(const GraphPlan& plan) -> std::expected<void, Error>
{
    const auto entries = m_declarations.entries();
    m_targets.clear();
    m_previous.clear();
    for (const auto& planned : plan.entries)
    {
        m_targets.push_back(planned.target);
        m_previous.push_back(planned.previous);
    }
    m_scopeExtents.clear();
    for (const auto& scope : m_declarations.scopes())
        m_scopeExtents.push_back(scope.extent);
    m_created.resize(entries.size());
    for (std::uint32_t i = 0; i < entries.size(); ++i)
    {
        const auto& entry = entries[i];
        if (const auto* desc = std::get_if<TextureDesc>(&entry.info))
        {
            // Stored image by image, so the destructor frees the first of a pair whose second failed.
            auto& created = m_created[i].emplace<CreatedTexture>(CreatedTexture{ .lifetime = desc->lifetime, .usage = plan.entries[i].imageUsage });
            for (std::size_t image = 0; image < (desc->lifetime == Lifetime::History ? 2u : 1u); ++image)
            {
                auto texture = rhi::createTexture(m_device, textureDesc(i, plan.entries[i].imageUsage));
                if (!texture)
                    return makeError(ErrorCode::ResourceCreationFailed, std::format("Failed to create frame graph texture '{}'", entry.name), texture.error());
                created.textures[image] = *texture;
            }
            if (auto views = updateMipViews(i); !views)
                return views;
        }
        else if (std::holds_alternative<ImportedTextureDesc>(entry.info))
        {
            m_created[i] = ImportedTexture{};
        }
        else if (std::holds_alternative<ImportedBufferDesc>(entry.info))
        {
            m_created[i] = ImportedBuffer{};
        }
        else if (const auto* desc = std::get_if<BufferDesc>(&entry.info))
        {
            auto buffer = createBuffer(entry.name, *desc,
                rhi::BufferUsage::Storage | rhi::BufferUsage::ShaderDeviceAddress | plan.entries[i].bufferUsage,
                plan.entries[i].hostWritten ? rhi::MemoryUsage::CpuWrite
                : plan.entries[i].hostRead  ? rhi::MemoryUsage::CpuRead
                                            : rhi::MemoryUsage::GpuOnly);
            if (!buffer)
                return std::unexpected{ buffer.error() };
            m_created[i] = *buffer;
        }
    }
    return {};
}
}
