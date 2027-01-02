module;
#include <cassert>

module aegis.rhi;
import std;
import :upload_manager;
import :buffer;
import :command_buffer;
import :command_pool;
import :commands;
import :common;
import :device;
import :image;
import :resource_handle;

import aegis.rhi.types;
namespace aegis::rhi::detail
{
auto planImageUpload(Extent3D extent, Format format, std::uint32_t mipLevels, std::uint32_t arrayLayers,
    bool generateMips, std::size_t dataSize) -> std::expected<ImageUploadPlan, Error>
{
    // Caller bugs, not backpressure: NotReady would send a retrying caller into an endless
    // flush-and-retry loop.
    if (bytesPerTexel(format) == 0)
        return makeError(ErrorCode::FormatNotSupported); // Depth/stencil and unknown formats
    if (mipLevels == 0 || arrayLayers == 0)
        return makeError(ErrorCode::InvalidArgument);

    // With generateMips the caller supplies mip 0 only; the rest are blitted after the copy.
    const auto sourceMips = generateMips ? std::uint32_t{ 1 } : mipLevels;
    auto footprints = subresourceFootprints(extent, format, sourceMips, arrayLayers);
    const auto& last = footprints.back();
    if (dataSize != last.sourceOffset + last.size)
        return makeError(ErrorCode::InvalidArgument); // Too little would over-read, too much is not this image

    std::vector<BufferImageCopy> regions;
    regions.reserve(footprints.size());
    for (const auto& footprint : footprints)
    {
        regions.emplace_back(BufferImageCopy{
            .bufferOffset = footprint.stagingOffset,
            .mipLevel = footprint.mipLevel,
            .baseArrayLayer = 0,
            .arrayLayerCount = footprint.arrayLayerCount,
            .extent = footprint.extent,
        });
    }

    const auto stagingSize = last.stagingOffset + last.size;
    return ImageUploadPlan{
        .footprints = std::move(footprints),
        .stagingSize = stagingSize,
        .stagingAlignment = copyAlignment(format),
        .regions = std::move(regions),
        .generateMips = generateMips && mipLevels > 1,
    };
}

auto planRegionUpload(Extent3D extent, Format format, std::uint32_t mipLevels, std::uint32_t arrayLayers,
    const ImageRegion& region, std::size_t dataSize) -> std::expected<BufferImageCopy, Error>
{
    // Caller bugs, not backpressure, as in planImageUpload.
    const auto texelSize = bytesPerTexel(format);
    if (texelSize == 0)
        return makeError(ErrorCode::FormatNotSupported);
    if (region.mip >= mipLevels || region.layer >= arrayLayers)
        return makeError(ErrorCode::InvalidArgument);

    const auto mip = mipExtent(extent, region.mip);
    // offset + extent <= mip, per axis, written so the sum can't wrap.
    const auto fits = [](std::uint32_t offset, std::uint32_t size, std::uint32_t limit) {
        return size > 0 && offset <= limit && size <= limit - offset;
    };
    if (!fits(region.offset.x, region.extent.x, mip.x) || !fits(region.offset.y, region.extent.y, mip.y) || !fits(region.offset.z, region.extent.z, mip.z))
        return makeError(ErrorCode::InvalidArgument);

    const auto size = std::size_t{ region.extent.x } * region.extent.y * region.extent.z * texelSize;
    if (dataSize != size)
        return makeError(ErrorCode::InvalidArgument);

    return BufferImageCopy{
        .bufferOffset = 0,
        .mipLevel = region.mip,
        .baseArrayLayer = region.layer,
        .arrayLayerCount = 1,
        .extent = region.extent,
        .imageOffset = region.offset,
    };
}
}

namespace aegis::rhi
{
StagingBuffer::StagingBuffer(StagingBuffer&& other) noexcept :
    m_device{ other.m_device },
    m_handle{ other.m_handle },
    m_data{ other.m_data },
    m_ring{ other.m_ring }
{
    other.m_device = nullptr;
}

StagingBuffer::~StagingBuffer()
{
    if (m_device)
        m_device->free(m_handle);
}

auto StagingBuffer::operator=(StagingBuffer&& other) noexcept -> StagingBuffer&
{
    if (this != &other)
    {
        if (m_device)
            m_device->free(m_handle);

        m_device = other.m_device;
        m_handle = other.m_handle;
        m_data = other.m_data;
        m_ring = other.m_ring;
        other.m_device = nullptr;
    }
    return *this;
}

auto StagingBuffer::create(Device& device, std::size_t size) -> std::expected<StagingBuffer, Error>
{
    auto handle = device.createBuffer({
        .name = "UploadManager staging",
        .size = size,
        .usage = BufferUsage::TransferSrc,
        .memory = MemoryUsage::CpuWrite,
    });
    if (!handle)
        return std::unexpected{ handle.error() };

    // Persistently mapped by VMA for CpuWrite memory; the pointer stays valid for the buffer's life.
    auto* data = device.get(*handle).data();
    return StagingBuffer{ device, *handle, data, size };
}

auto StagingBuffer::buffer() const -> const Buffer&
{
    return m_device->get(m_handle);
}

auto StagingBuffer::allocate(std::size_t size, std::size_t alignment) -> std::expected<Allocation, AllocError>
{
    return m_ring.allocate(size, alignment)
        .transform([&](std::size_t offset) {
            return Allocation{ .data = m_data, .offset = offset, .size = size };
        });
}

StagingBuffer::StagingBuffer(Device& device, BufferHandle handle, std::byte* data, std::size_t size) :
    m_device{ &device },
    m_handle{ handle },
    m_data{ data },
    m_ring{ size }
{
}

auto UploadManager::create(Device& device, std::uint32_t queueFamily, const Desc& desc)
    -> std::expected<UploadManager, Error>
{
    auto pool = device.createCommandPool({ .name = "UploadManager", .queueFamily = queueFamily });
    if (!pool)
        return std::unexpected{ pool.error() };

    std::vector<CommandBuffer> cmds;
    cmds.reserve(desc.maxOutstandingBatches);
    for (std::uint32_t i = 0; i < desc.maxOutstandingBatches; ++i)
    {
        auto cmd = device.createCommandBuffer({ .name = "UploadManager", .pool = *pool });
        if (!cmd)
            return std::unexpected{ cmd.error() };
        cmds.emplace_back(std::move(*cmd));
    }

    auto staging = StagingBuffer::create(device, desc.stagingBufferSize);
    if (!staging)
        return std::unexpected{ staging.error() };

    assert(desc.overflowThreshold < desc.stagingBufferSize && "Uploads up to the threshold must fit the ring");
    return UploadManager{ device, std::move(*pool), std::move(cmds), std::move(*staging),
        desc.overflowThreshold };
}

auto UploadManager::upload(const Buffer& dst, std::span<const std::byte> data, std::size_t alignment,
    std::size_t dstOffset) -> std::expected<void, Error>
{
    if (data.empty())
        return {};

    auto staging = stage(data.size(), alignment);
    if (!staging)
        return std::unexpected{ staging.error() };

    std::memcpy(staging->data, data.data(), data.size());
    auto cmd = openBatch();
    if (!cmd)
        return std::unexpected{ cmd.error() };
    (*cmd)->copyBuffer(staging->buffer, dst, data.size(), staging->offset, dstOffset);
    return {};
}

auto UploadManager::upload(ImageHandle dst, std::span<const std::byte> data, bool generateMips,
    std::optional<ResourceState> finalState) -> std::expected<void, Error>
{
    const auto& image = m_device->get(dst);
    auto plan = detail::planImageUpload(image.extent(), image.format(), image.mipLevels(), image.arrayLayers(),
        generateMips, data.size());
    if (!plan)
        return std::unexpected{ plan.error() };

    if (plan->generateMips && !m_device->supportsMipGeneration(image.format()))
        return makeError(ErrorCode::FormatNotSupported);

    auto staging = stage(plan->stagingSize, plan->stagingAlignment);
    if (!staging)
        return std::unexpected{ staging.error() };

    // Mip by mip rather than one memcpy: staging pads each mip up to the copy alignment, the
    // caller's data does not.
    for (const auto& footprint : plan->footprints)
    {
        std::memcpy(staging->data + footprint.stagingOffset, data.data() + footprint.sourceOffset,
            footprint.size);
    }

    for (auto& region : plan->regions)
        region.bufferOffset += staging->offset;

    auto batch = openBatch();
    if (!batch)
        return std::unexpected{ batch.error() };
    const auto& cmd = **batch;
    cmd.transitionImageLayout(dst, ResourceState::unknown, ResourceState::copyDst);
    cmd.copyBufferToImage(staging->buffer, dst, plan->regions);

    if (plan->generateMips)
        cmd.generateMipmaps(dst, ResourceState::copyDst);

    if (finalState)
        cmd.transitionImageLayout(dst, plan->generateMips ? ResourceState::copySrc : ResourceState::copyDst, *finalState);

    return {};
}

auto UploadManager::uploadRegion(ImageHandle dst, const ImageRegion& region, std::span<const std::byte> data,
    ResourceState current, ResourceState finalState) -> std::expected<void, Error>
{
    const auto& image = m_device->get(dst);
    auto copy = detail::planRegionUpload(image.extent(), image.format(), image.mipLevels(), image.arrayLayers(), region,
        data.size());
    if (!copy)
        return std::unexpected{ copy.error() };

    auto staging = stage(data.size(), detail::copyAlignment(image.format()));
    if (!staging)
        return std::unexpected{ staging.error() };

    std::memcpy(staging->data, data.data(), data.size());
    copy->bufferOffset = staging->offset;

    // From the caller's state, not unknown: a transition from layout Undefined would discard the texels the copy
    // keeps. Its source stage also orders the copy after earlier submissions' reads of the image.
    auto batch = openBatch();
    if (!batch)
        return std::unexpected{ batch.error() };
    const auto& cmd = **batch;
    cmd.transitionImageLayout(dst, current, ResourceState::copyDst);
    cmd.copyBufferToImage(staging->buffer, dst, std::span{ &*copy, 1 });
    cmd.transitionImageLayout(dst, ResourceState::copyDst, finalState);
    return {};
}

auto UploadManager::flushPending(Queue& queue) -> std::expected<std::optional<TimelineValue>, Error>
{
    if (!m_batchOpen)
    {
        // Nothing to submit. Drain the oldest in-flight batch so a caller flushing to
        // free staging space (e.g. after upload() returned false) makes forward progress.
        if (!m_inFlight.empty())
            reclaimFront(queue);
        return std::nullopt;
    }

    auto& cmd = m_cmds[m_recordIndex];
    // Uploaded buffers are read by later submissions with no barrier of their own; images still get
    // their layout transition from the caller.
    cmd.makeTransferWritesVisible();
    auto timelineValue = cmd.end().and_then([&] { return queue.submit(cmd); });

    m_batchOpen = false;

    // Freed now, released by the Device once the queue passes this submission.
    for (const auto handle : m_overflowBuffers)
        m_device->free(handle);
    m_overflowBuffers.clear();

    if (!timelineValue)
        return std::unexpected{ timelineValue.error() };

    m_inFlight.emplace_back(InFlight{
        .completeTime = *timelineValue,
        .endOffset = m_pendingEndOffset,
    });
    m_recordIndex = (m_recordIndex + 1) % m_cmds.size();

    // Keep at most maxOutstandingBatches-1 batches outstanding so the command buffer the next batch
    // records into is free to reset. This is the only blocking point on the happy path, and it
    // only waits when the GPU is a full ring of command buffers behind.
    while (m_inFlight.size() >= m_cmds.size())
        reclaimFront(queue);

    return std::optional{ *timelineValue };
}

UploadManager::UploadManager(Device& device, CommandPool cmdPool, std::vector<CommandBuffer> cmds,
    StagingBuffer stagingBuffer, std::uint64_t overflowThreshold) :
    m_device{ &device },
    m_cmdPool{ std::move(cmdPool) },
    m_cmds{ std::move(cmds) },
    m_stagingBuffer{ std::move(stagingBuffer) },
    m_overflowThreshold{ overflowThreshold }
{
}

auto UploadManager::stage(std::size_t size, std::size_t alignment) -> std::expected<Staging, Error>
{
    if (size > m_overflowThreshold)
    {
        auto handle = m_device->createBuffer({
            .name = "UploadManager overflow",
            .size = size,
            .usage = BufferUsage::TransferSrc,
            .memory = MemoryUsage::CpuWrite,
        });
        if (!handle)
            return std::unexpected{ handle.error() };

        m_overflowBuffers.push_back(*handle);
        const auto& buffer = m_device->get(*handle);
        return Staging{ .buffer = buffer, .offset = 0, .data = buffer.data() }; // 0 suits any alignment
    }

    auto allocation = m_stagingBuffer.allocate(size, alignment);
    if (!allocation)
        return makeError(ErrorCode::NotReady); // Ring full right now; the caller flushes and retries

    m_pendingEndOffset = allocation->offset + allocation->size;
    return Staging{
        .buffer = m_stagingBuffer.buffer(),
        .offset = allocation->offset,
        .data = allocation->data + allocation->offset,
    };
}

auto UploadManager::openBatch() -> std::expected<CommandBuffer*, Error>
{
    auto& cmd = m_cmds[m_recordIndex];
    if (!m_batchOpen)
    {
        // Safe to (re)record: a previous flush guaranteed this command buffer is not in flight.
        if (auto begun = cmd.begin(true); !begun)
            return std::unexpected{ begun.error() };
        m_batchOpen = true;
    }
    return &cmd;
}

auto UploadManager::reclaimFront(const Queue& queue) -> void
{
    const auto& [completeTime, endOffset] = m_inFlight.front();
    std::ignore = queue.wait(completeTime);
    m_stagingBuffer.reclaim(endOffset);
    m_inFlight.pop_front();
}
}
