export module aegis.rhi:commands;
import std;
import :common;
import :resource_handle;

export namespace aegis::rhi
{
/// @brief A layout transition of a whole image, or of the mips and layers of a view.
struct ImageTransition
{
    std::variant<ImageHandle, ImageViewHandle> target;
    ResourceState oldState;
    ResourceState newState;
};

/// @brief Orders all memory accesses of state 'before' against later ones of state 'after', ignoring
///        image layouts: the dependency a buffer, which has no layout, needs.
struct MemoryDependency
{
    ResourceState before;
    ResourceState after;
};

struct Attachment
{
    ImageViewHandle imageView;
    AttachmentLoadOp loadOp;
    AttachmentStoreOp storeOp;
    std::optional<ClearValue> clearValue;

    static auto color(ImageViewHandle view, ClearColor clear) -> Attachment;
    static auto colorLoad(ImageViewHandle view) -> Attachment;
    static auto depth(ImageViewHandle view, ClearDepthStencil clear) -> Attachment;
    static auto depthReadOnly(ImageViewHandle view) -> Attachment;
};

/// @brief One buffer <-> image copy region: a whole mip level, across 'arrayLayerCount' layers.
/// @note 'bufferOffset' must be a multiple of 4 and of the format's texel size; detail::
///       subresourceFootprints already lays offsets out that way.
struct BufferImageCopy
{
    std::size_t bufferOffset{ 0 };
    std::uint32_t mipLevel{ 0 };
    std::uint32_t baseArrayLayer{ 0 };
    std::uint32_t arrayLayerCount{ 1 };
    Extent3D extent;
};

struct RenderingCmd
{
    std::string_view name;
    std::span<Attachment> colorAttachments;
    std::optional<Attachment> depthAttachment;
    /// @brief For a combined depth/stencil format, the same view as 'depthAttachment'.
    std::optional<Attachment> stencilAttachment;
    /// @brief The part of the attachments rendered to, which a clear clears; none: all of them.
    std::optional<Rect2D> area;
};
}
