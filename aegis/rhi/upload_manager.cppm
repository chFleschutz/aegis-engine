export module aegis.rhi:upload_manager;
import std;
import :buffer;
import :command_buffer;
import :command_pool;
import :commands;
import :common;
import :fwd;
import :image;
import :queue;
import :resource_handle;
import :ring_allocator;
import aegis.core;
import aegis.rhi.types;

export namespace aegis::rhi
{
/// @brief A persistently mapped, host-visible ring buffer used to stage CPU data for GPU uploads.
/// @note The Device owns the buffer itself, this type only holds a handle and automatically frees it.
///       Sub-allocations are handed out in FIFO order and must be reclaimed after the GPU no longer needs them.
class StagingBuffer
{
public:
    using AllocError = RingAllocator::AllocError;

    struct Allocation
    {
        std::byte* data;
        std::size_t offset;
        std::size_t size;
    };

    StagingBuffer(const StagingBuffer&) = delete;
    StagingBuffer(StagingBuffer&& other) noexcept;
    ~StagingBuffer();

    auto operator=(const StagingBuffer&) -> StagingBuffer& = delete;
    auto operator=(StagingBuffer&& other) noexcept -> StagingBuffer&;

    [[nodiscard]] static auto create(Device& device, std::size_t size)
        -> std::expected<StagingBuffer, Error>;

    [[nodiscard]] auto buffer() const -> const Buffer&;
    [[nodiscard]] auto size() const noexcept -> std::size_t { return m_ring.size(); }

    /// @brief Reserves 'size' bytes aligned to 'alignment' from the ring. Never blocks.
    /// @return The allocation, or an Error if the ring cannot allocate it.
    auto allocate(std::size_t size, std::size_t alignment)
        -> std::expected<Allocation, AllocError>;

    /// @brief Frees everything up to (and including) the given allocation end offset.
    auto reclaim(std::size_t allocEndOffset) -> void { m_ring.reclaim(allocEndOffset); }

private:
    StagingBuffer(Device& device, BufferHandle handle, std::byte* data, std::size_t size);

    Device* m_device;
    BufferHandle m_handle;
    std::byte* m_data;
    RingAllocator m_ring;
};

/// @brief Uploads CPU data into GPU resources without stalling the caller.
/// Data is copied into a staging ring buffer, and a copy command is recorded into one of a small
/// ring of command buffers. `upload` never blocks: it stages the data and records the copy for the
/// current, still-open batch. `flushPending` submits the open batch on a timeline-synchronized
/// queue and reclaims completed batches, waiting on the GPU only when a full ring of command
/// buffers is already outstanding (or when explicitly draining to free space).
class UploadManager
{
public:
    struct Desc
    {
        std::uint64_t stagingBufferSize{ 64 * 1024 * 1024 }; // Default 64 MB
        // Uploads larger than this bypass the ring: each gets a dedicated staging buffer, freed once
        // its batch has run. Keeps one large upload from monopolizing the ring, and makes uploads
        // larger than the whole ring possible at all. Must be less than stagingBufferSize.
        std::uint64_t overflowThreshold{ stagingBufferSize / 2 };
        // Depth of the command-buffer ring: how many submitted upload batches may be outstanding on
        // the GPU before flushPending() stalls to reclaim one. Independent of any frame cadence -- a
        // caller that flushes once per frame can pass its frames-in-flight count here.
        std::uint32_t maxOutstandingBatches{ 2 };
    };

    [[nodiscard]] static auto create(Device& device, std::uint32_t queueFamily, const Desc& desc)
        -> std::expected<UploadManager, Error>;

    /// @brief Stages 'data' and records a copy into 'dst' at 'dstOffset'. Never blocks.
    /// @return Nothing once queued. ErrorCode::NotReady if the staging ring cannot fit it right now:
    ///         flushPending() (which reclaims completed batches) and retry. Any other error is not
    ///         retryable (e.g. out of memory for an overflow staging buffer).
    [[nodiscard]] auto upload(const Buffer& dst, std::span<const std::byte> data,
        std::size_t alignment = 4, std::size_t dstOffset = 0) -> std::expected<void, Error>;

    /// @brief Stages 'data' and records a buffer->image copy for every mip of 'dst'. Never blocks.
    ///
    /// 'data' must be laid out exactly as detail::subresourceFootprints describes: mip-major, array
    /// layers packed inside each mip, tightly packed. With 'generateMips' the caller supplies mip 0
    /// only and the rest are blitted on the GPU.
    ///
    /// @param finalState The state the batch leaves 'dst' in, typically its read state.
    /// @note Without 'finalState', 'dst' is left in ResourceState::copyDst -- or copySrc when mips were
    ///       generated (generateMips with more than one mip), since generation ends by reading the
    ///       chain -- and the caller records the transition to its read state. That transition is
    ///       also what establishes the real execution dependency: generateMipmaps ends with
    ///       dstStageMask = eNone.
    /// @return Same contract as the buffer overload: ErrorCode::NotReady means flush and retry.
    ///         ErrorCode::InvalidArgument if 'data' does not match the image (detail::planImageUpload).
    [[nodiscard]] auto upload(ImageHandle dst, std::span<const std::byte> data, bool generateMips = false,
        std::optional<ResourceState> finalState = std::nullopt) -> std::expected<void, Error>;

    /// @brief Stages 'data' and records a copy into 'region' of 'dst', keeping the rest of the image. Never blocks.
    ///
    /// 'data' holds the region's texels tightly packed, row by row. The batch transitions all of 'dst' from 'current',
    /// the state the caller left it in (not ResourceState::unknown, which would discard the rest), to
    /// ResourceState::copyDst, copies, and transitions it to 'finalState'.
    ///
    /// @return Same contract as the buffer overload: ErrorCode::NotReady means flush and retry.
    ///         ErrorCode::InvalidArgument if 'region' is not in the image or 'data' does not match it
    ///         (detail::planRegionUpload).
    [[nodiscard]] auto uploadRegion(ImageHandle dst, const ImageRegion& region, std::span<const std::byte> data,
        ResourceState current, ResourceState finalState) -> std::expected<void, Error>;

    /// @brief Submits the currently open batch and reclaims completed staging memory.
    /// @return The timeline value the submitted batch signals, or nullopt if nothing was submitted.
    ///         The error if ending or submitting the batch failed; the batch is dropped then.
    [[nodiscard]] auto flushPending(Queue& queue) -> std::expected<std::optional<TimelineValue>, Error>;

private:
    struct InFlight
    {
        TimelineValue completeTime{ 0 };
        std::size_t endOffset{ 0 };
    };

    // Where an upload's bytes go: a slice of the ring, or a dedicated overflow buffer.
    struct Staging
    {
        const Buffer& buffer;
        std::size_t offset; // Of the slice within 'buffer'
        std::byte* data;    // Mapped pointer to the start of the slice
    };

    UploadManager(Device& device, CommandPool cmdPool, std::vector<CommandBuffer> cmds,
        StagingBuffer stagingBuffer, std::uint64_t overflowThreshold);

    [[nodiscard]] auto stage(std::size_t size, std::size_t alignment) -> std::expected<Staging, Error>;
    [[nodiscard]] auto openBatch() -> std::expected<CommandBuffer*, Error>;
    auto reclaimFront(const Queue& queue) -> void;

    Device* m_device;
    CommandPool m_cmdPool;
    std::vector<CommandBuffer> m_cmds;
    StagingBuffer m_stagingBuffer;
    std::uint64_t m_overflowThreshold;
    std::vector<BufferHandle> m_overflowBuffers; // Staging for the open batch, outside the ring
    std::deque<InFlight> m_inFlight;
    std::uint32_t m_recordIndex{ 0 };
    bool m_batchOpen{ false };
    std::size_t m_pendingEndOffset{ 0 };
};
}

export namespace aegis::rhi::detail
{
/// @brief What UploadManager::upload(ImageHandle, ...) stages and records for one image upload.
struct ImageUploadPlan
{
    std::vector<SubresourceFootprint> footprints; //< One per mip level the caller supplies.
    std::size_t stagingSize;                      //< Bytes to stage, including padding between mips.
    std::size_t stagingAlignment;                 //< Of the staging allocation (copyAlignment).
    std::vector<BufferImageCopy> regions;         //< bufferOffset relative to the staging allocation.
    bool generateMips;                            //< Blit mips 1+ from mip 0 after the copy.
};

/// @brief Plans an upload of 'dataSize' bytes into an image, without a Device.
/// @param mipLevels The image's mip count (resolved, not Image::fullMipChain).
/// @param generateMips The caller supplies mip 0 only, the rest are blitted.
/// @return ErrorCode::InvalidArgument if 'dataSize' does not match the mips the caller supplies
///         (laid out as subresourceFootprints describes) or there are no mips or layers;
///         ErrorCode::FormatNotSupported if 'format' cannot be copied from a buffer.
[[nodiscard]] auto planImageUpload(Extent3D extent, Format format, std::uint32_t mipLevels,
    std::uint32_t arrayLayers, bool generateMips, std::size_t dataSize) -> std::expected<ImageUploadPlan, Error>;

/// @brief Plans an upload of 'dataSize' bytes into 'region' of an image, without a Device.
/// @param mipLevels The image's mip count (resolved, not Image::fullMipChain).
/// @return The copy, with bufferOffset relative to the staging allocation (copyAlignment).
///         ErrorCode::InvalidArgument if 'region' is empty, names a mip or layer the image doesn't have or reaches past
///         its mip, or 'dataSize' is not the region's tightly packed size; ErrorCode::FormatNotSupported if 'format'
///         cannot be copied from a buffer.
[[nodiscard]] auto planRegionUpload(Extent3D extent, Format format, std::uint32_t mipLevels, std::uint32_t arrayLayers,
    const ImageRegion& region, std::size_t dataSize) -> std::expected<BufferImageCopy, Error>;
}
