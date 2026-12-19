export module aegis.render_graph:resource_pool;
import std;
import :declarations;
import :error;
import :resource;
import aegis.rhi;

export namespace aegis::render_graph::detail
{
/// @brief The capacity a growable buffer moves to so that 'required' entries fit: 'current' when they
///        already do, else the next power of two (or 'required' itself beyond 2^31). Never shrinks.
[[nodiscard]] constexpr auto grownCapacity(std::uint32_t current, std::uint32_t required) noexcept -> std::uint32_t
{
    if (required <= current)
        return current;
    constexpr std::uint32_t largestPowerOfTwo{ 1u << 31 };
    return required > largestPowerOfTwo ? required : std::bit_ceil(required);
}

/// @brief A change of the output's extent (FrameGraph::resized(output)).
struct OutputResize
{
};

/// @brief A change of a scope's extent (FrameGraph::resized(scope, extent)): its index in ResourceDeclarations::scopes.
struct ScopeResize
{
    std::uint32_t scope;
};

/// @brief A change of one texture's extent and layers (FrameGraph::resizeTexture): the entry creating it.
struct TextureResize
{
    std::uint32_t entry;
};

using Resize = std::variant<OutputResize, ScopeResize, TextureResize>;

/// @brief The textures the graph creates that a resize recreates, as the entries creating them, in ascending order. An
///        output resize recreates those that follow the output, outside any scope or in a scope without an extent of
///        its own; a scope resize those of the scope that follow its extent; a texture resize that texture alone. A
///        texture a texture resize sized keeps its extent through output and scope resizes.
/// @param scopeExtents Per scope: its own extent, or none to follow the output.
/// @param resizedTextures The entries of the textures texture resizes have sized.
[[nodiscard]] auto recreatedBy(const ResourceDeclarations& declarations, const Resize& resize,
    std::span<const std::optional<rhi::Extent2D>> scopeExtents, std::span<const std::uint32_t> resizedTextures)
    -> std::vector<std::uint32_t>;
}

export namespace aegis::render_graph
{
class FrameGraph;

/// @brief The resources behind the frame graph's declarations, once compiled. It owns every one the graph
///        creates and frees them when destroyed; imported ones stay their owner's. Passes look their resources
///        up here while executing, each frame: the image behind a history pair's id changes every frame.
class ResourcePool
{
    friend class FrameGraph;

public:
    /// @param output The extent textures without a fixed one are sized by (usually the renderer's).
    /// @param framesInFlight How many frames the GPU may run at once: per-frame buffers get a copy for each.
    ResourcePool(rhi::Device& device, const ResourceDeclarations& declarations, rhi::Extent2D output,
        std::uint32_t framesInFlight);
    ResourcePool(const ResourcePool&) = delete;
    ResourcePool(ResourcePool&&) = delete;
    ~ResourcePool();

    auto operator=(const ResourcePool&) -> ResourcePool& = delete;
    auto operator=(ResourcePool&&) -> ResourcePool& = delete;

    [[nodiscard]] auto device() const noexcept -> rhi::Device& { return m_device; }
    /// @brief The extent unscoped textures that follow the output are sized by.
    [[nodiscard]] auto output() const noexcept -> rhi::Extent2D { return m_output; }
    /// @brief How many frames the GPU may run at once, so how many slots FrameGraph::execute's frame index picks from.
    [[nodiscard]] auto framesInFlight() const noexcept -> std::uint32_t { return m_framesInFlight; }
    /// @brief The extent the textures of the scope 'scope' (an index into ResourceDeclarations::scopes) that have none
    ///        of their own are sized by: the scope's, or the output's. Valid once FrameGraph::create returned.
    [[nodiscard]] auto scopeExtent(std::uint32_t scope) const -> rhi::Extent2D;

    /// @brief Every declaration, in the order passes made them.
    [[nodiscard]] auto describe() const -> std::vector<ResourceDescription> { return m_declarations.describe(); }
    [[nodiscard]] auto name(ResourceId handle) const -> std::string_view { return m_declarations.name(handle); }

    // Valid once FrameGraph::create returned

    /// @brief The texture behind the declaration. Of a history pair: this frame's image, or the previous
    ///        frame's for an id from ResourceDeclarations::addHistoryReference.
    [[nodiscard]] auto texture(ResourceId handle) const -> const rhi::Texture&;
    /// @brief Whether a persistent texture or a history pair holds nothing of the previous frame yet: in the
    ///        first frame, after a resize recreated it and after a graph rebuild. A pass then starts over with
    ///        what it accumulates. False for every other resource.
    [[nodiscard]] auto isFresh(ResourceId handle) const -> bool;
    [[nodiscard]] auto extent(ResourceId handle) const -> rhi::Extent2D;
    /// @brief The format the texture was declared with, so a pass need not repeat it.
    [[nodiscard]] auto format(ResourceId handle) const -> rhi::Format;
    /// @brief The storage image slot of the texture's view, for a texture some pass declares with a storage
    ///        usage (Usage::StorageRead or StorageWrite).
    [[nodiscard]] auto storageDescriptor(ResourceId handle) const -> rhi::StorageImageDescriptor;
    /// @brief The sampled image slot of the texture's view, for a texture some pass declares as sampled. Of a history
    ///        pair: of the image texture() returns.
    [[nodiscard]] auto sampledDescriptor(ResourceId handle) const -> rhi::SampledImageDescriptor;
    /// @brief A view of mip 'mip' alone, across every layer, of a texture the graph creates with more than one mip, with
    ///        the bindless descriptors its merged usage allows. Of a history pair: of the image texture() returns. The
    ///        handle stays valid across a resize, which recreates the view with the texture; a resize to a tiny extent
    ///        can leave the image fewer mips than declared, so ask the image for its count.
    [[nodiscard]] auto mipView(ResourceId handle, std::uint32_t mip) const -> rhi::ImageViewHandle;
    /// @brief Whether the texture's view (texture()) is an array one (rhi::ImageViewType::Dim2DArray), which shaders sample
    ///        as an array: a texture the graph creates that was declared or resized with several layers, or that a
    ///        declaration names a layer of. It stays one at a single layer. False for an imported texture.
    [[nodiscard]] auto isArray(ResourceId handle) const -> bool;
    /// @brief A view of mip 0 of layer 'layer' alone, the attachment a pass writing that layer renders to, of an array
    ///        texture the graph creates (TextureDesc::arrayLayers), with the bindless descriptors its merged usage allows.
    ///        Of a history pair: of the image texture() returns. Its handle stays valid across a resize while the layer
    ///        exists; FrameGraph::resizeTexture can leave fewer layers, so ask the image for its count.
    [[nodiscard]] auto layerView(ResourceId handle, std::uint32_t layer) const -> rhi::ImageViewHandle;
    /// @brief The view a declaration renders to: the layer's view (layerView) when its access names a layer
    ///        (Access::layer), else the texture's view.
    [[nodiscard]] auto attachmentView(ResourceId handle) const -> rhi::ImageViewHandle;
    [[nodiscard]] auto buffer(ResourceId handle) const -> const rhi::Buffer&;
    /// @brief The bytes the resource behind the declaration takes now, as allocated (alignment included; a texture
    ///        resized at run time counts its current size): both images of a history pair, the one allocation that
    ///        holds a per-frame buffer's copies. 0 for an imported resource, whose memory its owner holds. A reference
    ///        counts the resource it names: to add up the graph, sum the declarations that create one
    ///        (ResourceDescription::texture or buffer), or call totalMemorySize.
    [[nodiscard]] auto memorySize(ResourceId handle) const -> std::size_t;
    /// @brief The bytes every resource the graph creates takes now: their memorySize added up. The graph aliases no
    ///        memory, so this is what it holds.
    [[nodiscard]] auto totalMemorySize() const -> std::size_t;

    // Valid only while FrameGraph::execute records a frame: they pick the copy of the frame it records

    /// @brief The address of the buffer, or of the recorded frame's copy of a per-frame buffer.
    [[nodiscard]] auto bufferAddress(ResourceId handle) const -> rhi::DeviceAddress;
    /// @brief The byte offset of the recorded frame's copy (0 for a buffer that is not per-frame).
    [[nodiscard]] auto bufferOffset(ResourceId handle) const -> std::size_t;
    /// @brief Writes into the recorded frame's copy of a buffer declared with access::hostWrite.
    auto write(ResourceId handle, std::span<const std::byte> data, std::size_t offset = 0) const -> void;
    /// @brief The recorded frame's copy of a buffer declared with access::hostRead, as the GPU left it when this frame
    ///        slot last ran (FrameGraph::execute's frame index, framesInFlight frames ago), or zeros before that.
    ///        Read it in the pass's execute before the frame's commands write the buffer: the renderer has waited for
    ///        the slot by then. The span stays valid until the next frame is recorded.
    [[nodiscard]] auto read(ResourceId handle) const -> std::span<const std::byte>;

    /// @brief The size of one copy of the buffer (of one frame's copy, for a per-frame buffer).
    [[nodiscard]] auto bufferSize(ResourceId handle) const -> std::size_t;
    /// @brief Replaces the buffer with a new one of 'size' bytes per copy, with the same usage and
    ///        memory. The handle stays valid; the old buffer is freed once the GPU is done with it, and
    ///        its contents are not copied. Passes fetch buffers and addresses per frame, so the next
    ///        lookup sees the new one; barriers on buffers are global, so they need no update.
    [[nodiscard]] auto resizeBuffer(ResourceId handle, std::size_t size) -> std::expected<void, Error>;
    /// @brief Makes room for 'count' entries of 'entrySize' bytes in each copy of a buffer the graph creates, growing
    ///        it to detail::grownCapacity entries with resizeBuffer when they don't fit; its contents are not kept. For
    ///        a pass's prepare: execute then records into a buffer that holds the frame.
    /// @return Whether the buffer grew, or the pool's error with the sizes; the old buffer stays then.
    [[nodiscard]] auto reserveBuffer(ResourceId handle, std::uint32_t count, std::size_t entrySize) -> std::expected<bool, Error>;

private:
    struct CreatedTexture
    {
        std::array<rhi::Texture, 2> textures;                        // A history pair has two, every other texture the first
        std::array<std::vector<rhi::ImageViewHandle>, 2> mipViews;   // Per image: a view per mip, for more than one mip
        std::array<std::vector<rhi::ImageViewHandle>, 2> layerViews; // Per image: a view per layer, for an array texture
        Lifetime lifetime;
        rhi::ImageUsage usage;                // The merged usage it was created with, kept to recreate it
        bool array{ false };                  // Declared or resized with several layers, or a declaration names a layer of it
        std::uint32_t arrayLayers{ 1 };       // The current count
        std::optional<rhi::Extent2D> resized; // The extent FrameGraph::resizeTexture gave it, which it keeps from then on
        bool fresh{ true };                   // No frame ran since it was created or recreated
    };

    struct ImportedTexture
    {
        std::optional<rhi::Texture> texture; // None until bound
    };

    struct ImportedBuffer
    {
        std::optional<rhi::BufferHandle> buffer; // None until bound
    };

    struct CreatedBuffer
    {
        rhi::BufferHandle buffer;
        std::size_t stride; // Distance between per-frame copies; 0 when not per-frame
        rhi::BufferUsage usage;
        rhi::MemoryUsage memory;
        std::size_t size;                // Of one copy
        std::vector<std::byte> hostCopy; // Read from the host: the recorded frame's copy, taken by beginFrame
    };

    [[nodiscard]] auto createBuffer(const std::string& name, const BufferDesc& desc, rhi::BufferUsage usage,
        rhi::MemoryUsage memory) const -> std::expected<CreatedBuffer, Error>;
    [[nodiscard]] auto createResources(const GraphPlan& plan) -> std::expected<void, Error>;
    /// @brief Recreates the textures that follow the output at the new extent (not those of a scope with an extent
    ///        of its own); their handles stay valid.
    /// @warning The GPU must be idle (the renderer waits when it resizes).
    [[nodiscard]] auto resize(rhi::Extent2D output) -> std::expected<void, Error>;
    /// @brief Gives the scope 'scope' the extent 'extent' and recreates its textures that follow it, like resize.
    [[nodiscard]] auto resize(std::uint32_t scope, rhi::Extent2D extent) -> std::expected<void, Error>;
    /// @brief Gives the created texture entry 'entry' the extent 'extent' and 'arrayLayers' layers, which it keeps
    ///        through later resizes of the output and of its scope, and recreates it like resize. Several layers make it
    ///        an array texture from then on, with layer views and a Dim2DArray view.
    [[nodiscard]] auto resizeTexture(std::uint32_t entry, rhi::Extent2D extent, std::uint32_t arrayLayers) -> std::expected<void, Error>;
    /// @brief Recreates the textures the resize 'resize' changes (detail::recreatedBy).
    [[nodiscard]] auto recreate(const detail::Resize& resize) -> std::expected<void, Error>;
    /// @brief Before recording the frame of slot 'frameIndex', once the renderer has waited for the slot: the per-frame
    ///        buffer accessors pick its copy, and the buffers read from the host are read.
    auto beginFrame(std::uint32_t frameIndex) -> void;
    /// @brief After a frame was recorded: nothing is fresh any more, the history pairs swap, and no frame is recorded.
    auto endFrame() -> void;
    auto bind(ResourceId handle, const rhi::Texture& texture) -> void;
    auto bind(ResourceId handle, rhi::ImageViewHandle view) -> void;
    auto bind(ResourceId handle, rhi::BufferHandle buffer) -> void;
    [[nodiscard]] auto actual(ResourceId handle) const -> std::uint32_t;
    /// @brief Creates, recreates or frees the mip and layer views of the created texture entry 'entry' to match its
    ///        images' mips and layers.
    [[nodiscard]] auto updateViews(std::uint32_t entry) -> std::expected<void, Error>;
    /// @brief Which of a created texture's images is current, or with 'previous' the previous frame's.
    [[nodiscard]] auto imageIndex(const CreatedTexture& created, bool previous) const -> std::size_t;
    /// @brief The image of the created or imported entry 'entry'; of a history pair the current one, or with
    ///        'previous' the previous frame's.
    [[nodiscard]] auto textureAt(std::uint32_t entry, bool previous) const -> const rhi::Texture&;
    /// @brief Whether the created entry 'entry' is a fresh persistent texture or history pair.
    [[nodiscard]] auto isFreshAt(std::uint32_t entry) const -> bool;
    /// @brief The description of the texture entry 'entry', created as 'created' says, at the current extents.
    [[nodiscard]] auto textureDesc(std::uint32_t entry, const CreatedTexture& created) const -> rhi::Texture::Desc;

    rhi::Device& m_device;
    const ResourceDeclarations& m_declarations;
    rhi::Extent2D m_output;
    std::uint32_t m_framesInFlight;
    std::vector<std::optional<rhi::Extent2D>> m_scopeExtents;                                                            // Per scope: its own extent, or none to follow the output
    std::vector<std::uint32_t> m_targets;                                                                                // Per entry: the entry creating its resource
    std::vector<bool> m_previous;                                                                                        // Per entry: it reads the previous frame's image of a history pair
    std::vector<std::optional<std::uint32_t>> m_layers;                                                                  // Per entry: the layer its access writes (Access::layer)
    std::vector<std::variant<std::monostate, CreatedTexture, CreatedBuffer, ImportedTexture, ImportedBuffer>> m_created; // Per entry
    std::uint32_t m_frame{ 0 };                                                                                          // Frames recorded; its parity picks the current image of a history pair
    std::optional<std::uint32_t> m_frameIndex;                                                                           // The slot of the frame being recorded, between beginFrame and endFrame
};
}
