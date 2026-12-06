export module aegis.render_graph:resource;
import std;
import aegis.rhi;

export namespace aegis::render_graph
{
/// @brief How a pass accesses a graph resource. Determines the barriers between passes and, merged
///        over all accesses, the usage flags the resource is created with.
enum class Usage
{
    ColorAttachment, // Image, written as a color attachment
    DepthAttachment, // Image, depth tested and written
    DepthRead,       // Image, depth tested only (read-only attachment)
    SampledFragment, // Image, sampled in a fragment shader
    SampledCompute,  // Image, sampled in a compute shader
    SampledTask,     // Image, sampled in a task shader; only on a device with mesh shaders
    StorageRead,     // Image or buffer, read as storage by a compute shader
    StorageWrite,    // Image or buffer, written as storage by a compute shader
    ShaderRead,      // Buffer, read through its device address by any shader stage
    IndirectRead,    // Buffer, read as indirect draw arguments
    TransferSrc,     // Image or buffer, copied or blitted from
    TransferDst,     // Image or buffer, copied, blitted or filled into
    HostWrite,       // Buffer, written by the CPU through its mapping; no GPU access
    HostRead,        // Per-frame buffer, read by the CPU through its mapping after the GPU wrote it (ResourcePool::read)
};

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
    std::optional<Usage> before;
    /// @brief The access the graph leaves the image ready for when the frame ends.
    Usage after;
};

/// @brief An imported buffer: a buffer owned outside the graph, bound with FrameGraph::bind before a frame.
struct ImportedBufferDesc
{
    /// @brief How the buffer was last accessed when the frame starts; none: nothing to wait for.
    std::optional<Usage> before;
    /// @brief The access that follows the frame; none: nothing the frame's writes must be visible to.
    std::optional<Usage> after;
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
    case Usage::SampledFragment:
    case Usage::SampledCompute:
    case Usage::SampledTask:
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
    case Usage::SampledFragment:
    case Usage::SampledCompute:
    case Usage::SampledTask:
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

[[nodiscard]] constexpr auto toResourceState(Usage usage) noexcept -> rhi::ResourceState
{
    switch (usage)
    {
    case Usage::ColorAttachment: return rhi::ResourceState::colorAttachment;
    case Usage::DepthAttachment: return rhi::ResourceState::depthWrite;
    case Usage::DepthRead: return rhi::ResourceState::depthRead();
    case Usage::SampledFragment: return rhi::ResourceState::shaderRead(rhi::ShaderStage::Fragment);
    case Usage::SampledCompute: return rhi::ResourceState::shaderRead(rhi::ShaderStage::Compute);
    case Usage::SampledTask: return rhi::ResourceState::shaderRead(rhi::ShaderStage::Task);
    case Usage::StorageRead: return rhi::ResourceState::storageRead(rhi::ShaderStage::Compute);
    case Usage::StorageWrite: return rhi::ResourceState::storageWrite(rhi::ShaderStage::Compute);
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
    case Usage::SampledFragment:
    case Usage::SampledCompute:
    case Usage::SampledTask: return rhi::ImageUsage::Sampled;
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
    case Usage::SampledFragment:
    case Usage::SampledCompute:
    case Usage::SampledTask:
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
/// @brief The enumerator's name, e.g. "ColorAttachment", for tools, logs and plan snapshots.
[[nodiscard]] constexpr auto usageName(Usage usage) noexcept -> std::string_view
{
    switch (usage)
    {
    case Usage::ColorAttachment: return "ColorAttachment";
    case Usage::DepthAttachment: return "DepthAttachment";
    case Usage::DepthRead: return "DepthRead";
    case Usage::SampledFragment: return "SampledFragment";
    case Usage::SampledCompute: return "SampledCompute";
    case Usage::SampledTask: return "SampledTask";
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

/// @brief Whether an image can be accessed this way (false for the buffer-only usages).
[[nodiscard]] constexpr auto supportsImage(Usage usage) noexcept -> bool
{
    switch (usage)
    {
    case Usage::ColorAttachment:
    case Usage::DepthAttachment:
    case Usage::DepthRead:
    case Usage::SampledFragment:
    case Usage::SampledCompute:
    case Usage::SampledTask:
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
    case Usage::SampledFragment:
    case Usage::SampledCompute:
    case Usage::SampledTask:
        return false;
    }
    return false;
}
}
