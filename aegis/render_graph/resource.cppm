module;
#include <cassert>

export module aegis.render_graph:resource;
import std;
import aegis.rhi;

export namespace aegis::render_graph
{
/// @brief The kind of a pass's access to a graph resource. Sampled, StorageRead, StorageWrite and DepthRead name the
///        shader stages that access the resource in an Access; the other kinds take none.
enum class Usage
{
    ColorAttachment, // Image, written as a color attachment
    DepthAttachment, // Image, depth tested and written
    DepthRead,       // Image, depth tested only (read-only attachment); with stages, also sampled by those stages
    Sampled,         // Image, sampled by the stages
    StorageRead,     // Image or buffer, read as storage by the stages
    StorageWrite,    // Image or buffer, written (and read) as storage by the stages
    ShaderRead,      // Buffer, read through its device address by any shader stage
    IndirectRead,    // Buffer, read as indirect draw arguments
    TransferSrc,     // Image or buffer, copied or blitted from
    TransferDst,     // Image or buffer, copied, blitted or filled into
    HostWrite,       // Buffer, written by the CPU through its mapping; no GPU access
    HostRead,        // Per-frame buffer, read by the CPU through its mapping after the GPU wrote it (ResourcePool::read)
};
}

export namespace aegis::render_graph::detail
{
/// @brief Whether an access of this kind names shader stages (Access::stages).
[[nodiscard]] constexpr auto takesStages(Usage usage) noexcept -> bool
{
    return usage == Usage::Sampled || usage == Usage::StorageRead || usage == Usage::StorageWrite || usage == Usage::DepthRead;
}
}

export namespace aegis::render_graph
{
/// @brief How a pass accesses a graph resource: the kind and the shader stages that access it. Determines the
///        barriers between passes and, merged over all accesses, the usage flags the resource is created with.
///        The constants in render_graph::access name the common ones.
struct Access
{
    Usage usage;
    /// @brief Sampled, StorageRead and StorageWrite: the stages accessing the resource, at least one. DepthRead: the
    ///        stages that also sample the depth image, or none for a plain read-only attachment. Other kinds: none.
    rhi::ShaderStage stages;
    /// @brief ColorAttachment and DepthAttachment: the one layer of a texture the graph creates that the pass writes,
    ///        through that layer's view (ResourcePool::attachmentView); none: the whole image. Other kinds: none.
    ///        Barriers still cover the whole image: its state is tracked as one, so passes that each write one layer
    ///        run one after another, with a barrier between them.
    std::optional<std::uint32_t> layer;

    constexpr Access(Usage kind, rhi::ShaderStage shaderStages, std::optional<std::uint32_t> attachmentLayer = std::nullopt) noexcept :
        usage{ kind },
        stages{ shaderStages },
        layer{ attachmentLayer }
    {
        assert((detail::takesStages(kind) || shaderStages == rhi::ShaderStage::None) && "This frame graph access kind takes no shader stages");
        assert((kind == Usage::DepthRead || !detail::takesStages(kind) || shaderStages != rhi::ShaderStage::None) && "This frame graph access kind needs shader stages");
        assert((!attachmentLayer || kind == Usage::ColorAttachment || kind == Usage::DepthAttachment) && "Only an attachment write names one layer of a frame graph texture");
    }

    /// @brief The same access, to the layer 'attachmentLayer' alone: access::depthAttachment.onLayer(2).
    [[nodiscard]] constexpr auto onLayer(std::uint32_t attachmentLayer) const noexcept -> Access
    {
        return Access{ usage, stages, attachmentLayer };
    }

    auto operator==(const Access&) const -> bool = default;
};

/// @brief The accesses passes commonly declare. A pass needing another combination of stages writes the Access,
///        e.g. Access{ Usage::Sampled, rhi::ShaderStage::Fragment | rhi::ShaderStage::Compute }.
namespace access
{
inline constexpr Access colorAttachment{ Usage::ColorAttachment, rhi::ShaderStage::None };
inline constexpr Access depthAttachment{ Usage::DepthAttachment, rhi::ShaderStage::None };
/// @brief A read-only depth attachment no shader samples.
inline constexpr Access depthRead{ Usage::DepthRead, rhi::ShaderStage::None };
inline constexpr Access sampledFragment{ Usage::Sampled, rhi::ShaderStage::Fragment };
inline constexpr Access sampledCompute{ Usage::Sampled, rhi::ShaderStage::Compute };
/// @brief Only on a device with mesh shaders.
inline constexpr Access sampledTask{ Usage::Sampled, rhi::ShaderStage::Task };
inline constexpr Access storageReadCompute{ Usage::StorageRead, rhi::ShaderStage::Compute };
inline constexpr Access storageWriteCompute{ Usage::StorageWrite, rhi::ShaderStage::Compute };
inline constexpr Access shaderRead{ Usage::ShaderRead, rhi::ShaderStage::None };
inline constexpr Access indirectRead{ Usage::IndirectRead, rhi::ShaderStage::None };
inline constexpr Access transferSrc{ Usage::TransferSrc, rhi::ShaderStage::None };
inline constexpr Access transferDst{ Usage::TransferDst, rhi::ShaderStage::None };
inline constexpr Access hostWrite{ Usage::HostWrite, rhi::ShaderStage::None };
inline constexpr Access hostRead{ Usage::HostRead, rhi::ShaderStage::None };
}

/// @brief A resource declaration of one pass: an entry in the ResourcePool.
struct ResourceId
{
    static constexpr std::uint32_t invalid{ std::numeric_limits<std::uint32_t>::max() };

    std::uint32_t index{ invalid };

    [[nodiscard]] auto isValid() const noexcept -> bool { return index != invalid; }
    auto operator==(const ResourceId&) const -> bool = default;
};

/// @brief How long a graph texture keeps its contents.
enum class Lifetime
{
    /// @brief Produced anew every frame: its first access discards what the frame before left.
    Frame,
    /// @brief A persistent texture: one image whose contents survive the frame. Its first access each frame
    ///        synchronizes with its last access of the frame before.
    Persistent,
    /// @brief A history pair: two images swapped every frame. Passes write the current one and read the
    ///        previous frame's through ResourceDeclarations::addHistoryReference.
    History,
};

struct TextureDesc
{
    rhi::Format format;
    /// @brief {0, 0}: relative to the output (the renderer's extent), 'outputScale' times it, recreated
    ///        by FrameGraph::resized. Otherwise a fixed size.
    rhi::Extent2D extent{ 0, 0 };
    /// @brief The fraction of the output extent a texture without an extent has, e.g. 0.5 for half
    ///        resolution. Ignored with a fixed extent.
    float outputScale{ 1.0f };
    std::uint32_t mipLevels{ 1 };
    /// @brief More than one: an array texture. Its view (ResourcePool::texture) is Dim2DArray, at any layer count, and
    ///        it has a view of each layer (ResourcePool::layerView) for the passes that write one (Access::layer); so
    ///        does a texture with one layer that a declaration names a layer of. FrameGraph::resizeTexture changes the
    ///        count at run time, and a resize to several layers makes any texture an array texture from then on.
    std::uint32_t arrayLayers{ 1 };
    /// @brief Usage beyond what the graph accesses imply, e.g. Sampled for mips a pass samples itself.
    rhi::ImageUsage usage{ rhi::ImageUsage::None };
    /// @brief Persistent and History textures are fresh (ResourcePool::isFresh) until a frame has run with
    ///        them: in the first frame, after a resize recreated them and after a graph rebuild.
    Lifetime lifetime{ Lifetime::Frame };
};

struct BufferDesc
{
    std::size_t size;
    /// @brief One copy per frame in flight, so a frame's writes never race the GPU reading the
    ///        previous frame's. Needed for anything the CPU writes every frame.
    bool perFrame{ false };
};

/// @brief An imported texture: an image owned outside the graph, bound with FrameGraph::bind before a frame.
struct ImportedTextureDesc
{
    rhi::Format format;
    /// @brief How the image was last accessed when the frame starts; none: its contents are discarded.
    std::optional<Access> before;
    /// @brief The access the graph leaves the image ready for when the frame ends.
    Access after;
};

/// @brief An imported buffer: a buffer owned outside the graph, bound with FrameGraph::bind before a frame.
struct ImportedBufferDesc
{
    /// @brief How the buffer was last accessed when the frame starts; none: nothing to wait for.
    std::optional<Access> before;
    /// @brief The access that follows the frame; none: nothing the frame's writes must be visible to.
    std::optional<Access> after;
};
}

export namespace aegis::render_graph::detail
{
/// @brief Whether the texture's size follows the output, rather than being fixed.
[[nodiscard]] constexpr auto followsOutput(const TextureDesc& desc) noexcept -> bool
{
    return desc.extent == rhi::Extent2D{ 0, 0 };
}

/// @brief The texture's extent for an output of 'output': the declared one, or the scaled output rounded
///        down and at least one texel in each dimension.
[[nodiscard]] constexpr auto textureExtent(const TextureDesc& desc, rhi::Extent2D output) noexcept -> rhi::Extent2D
{
    if (!followsOutput(desc))
        return desc.extent;
    const auto scaled = [&](std::uint32_t size) {
        return std::max(1u, static_cast<std::uint32_t>(static_cast<double>(size) * static_cast<double>(desc.outputScale)));
    };
    return { scaled(output.x), scaled(output.y) };
}

[[nodiscard]] constexpr auto isWrite(Usage usage) noexcept -> bool
{
    switch (usage)
    {
    case Usage::ColorAttachment:
    case Usage::DepthAttachment:
    case Usage::StorageWrite:
    case Usage::TransferDst:
    case Usage::HostWrite:
        return true;
    case Usage::DepthRead:
    case Usage::Sampled:
    case Usage::StorageRead:
    case Usage::ShaderRead:
    case Usage::IndirectRead:
    case Usage::TransferSrc:
    case Usage::HostRead:
        return false;
    }
    return false;
}

/// @brief The image layout a usage needs, as a class; equal classes need no layout transition.
enum class LayoutClass
{
    Attachment,
    ReadOnly,
    General,
    TransferSrc,
    TransferDst,
    None, // Buffer-only usages
};

[[nodiscard]] constexpr auto layoutClass(Usage usage) noexcept -> LayoutClass
{
    switch (usage)
    {
    case Usage::ColorAttachment:
    case Usage::DepthAttachment:
        return LayoutClass::Attachment;
    case Usage::DepthRead:
    case Usage::Sampled:
        return LayoutClass::ReadOnly;
    case Usage::StorageRead:
    case Usage::StorageWrite:
        return LayoutClass::General;
    case Usage::TransferSrc:
        return LayoutClass::TransferSrc;
    case Usage::TransferDst:
        return LayoutClass::TransferDst;
    case Usage::ShaderRead:
    case Usage::IndirectRead:
    case Usage::HostWrite:
    case Usage::HostRead:
        return LayoutClass::None;
    }
    return LayoutClass::None;
}

[[nodiscard]] constexpr auto toResourceState(Access access) noexcept -> rhi::ResourceState
{
    switch (access.usage)
    {
    case Usage::ColorAttachment: return rhi::ResourceState::colorAttachment;
    case Usage::DepthAttachment: return rhi::ResourceState::depthWrite;
    case Usage::DepthRead: return rhi::ResourceState::depthRead(access.stages);
    case Usage::Sampled: return rhi::ResourceState::shaderRead(access.stages);
    case Usage::StorageRead: return rhi::ResourceState::storageRead(access.stages);
    case Usage::StorageWrite: return rhi::ResourceState::storageWrite(access.stages);
    case Usage::ShaderRead: return rhi::ResourceState::shaderRead(rhi::ShaderStage::All);
    case Usage::IndirectRead: return rhi::ResourceState::indirectRead;
    case Usage::TransferSrc: return rhi::ResourceState::copySrc;
    case Usage::TransferDst: return rhi::ResourceState::copyDst;
    case Usage::HostWrite: return rhi::ResourceState::unknown; // Never part of a barrier
    case Usage::HostRead: return rhi::ResourceState::hostRead;
    }
    return rhi::ResourceState::unknown;
}

[[nodiscard]] constexpr auto toImageUsage(Usage usage) noexcept -> rhi::ImageUsage
{
    switch (usage)
    {
    case Usage::ColorAttachment: return rhi::ImageUsage::ColorAttachment;
    case Usage::DepthAttachment:
    case Usage::DepthRead: return rhi::ImageUsage::DepthStencilAttachment;
    case Usage::Sampled: return rhi::ImageUsage::Sampled;
    case Usage::StorageRead:
    case Usage::StorageWrite: return rhi::ImageUsage::Storage;
    case Usage::TransferSrc: return rhi::ImageUsage::TransferSrc;
    case Usage::TransferDst: return rhi::ImageUsage::TransferDst;
    case Usage::ShaderRead:
    case Usage::IndirectRead:
    case Usage::HostWrite:
    case Usage::HostRead: return rhi::ImageUsage::None;
    }
    return rhi::ImageUsage::None;
}

[[nodiscard]] constexpr auto toBufferUsage(Usage usage) noexcept -> rhi::BufferUsage
{
    switch (usage)
    {
    case Usage::IndirectRead: return rhi::BufferUsage::Indirect;
    case Usage::TransferSrc: return rhi::BufferUsage::TransferSrc;
    case Usage::TransferDst: return rhi::BufferUsage::TransferDst;
    case Usage::ColorAttachment:
    case Usage::DepthAttachment:
    case Usage::DepthRead:
    case Usage::Sampled:
    case Usage::StorageRead:
    case Usage::StorageWrite:
    case Usage::ShaderRead:
    case Usage::HostWrite:
    case Usage::HostRead: return rhi::BufferUsage::None;
    }
    return rhi::BufferUsage::None;
}
}

export namespace aegis::render_graph::detail
{
/// @brief The enumerator's name, e.g. "ColorAttachment".
[[nodiscard]] constexpr auto usageName(Usage usage) noexcept -> std::string_view
{
    switch (usage)
    {
    case Usage::ColorAttachment: return "ColorAttachment";
    case Usage::DepthAttachment: return "DepthAttachment";
    case Usage::DepthRead: return "DepthRead";
    case Usage::Sampled: return "Sampled";
    case Usage::StorageRead: return "StorageRead";
    case Usage::StorageWrite: return "StorageWrite";
    case Usage::ShaderRead: return "ShaderRead";
    case Usage::IndirectRead: return "IndirectRead";
    case Usage::TransferSrc: return "TransferSrc";
    case Usage::TransferDst: return "TransferDst";
    case Usage::HostWrite: return "HostWrite";
    case Usage::HostRead: return "HostRead";
    }
    return "Unknown";
}

/// @brief The access's kind with its stages or layer, e.g. "Sampled(Fragment|Compute)", "DepthAttachment(layer 2)" or
///        "ColorAttachment", for tools, logs and plan snapshots.
[[nodiscard]] constexpr auto usageName(Access access) -> std::string
{
    std::string name{ usageName(access.usage) };
    if (access.layer) // Only attachments name a layer, and they take no stages
        return std::format("{}(layer {})", name, *access.layer);
    if (access.stages == rhi::ShaderStage::None)
        return name;
    if (access.stages == rhi::ShaderStage::All)
        return name + "(All)";
    constexpr std::array<std::pair<rhi::ShaderStage, std::string_view>, 5> stageNames{ {
        { rhi::ShaderStage::Vertex, "Vertex" },
        { rhi::ShaderStage::Fragment, "Fragment" },
        { rhi::ShaderStage::Compute, "Compute" },
        { rhi::ShaderStage::Task, "Task" },
        { rhi::ShaderStage::Mesh, "Mesh" },
    } };
    char separator = '(';
    for (const auto& [stage, stageName] : stageNames)
    {
        if ((access.stages & stage) == rhi::ShaderStage::None)
            continue;
        name += separator;
        name += stageName;
        separator = '|';
    }
    return name + ")";
}

/// @brief Whether an image can be accessed this way (false for the buffer-only usages).
[[nodiscard]] constexpr auto supportsImage(Usage usage) noexcept -> bool
{
    switch (usage)
    {
    case Usage::ColorAttachment:
    case Usage::DepthAttachment:
    case Usage::DepthRead:
    case Usage::Sampled:
    case Usage::StorageRead:
    case Usage::StorageWrite:
    case Usage::TransferSrc:
    case Usage::TransferDst:
        return true;
    case Usage::ShaderRead:
    case Usage::IndirectRead:
    case Usage::HostWrite:
    case Usage::HostRead:
        return false;
    }
    return false;
}

/// @brief Whether a buffer can be accessed this way (false for the image-only usages).
[[nodiscard]] constexpr auto supportsBuffer(Usage usage) noexcept -> bool
{
    switch (usage)
    {
    case Usage::StorageRead:
    case Usage::StorageWrite:
    case Usage::ShaderRead:
    case Usage::IndirectRead:
    case Usage::TransferSrc:
    case Usage::TransferDst:
    case Usage::HostWrite:
    case Usage::HostRead:
        return true;
    case Usage::ColorAttachment:
    case Usage::DepthAttachment:
    case Usage::DepthRead:
    case Usage::Sampled:
        return false;
    }
    return false;
}
}
