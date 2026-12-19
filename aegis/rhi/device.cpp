module;
#include <cassert>

module aegis.rhi;
import std;
import :device;
import :context;
import :debug;
import :upload_manager;
import :vulkan_conversions;
import vulkan;
import aegis.core;
import aegis.rhi.types;

namespace aegis::rhi
{
namespace
{
/// @brief A feature flag in one of the core feature structs.
using FeatureFlag = std::variant<
    vk::Bool32 vk::PhysicalDeviceFeatures::*,
    vk::Bool32 vk::PhysicalDeviceVulkan11Features::*,
    vk::Bool32 vk::PhysicalDeviceVulkan12Features::*,
    vk::Bool32 vk::PhysicalDeviceVulkan13Features::*>;

struct RequiredFeature
{
    std::string_view name; // As the Vulkan spec spells it, for the log
    FeatureFlag flag;
};

/// @brief Every feature the engine needs. Device selection rejects a device that lacks one, and
///        createFeatureChain enables exactly these (plus the optional mesh shaders).
constexpr std::array requiredFeatures{
    RequiredFeature{ "samplerAnisotropy", &vk::PhysicalDeviceFeatures::samplerAnisotropy },
    // Storage images are read and written without a format: the bindless heap's storage binding
    // holds images of any format.
    RequiredFeature{ "shaderStorageImageReadWithoutFormat", &vk::PhysicalDeviceFeatures::shaderStorageImageReadWithoutFormat },
    RequiredFeature{ "shaderStorageImageWriteWithoutFormat", &vk::PhysicalDeviceFeatures::shaderStorageImageWriteWithoutFormat },
    // Shaders hold some device addresses as 64-bit integers (shaders/modules/common.slang's Mesh).
    RequiredFeature{ "shaderInt64", &vk::PhysicalDeviceFeatures::shaderInt64 },

    RequiredFeature{ "shaderDrawParameters", &vk::PhysicalDeviceVulkan11Features::shaderDrawParameters },

    RequiredFeature{ "storageBuffer8BitAccess", &vk::PhysicalDeviceVulkan12Features::storageBuffer8BitAccess },
    RequiredFeature{ "uniformAndStorageBuffer8BitAccess", &vk::PhysicalDeviceVulkan12Features::uniformAndStorageBuffer8BitAccess },
    RequiredFeature{ "storagePushConstant8", &vk::PhysicalDeviceVulkan12Features::storagePushConstant8 },
    RequiredFeature{ "shaderInt8", &vk::PhysicalDeviceVulkan12Features::shaderInt8 },
    RequiredFeature{ "descriptorIndexing", &vk::PhysicalDeviceVulkan12Features::descriptorIndexing },
    RequiredFeature{ "shaderUniformBufferArrayNonUniformIndexing", &vk::PhysicalDeviceVulkan12Features::shaderUniformBufferArrayNonUniformIndexing },
    RequiredFeature{ "shaderSampledImageArrayNonUniformIndexing", &vk::PhysicalDeviceVulkan12Features::shaderSampledImageArrayNonUniformIndexing },
    RequiredFeature{ "shaderStorageBufferArrayNonUniformIndexing", &vk::PhysicalDeviceVulkan12Features::shaderStorageBufferArrayNonUniformIndexing },
    RequiredFeature{ "shaderStorageImageArrayNonUniformIndexing", &vk::PhysicalDeviceVulkan12Features::shaderStorageImageArrayNonUniformIndexing },
    RequiredFeature{ "descriptorBindingUniformBufferUpdateAfterBind", &vk::PhysicalDeviceVulkan12Features::descriptorBindingUniformBufferUpdateAfterBind },
    RequiredFeature{ "descriptorBindingSampledImageUpdateAfterBind", &vk::PhysicalDeviceVulkan12Features::descriptorBindingSampledImageUpdateAfterBind },
    RequiredFeature{ "descriptorBindingStorageImageUpdateAfterBind", &vk::PhysicalDeviceVulkan12Features::descriptorBindingStorageImageUpdateAfterBind },
    RequiredFeature{ "descriptorBindingStorageBufferUpdateAfterBind", &vk::PhysicalDeviceVulkan12Features::descriptorBindingStorageBufferUpdateAfterBind },
    RequiredFeature{ "descriptorBindingUpdateUnusedWhilePending", &vk::PhysicalDeviceVulkan12Features::descriptorBindingUpdateUnusedWhilePending },
    RequiredFeature{ "descriptorBindingPartiallyBound", &vk::PhysicalDeviceVulkan12Features::descriptorBindingPartiallyBound },
    RequiredFeature{ "descriptorBindingVariableDescriptorCount", &vk::PhysicalDeviceVulkan12Features::descriptorBindingVariableDescriptorCount },
    RequiredFeature{ "runtimeDescriptorArray", &vk::PhysicalDeviceVulkan12Features::runtimeDescriptorArray },
    RequiredFeature{ "scalarBlockLayout", &vk::PhysicalDeviceVulkan12Features::scalarBlockLayout },
    RequiredFeature{ "uniformBufferStandardLayout", &vk::PhysicalDeviceVulkan12Features::uniformBufferStandardLayout },
    RequiredFeature{ "timelineSemaphore", &vk::PhysicalDeviceVulkan12Features::timelineSemaphore },
    RequiredFeature{ "drawIndirectCount", &vk::PhysicalDeviceVulkan12Features::drawIndirectCount },
    RequiredFeature{ "bufferDeviceAddress", &vk::PhysicalDeviceVulkan12Features::bufferDeviceAddress },

    RequiredFeature{ "shaderDemoteToHelperInvocation", &vk::PhysicalDeviceVulkan13Features::shaderDemoteToHelperInvocation },
    RequiredFeature{ "synchronization2", &vk::PhysicalDeviceVulkan13Features::synchronization2 },
    RequiredFeature{ "dynamicRendering", &vk::PhysicalDeviceVulkan13Features::dynamicRendering },
    RequiredFeature{ "maintenance4", &vk::PhysicalDeviceVulkan13Features::maintenance4 },
};

/// @brief The flag 'flag' names in a structure chain that holds the core feature structs.
template<typename Chain>
auto flagIn(Chain& chain, const FeatureFlag& flag) -> auto&
{
    return std::visit(
        [&chain]<typename Struct>(vk::Bool32 Struct::* member) -> auto& {
            if constexpr (std::same_as<Struct, vk::PhysicalDeviceFeatures>)
                return chain.template get<vk::PhysicalDeviceFeatures2>().features.*member;
            else
                return chain.template get<Struct>().*member;
        },
        flag);
}

/// @brief The first required feature the device lacks, or none. Only valid on a Vulkan 1.3 device:
///        the 1.3 feature struct can't be queried below that.
auto findMissingFeature(const vk::raii::PhysicalDevice& physicalDevice) -> std::optional<std::string_view>
{
    const auto supported = physicalDevice.getFeatures2< //
        vk::PhysicalDeviceFeatures2,
        vk::PhysicalDeviceVulkan11Features,
        vk::PhysicalDeviceVulkan12Features,
        vk::PhysicalDeviceVulkan13Features>();
    const auto missing = std::ranges::find_if(requiredFeatures,
        [&supported](const RequiredFeature& feature) { return flagIn(supported, feature.flag) == vk::False; });
    if (missing == requiredFeatures.end())
        return std::nullopt;
    return missing->name;
}

auto toDeviceKind(vk::PhysicalDeviceType type) -> detail::DeviceKind
{
    switch (type)
    {
    case vk::PhysicalDeviceType::eDiscreteGpu: return detail::DeviceKind::Discrete;
    case vk::PhysicalDeviceType::eIntegratedGpu: return detail::DeviceKind::Integrated;
    case vk::PhysicalDeviceType::eVirtualGpu: return detail::DeviceKind::Virtual;
    case vk::PhysicalDeviceType::eCpu: return detail::DeviceKind::Cpu;
    case vk::PhysicalDeviceType::eOther: return detail::DeviceKind::Other;
    }
    return detail::DeviceKind::Other;
}

auto describePipelineCacheCheck(detail::PipelineCacheCheck check) -> std::string_view
{
    switch (check)
    {
    case detail::PipelineCacheCheck::Match: return "it matches the device";
    case detail::PipelineCacheCheck::Truncated: return "it is shorter than its header";
    case detail::PipelineCacheCheck::UnknownVersion: return "its header version is unknown";
    case detail::PipelineCacheCheck::OtherVendor: return "it is from another GPU vendor";
    case detail::PipelineCacheCheck::OtherDevice: return "it is from another GPU";
    case detail::PipelineCacheCheck::OtherDriver: return "it is from another driver";
    }
    return "unknown";
}

/// @brief Reads a 32-bit value stored least significant byte first, whatever the host's byte order.
auto readLittleEndian32(std::span<const std::byte, 4> bytes) -> std::uint32_t
{
    std::uint32_t value{ 0 };
    for (std::size_t i = 0; i < bytes.size(); ++i)
        value |= std::to_integer<std::uint32_t>(bytes[i]) << (8 * i);
    return value;
}
}

Device::Device(
    vk::raii::PhysicalDevice pd,
    vk::raii::Device device,
    Allocator allocator,
    Queue graphicsQueue,
    Queue computeQueue,
    Queue transferQueue,
    std::optional<Queue> presentQueue,
    Capabilities capabilities,
    Properties properties,
    BindlessHeap bindlessHeap,
    vk::raii::PipelineLayout pipelineLayout,
    vk::raii::PipelineCache pipelineCache) :
    m_physicalDevice{ std::move(pd) },
    m_device{ std::move(device) },
    m_allocator{ std::move(allocator) },
    m_graphicsQueue{ std::move(graphicsQueue) },
    m_computeQueue{ std::move(computeQueue) },
    m_transferQueue{ std::move(transferQueue) },
    m_presentQueue{ std::move(presentQueue) },
    m_capabilities{ capabilities },
    m_properties{ properties },
    m_bindlessHeap{ std::move(bindlessHeap) },
    m_pipelineLayout{ std::move(pipelineLayout) },
    m_pipelineCache{ std::move(pipelineCache) }
{
}

Device::~Device()
{
    assert(m_pipelinesInCreation == 0 && "A PendingPipeline outlives its device: its job may still create the pipeline");
    waitIdle();
}

template<typename T>
auto Device::retire(T&& object, RetiredSlots slots) -> void
{
    // The slots go back to the heap only once the GPU is done, or a new resource could overwrite a
    // descriptor that an in-flight frame still reads.
    if (slots.sampled || slots.storage || slots.sampler)
    {
        m_deletionQueue.defer(retireValue(), [this, slots] {
            if (slots.sampled)
                m_bindlessHeap.freeSampledImage(*slots.sampled);
            if (slots.storage)
                m_bindlessHeap.freeStorageImage(*slots.storage);
            if (slots.sampler)
                m_bindlessHeap.freeSampler(*slots.sampler);
        });
    }
    m_deletionQueue.push(retireValue(), std::forward<T>(object));
}

auto Device::physicalDevice() const noexcept -> const vk::raii::PhysicalDevice&
{
    return m_physicalDevice;
}

auto Device::createBuffer(const Buffer::Desc& desc) -> std::expected<BufferHandle, Error>
{
    m_mainThread.assertSameThread();
    return Buffer::create(*this, desc)
        .transform([&](auto&& buffer) -> BufferHandle {
            return m_buffers.push(std::move(buffer));
        });
}

auto Device::createImage(const Image::Desc& desc) -> std::expected<ImageHandle, Error>
{
    m_mainThread.assertSameThread();
    return Image::create(*this, desc)
        .transform([&](auto&& image) -> ImageHandle {
            return m_images.push(std::move(image));
        });
}

auto Device::createImageView(ImageHandle image, const ImageView::Desc& desc)
    -> std::expected<ImageViewHandle, Error>
{
    m_mainThread.assertSameThread();
    const auto& source = get(image);
    return ImageView::create(*this, source.vk(), image, source.type(),
        detail::mipExtent(source.extent(), desc.range.baseMipLevel), source.format(), desc)
        .and_then([&](ImageView&& view) { return addImageView(std::move(view), desc.usage); });
}

auto Device::createImageView(vk::Image imageSrc, Extent3D extent, Format format, const ImageView::Desc& desc)
    -> std::expected<ImageViewHandle, Error>
{
    m_mainThread.assertSameThread();
    return ImageView::create(*this, imageSrc, std::nullopt, ImageType::Dim2D, extent, format, desc)
        .and_then([&](ImageView&& view) { return addImageView(std::move(view), desc.usage); });
}

auto Device::addImageView(ImageView&& view, ImageUsage usage) -> std::expected<ImageViewHandle, Error>
{
    if (auto written = m_bindlessHeap.writeImageView(*this, view, usage); !written)
        return std::unexpected{ written.error() };
    return m_imageViews.push(std::move(view));
}

auto Device::createSampler(const Sampler::Desc& desc) -> std::expected<SamplerHandle, Error>
{
    m_mainThread.assertSameThread();
    return Sampler::create(*this, desc)
        .and_then([&](auto&& sampler) -> std::expected<SamplerHandle, Error> {
            auto descriptor = m_bindlessHeap.writeSampler(*this, sampler.vk());
            if (!descriptor)
                return std::unexpected{ descriptor.error() };
            sampler.m_descriptor = *descriptor;

            return m_samplers.push(std::move(sampler));
        });
}

auto Device::replace(BufferHandle handle, const Buffer::Desc& desc)
    -> std::expected<BufferHandle, Error>
{
    m_mainThread.assertSameThread();
    return Buffer::create(*this, desc)
        .transform([&](auto&& buffer) {
            retire(m_buffers.replace(handle, std::move(buffer)));
            return handle;
        });
}

auto Device::replace(ImageHandle handle, const Image::Desc& desc)
    -> std::expected<ImageHandle, Error>
{
    m_mainThread.assertSameThread();
    return Image::create(*this, desc)
        .transform([&](auto&& image) {
            retire(m_images.replace(handle, std::move(image)));
            return handle;
        });
}

auto Device::replace(ImageViewHandle view, ImageHandle image, const ImageView::Desc& desc)
    -> std::expected<ImageViewHandle, Error>
{
    m_mainThread.assertSameThread();
    const auto& source = get(image);
    return ImageView::create(*this, source.vk(), image, source.type(),
        detail::mipExtent(source.extent(), desc.range.baseMipLevel), source.format(), desc)
        .and_then([&](auto&& imageView) -> std::expected<ImageViewHandle, Error> {
            auto& oldView = m_imageViews.get(view);
            if (auto written = m_bindlessHeap.writeImageView(*this, imageView, desc.usage, &oldView); !written)
                return std::unexpected{ written.error() };

            // The new view reuses the old one's slots; one for a usage bit it drops goes back to the heap.
            const RetiredSlots dropped{
                .sampled = imageView.sampledDescriptor() ? std::nullopt : oldView.sampledDescriptor(),
                .storage = imageView.storageDescriptor() ? std::nullopt : oldView.storageDescriptor(),
            };
            retire(m_imageViews.replace(view, std::move(imageView)), dropped);
            return view;
        });
}

auto Device::free(BufferHandle handle) -> void
{
    m_mainThread.assertSameThread();
    retire(m_buffers.pop(handle));
}

auto Device::free(ImageHandle handle) -> void
{
    m_mainThread.assertSameThread();
    retire(m_images.pop(handle));
}

auto Device::free(ImageViewHandle handle) -> void
{
    m_mainThread.assertSameThread();
    const auto& view = m_imageViews.get(handle);
    const RetiredSlots slots{ .sampled = view.sampledDescriptor(), .storage = view.storageDescriptor() };
    retire(m_imageViews.pop(handle), slots);
}

auto Device::free(SamplerHandle handle) -> void
{
    m_mainThread.assertSameThread();
    const RetiredSlots slots{ .sampler = m_samplers.get(handle).descriptor() };
    retire(m_samplers.pop(handle), slots);
}

auto Device::supportsMipGeneration(Format format) const -> bool
{
    // Depth/stencil blits must use nearest filtering, so linear mip generation never applies.
    if (deriveImageAspectFlags(format) != vk::ImageAspectFlagBits::eColor)
        return false;

    constexpr auto required = vk::FormatFeatureFlagBits::eBlitSrc | vk::FormatFeatureFlagBits::eBlitDst |
                              vk::FormatFeatureFlagBits::eSampledImageFilterLinear;
    const auto features = m_physicalDevice.getFormatProperties(toVulkan(format)).optimalTilingFeatures;
    return (features & required) == required;
}

auto Device::retireValue() const noexcept -> TimelineValue
{
    return m_graphicsQueue.lastSubmitted() + 1;
}

auto Device::setFrameCompleted(TimelineValue frame) -> void
{
    m_mainThread.assertSameThread();
#ifndef NDEBUG
    // Collecting past what the GPU reached destroys resources that in-flight work still reads.
    const auto completed = m_graphicsQueue.completed();
    assert((!completed || frame <= *completed) && "setFrameCompleted: the GPU has not reached this timeline value");
#endif
    m_deletionQueue.collect(frame);
    m_allocator.setCurrentFrame(frame);
}

auto Device::memoryStats() const -> MemoryStats
{
    return m_allocator.memoryStats();
}

auto Device::upload(BufferHandle dst, std::span<const std::byte> data, std::size_t alignment,
    std::size_t dstOffset) -> std::expected<void, Error>
{
    m_mainThread.assertSameThread();
    auto uploaded = m_uploadManager->upload(get(dst), data, alignment, dstOffset);
    if (uploaded)
        m_queuedUploadBytes += data.size();
    return uploaded;
}

auto Device::upload(ImageHandle dst, std::span<const std::byte> data, bool generateMips,
    std::optional<ResourceState> finalState) -> std::expected<void, Error>
{
    m_mainThread.assertSameThread();
    auto uploaded = m_uploadManager->upload(dst, data, generateMips, finalState);
    if (uploaded)
        m_queuedUploadBytes += data.size();
    return uploaded;
}

auto Device::uploadRegion(ImageHandle dst, ImageRegion region, std::span<const std::byte> data,
    ResourceState current, ResourceState finalState) -> std::expected<void, Error>
{
    m_mainThread.assertSameThread();
    auto uploaded = m_uploadManager->uploadRegion(dst, region, data, current, finalState);
    if (uploaded)
        m_queuedUploadBytes += data.size();
    return uploaded;
}

auto Device::flushUploads() -> std::expected<std::optional<TimelineValue>, Error>
{
    m_mainThread.assertSameThread();
    return m_uploadManager->flushPending(m_graphicsQueue);
}

auto Device::createCommandBuffer(const CommandBuffer::Desc& desc) const -> std::expected<CommandBuffer, Error>
{
    return CommandBuffer::create(*this, desc);
}

auto Device::createCommandPool(const CommandPool::Desc& desc) const -> std::expected<CommandPool, Error>
{
    return CommandPool::create(*this, desc);
}

auto Device::createPipeline(const Pipeline::GraphicsDesc& desc) const -> std::expected<Pipeline, Error>
{
    m_pipelineCreated = true;
    return Pipeline::create(*this, m_pipelineCache, desc);
}

auto Device::startPipeline(core::JobSystem* jobs, const Pipeline::GraphicsDesc& desc) const
    -> std::expected<PendingPipeline, Error>
{
    m_mainThread.assertSameThread();
    m_pipelineCreated = true;
    return PendingPipeline::start(*this, jobs, m_pipelineCache, desc);
}

auto Device::createQueryPool(const QueryPool::Desc& desc) const -> std::expected<QueryPool, Error>
{
    return QueryPool::create(*this, desc, m_graphicsQueue.family());
}

auto Device::createPipeline(const Pipeline::ComputeDesc& desc) const -> std::expected<Pipeline, Error>
{
    m_pipelineCreated = true;
    return Pipeline::create(*this, m_pipelineCache, desc);
}

auto Device::pipelineCacheName() const -> std::string
{
    const auto& properties = m_properties.core.properties;
    return std::format("{:x}-{:x}-{:x}.bin", properties.vendorID, properties.deviceID, properties.driverVersion);
}

auto Device::loadPipelineCache(std::span<const std::byte> data) -> void
{
    m_mainThread.assertSameThread();
    assert(!m_pipelineCreated && "loadPipelineCache: a pipeline was already created with the empty cache");

    const auto& properties = m_properties.core.properties;
    detail::PipelineCacheIdentity identity{ .vendorID = properties.vendorID, .deviceID = properties.deviceID };
    std::ranges::copy(properties.pipelineCacheUUID, identity.uuid.begin());

    if (const auto check = detail::checkPipelineCacheHeader(data, identity); check != detail::PipelineCacheCheck::Match)
    {
        log::warn("Ignoring the pipeline cache data: {}", describePipelineCacheCheck(check));
        return;
    }

    auto cache = createPipelineCache(m_device, data);
    if (!cache)
    {
        log::warn("Ignoring the pipeline cache data: the driver rejected it ({})", describe(cache.error()));
        return;
    }
    m_pipelineCache = std::move(*cache);
}

auto Device::pipelineCacheData() const -> std::expected<std::vector<std::byte>, Error>
{
    auto data = m_pipelineCache.getData();
    if (!data.has_value())
        return makeError(toRHI(data.error()));

    const auto bytes = std::as_bytes(std::span{ *data });
    return std::vector<std::byte>{ bytes.begin(), bytes.end() };
}

auto Device::createSemaphore(const Semaphore::Desc& desc) const -> std::expected<Semaphore, Error>
{
    return Semaphore::create(m_device, desc);
}

auto Device::createSwapchain(const Swapchain::Desc& desc) -> std::expected<Swapchain, Error>
{
    m_mainThread.assertSameThread();
    return Swapchain::create(*this, desc);
}

auto Device::createSwapchain(const Swapchain::RecreateDesc& desc) -> std::expected<Swapchain, Error>
{
    m_mainThread.assertSameThread();
    // Create first: if it fails, the old swapchain stays whole and its views are not freed (twice, on a retry).
    auto swapchain = Swapchain::create(*this, desc);
    if (!swapchain)
        return swapchain;

    for (const auto imageView : desc.oldSwapchain.imageViews())
    {
        free(imageView);
    }
    return swapchain;
}

auto Device::waitIdle() const noexcept -> void
{
    std::ignore = m_device.waitIdle();
}

namespace detail
{
auto QueueFamilySelection::isComplete(bool presentation) const -> bool
{
    return graphics != noQueueFamily && (!presentation || present != noQueueFamily) &&
           compute != noQueueFamily && transfer != noQueueFamily;
}

auto rankPhysicalDevice(const DeviceCandidate& candidate) -> std::optional<std::uint64_t>
{
    if (!candidate.queuesComplete || !candidate.extensionsSupported || candidate.missingFeature ||
        candidate.apiVersion < minApiVersion)
        return std::nullopt;

    // Better kinds have lower enum values; invert so the kind outweighs any image limit.
    const auto kindScore = static_cast<std::uint64_t>(DeviceKind::Other) - static_cast<std::uint64_t>(candidate.kind);
    return (kindScore << 32) | candidate.maxImageDimension2D;
}

auto matchesDeviceName(std::string_view deviceName, std::string_view filter) -> bool
{
    if (filter.empty())
        return true;
    const auto lower = [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); };
    return !std::ranges::search(deviceName, filter, {}, lower, lower).empty();
}

auto pickQueueFamilies(std::span<const QueueFamilyInfo> families, bool presentation) -> QueueFamilySelection
{
    QueueFamilySelection selection;
    for (std::uint32_t i = 0; i < families.size(); ++i)
    {
        const auto& family = families[i];

        // Graphics queue (required)
        if (family.graphics && selection.graphics == noQueueFamily)
            selection.graphics = i;

        // Dedicated compute queue
        if (family.compute && !family.graphics && selection.compute == noQueueFamily)
            selection.compute = i;

        // Dedicated transfer queue
        if (family.transfer && !family.graphics && !family.compute && selection.transfer == noQueueFamily)
            selection.transfer = i;

        // Present queue: prefer the graphics family. Headless has no surface to present to.
        if (presentation && family.present && (selection.present == noQueueFamily || i == selection.graphics))
            selection.present = i;
    }

    // Fallback: graphics for compute/transfer if no dedicated family exists.
    if (selection.compute == noQueueFamily)
        selection.compute = selection.graphics;
    if (selection.transfer == noQueueFamily)
        selection.transfer = selection.graphics;

    // No fallback for present, so the selection stays incomplete without a present-capable family.
    return selection;
}

auto checkPipelineCacheHeader(std::span<const std::byte> data, const PipelineCacheIdentity& identity)
    -> PipelineCacheCheck
{
    // VkPipelineCacheHeaderVersionOne: headerSize, headerVersion, vendorID, deviceID, then pipelineCacheUUID.
    constexpr std::size_t headerSize{ 4 * sizeof(std::uint32_t) + 16 };
    constexpr std::uint32_t headerVersionOne{ 1 }; // VK_PIPELINE_CACHE_HEADER_VERSION_ONE
    if (data.size() < headerSize)
        return PipelineCacheCheck::Truncated;

    const auto field = [&data](std::size_t index) { return readLittleEndian32(data.subspan(4 * index).first<4>()); };
    // A later header version may be longer; data shorter than the size it states is cut off.
    if (field(0) < headerSize || data.size() < field(0))
        return PipelineCacheCheck::Truncated;
    if (field(1) != headerVersionOne)
        return PipelineCacheCheck::UnknownVersion;
    if (field(2) != identity.vendorID)
        return PipelineCacheCheck::OtherVendor;
    if (field(3) != identity.deviceID)
        return PipelineCacheCheck::OtherDevice;

    const auto uuid = std::as_bytes(std::span{ identity.uuid });
    if (!std::ranges::equal(data.subspan(16, uuid.size()), uuid))
        return PipelineCacheCheck::OtherDriver;
    return PipelineCacheCheck::Match;
}
}

auto Device::create(const vk::raii::Instance& instance, const vk::raii::SurfaceKHR& surface, const Desc& desc)
    -> std::expected<std::unique_ptr<Device>, Error>
{
    auto physicalDevice = createPhysicalDevice(instance, surface, desc.deviceName);
    if (!physicalDevice)
        return std::unexpected{ physicalDevice.error() };

    const bool presentation = *surface != nullptr;
    auto queueFamilies = queryQueueFamilies(*physicalDevice, surface);
    if (!queueFamilies.isComplete(presentation))
        return makeError(ErrorCode::InitializationFailed);

    auto capabilities = queryCapabilities(*physicalDevice);
    auto properties = queryProperties(*physicalDevice);

    auto device = createDevice(*physicalDevice, capabilities, queueFamilies, presentation);
    if (!device)
        return std::unexpected{ device.error() };

    auto allocator = Allocator::create(instance, *device, *physicalDevice, capabilities.memoryBudget);
    if (!allocator)
        return std::unexpected{ allocator.error() };

    std::optional<Queue> presentQueue;
    if (presentation)
    {
        auto queue = createQueue(*device, "PresentQueue", queueFamilies.present);
        if (!queue)
            return std::unexpected{ queue.error() };
        presentQueue.emplace(std::move(*queue));
    }

    auto transferQueue = createQueue(*device, "TransferQueue", queueFamilies.transfer);
    if (!transferQueue)
        return std::unexpected{ transferQueue.error() };

    auto computeQueue = createQueue(*device, "ComputeQueue", queueFamilies.compute);
    if (!computeQueue)
        return std::unexpected{ computeQueue.error() };

    auto graphicsQueue = createQueue(*device, "GraphicsQueue", queueFamilies.graphics);
    if (!graphicsQueue)
        return std::unexpected{ graphicsQueue.error() };

    // Desc's defaults, clamped to what the device allows for update-after-bind descriptors.
    constexpr BindlessHeap::Desc wanted{};
    const auto& limits = properties.vk12;
    auto bindless = BindlessHeap::create(*device,
        BindlessHeap::Desc{
            .maxSampledImages = std::min({ wanted.maxSampledImages,
                limits.maxPerStageDescriptorUpdateAfterBindSampledImages,
                limits.maxDescriptorSetUpdateAfterBindSampledImages }),
            .maxStorageImages = std::min({ wanted.maxStorageImages,
                limits.maxPerStageDescriptorUpdateAfterBindStorageImages,
                limits.maxDescriptorSetUpdateAfterBindStorageImages }),
            .maxSamplers = std::min({ wanted.maxSamplers,
                limits.maxPerStageDescriptorUpdateAfterBindSamplers,
                limits.maxDescriptorSetUpdateAfterBindSamplers }),
        });
    if (!bindless)
        return std::unexpected{ bindless.error() };

    auto pipelineLayout = createPipelineLayout(*device, *bindless);
    if (!pipelineLayout)
        return std::unexpected{ pipelineLayout.error() };

    // Empty: loadPipelineCache() fills it once the caller has read the data for this device (pipelineCacheName).
    auto pipelineCache = createPipelineCache(*device, {});
    if (!pipelineCache)
        return std::unexpected{ pipelineCache.error() };

    auto result = std::unique_ptr<Device>{ new Device(
        std::move(*physicalDevice),
        std::move(*device),
        std::move(*allocator),
        std::move(*graphicsQueue),
        std::move(*computeQueue),
        std::move(*transferQueue),
        std::move(presentQueue),
        capabilities,
        properties,
        std::move(*bindless),
        std::move(*pipelineLayout),
        std::move(*pipelineCache)) };

    // Created after the Device exists because UploadManager::create calls back into
    // device.createBuffer / createCommandPool. Flushes on the graphics queue for now.
    auto uploadManager = UploadManager::create(*result, result->graphicsQueue().family(), {});
    if (!uploadManager)
        return std::unexpected{ uploadManager.error() };
    result->m_uploadManager.emplace(std::move(*uploadManager));

    return result;
}

auto Device::createPhysicalDevice(const vk::raii::Instance& instance, const vk::raii::SurfaceKHR& surface,
    std::string_view deviceName)
    -> std::expected<vk::raii::PhysicalDevice, Error>
{
    auto enumerated = instance.enumeratePhysicalDevices();
    if (!enumerated.has_value())
        return makeError(toRHI(enumerated.error()));

    auto& physicalDevices = *enumerated;

    if (physicalDevices.empty())
        return makeError(ErrorCode::NoSuitableDevice);

    const bool presentation = *surface != nullptr;

    // Ties go to the earlier device, so enumeration order is only the last resort.
    std::optional<std::size_t> best;
    std::uint64_t bestScore{ 0 };
    for (std::size_t i = 0; i < physicalDevices.size(); ++i)
    {
        const auto& physicalDevice = physicalDevices[i];
        const auto properties = physicalDevice.getProperties();
        if (!detail::matchesDeviceName(properties.deviceName.data(), deviceName))
            continue;

        // A device below 1.3 is rejected anyway, and its features can't be queried against the table.
        const bool apiSupported = properties.apiVersion >= detail::minApiVersion;
        const detail::DeviceCandidate candidate{
            .kind = toDeviceKind(properties.deviceType),
            .apiVersion = properties.apiVersion,
            .maxImageDimension2D = properties.limits.maxImageDimension2D,
            .queuesComplete = queryQueueFamilies(physicalDevice, surface).isComplete(presentation),
            .extensionsSupported = supportsExtensions(physicalDevice, presentation),
            .missingFeature = apiSupported ? findMissingFeature(physicalDevice) : std::nullopt,
        };
        if (candidate.missingFeature)
        {
            log::warn("Skipping GPU '{}': it lacks the required Vulkan feature {}",
                properties.deviceName.data(), *candidate.missingFeature);
        }

        const auto score = detail::rankPhysicalDevice(candidate);
        if (score && (!best || *score > bestScore))
        {
            best = i;
            bestScore = *score;
        }
    }

    if (!best)
        return makeError(ErrorCode::NoSuitableDevice);
    return physicalDevices[*best];
}

auto Device::queryQueueFamilies(const vk::raii::PhysicalDevice& physicalDevice,
    const vk::raii::SurfaceKHR& surface)
    -> QueueFamilyIndices
{
    const auto properties = physicalDevice.getQueueFamilyProperties();
    std::vector<detail::QueueFamilyInfo> families;
    families.reserve(properties.size());
    for (std::uint32_t i = 0; i < properties.size(); ++i)
    {
        const auto flags = properties[i].queueFlags;
        bool canPresent{ false };
        if (*surface)
        {
            auto support = physicalDevice.getSurfaceSupportKHR(i, *surface);
            canPresent = support.has_value() && *support;
        }
        families.push_back({
            .graphics = static_cast<bool>(flags & vk::QueueFlagBits::eGraphics),
            .compute = static_cast<bool>(flags & vk::QueueFlagBits::eCompute),
            .transfer = static_cast<bool>(flags & vk::QueueFlagBits::eTransfer),
            .present = canPresent,
        });
    }
    return detail::pickQueueFamilies(families, *surface != nullptr);
}

auto Device::createQueue(const vk::raii::Device& device, std::string_view name, std::uint32_t queueFamily)
    -> std::expected<Queue, Error>
{
    auto queue = device.getQueue(queueFamily, 0);
    debug::setName(device, *queue, name);

    auto semaphore = Semaphore::create(device,
        Semaphore::Desc{
            .name = std::format("{}TimelineSemaphore", name),
            .type = Semaphore::Type::Timeline,
        });
    if (!semaphore)
        return std::unexpected{ semaphore.error() };

    return Queue{ std::move(queue), std::move(*semaphore), queueFamily };
}

auto Device::createDevice(const vk::raii::PhysicalDevice& pd, const Capabilities& capabilities,
    const QueueFamilyIndices& queueFamilyIndices, bool presentation)
    -> std::expected<vk::raii::Device, Error>
{
    auto features = createFeatureChain(capabilities);

    std::set uniqueQueueFamilies{
        queueFamilyIndices.graphics,
        queueFamilyIndices.compute,
        queueFamilyIndices.transfer,
    };
    if (presentation)
        uniqueQueueFamilies.insert(queueFamilyIndices.present);

    auto queuePriority = 1.0f;
    std::vector<vk::DeviceQueueCreateInfo> queueCreateInfos;
    for (std::uint32_t family : uniqueQueueFamilies)
    {
        queueCreateInfos.emplace_back(
            vk::DeviceQueueCreateInfo{
                .queueFamilyIndex = family,
                .queueCount = 1,
                .pQueuePriorities = &queuePriority,
            });
    }

    auto extensions = queryExtensions(capabilities, presentation);

    auto deviceInfo = vk::DeviceCreateInfo{}
                          .setPNext(&features.get<vk::PhysicalDeviceFeatures2>())
                          .setQueueCreateInfos(queueCreateInfos)
                          .setPEnabledExtensionNames(extensions);

    auto device = pd.createDevice(deviceInfo);
    if (!device.has_value())
        return makeError(toRHI(device.error()));

    return std::move(*device);
}

auto Device::queryCapabilities(const vk::raii::PhysicalDevice& pd) -> Capabilities
{
    auto features = pd.getFeatures2< //
        vk::PhysicalDeviceFeatures2,
        vk::PhysicalDeviceVulkan11Features,
        vk::PhysicalDeviceVulkan12Features,
        vk::PhysicalDeviceVulkan13Features,
        vk::PhysicalDeviceMeshShaderFeaturesEXT>();
    const auto& meshShaderFeatures = features.get<vk::PhysicalDeviceMeshShaderFeaturesEXT>();

    // Optional: without it VMA estimates usage and budget (MemoryStats::budgetFromDriver).
    auto availableExtensions = pd.enumerateDeviceExtensionProperties();
    const bool memoryBudget = availableExtensions.has_value() &&
                              std::ranges::any_of(*availableExtensions, [](const auto& available) {
                                  return std::string_view{ available.extensionName } == std::string_view{ vk::EXTMemoryBudgetExtensionName };
                              });

    return Capabilities{
        .meshShaders = meshShaderFeatures.meshShader && meshShaderFeatures.taskShader,
        .memoryBudget = memoryBudget,
    };
}

auto Device::requiredExtensions(bool presentation) -> std::vector<const char*>
{
    std::vector<const char*> extensions;
    if (presentation)
        extensions.assign(presentationExtensions.begin(), presentationExtensions.end());
    return extensions;
}

auto Device::queryExtensions(const Capabilities& caps, bool presentation) -> std::vector<const char*>
{
    auto extensions = requiredExtensions(presentation);

    if (caps.meshShaders)
    {
        extensions.emplace_back(vk::EXTMeshShaderExtensionName);
    }
    if (caps.memoryBudget)
        extensions.emplace_back(vk::EXTMemoryBudgetExtensionName);

    return extensions;
}

auto Device::supportsExtensions(const vk::raii::PhysicalDevice& pd, bool presentation) -> bool
{
    auto availableExtensions = pd.enumerateDeviceExtensionProperties();
    if (!availableExtensions.has_value())
        return false;

    return std::ranges::all_of(requiredExtensions(presentation),
        [&availableExtensions](const auto& required) {
            return std::ranges::any_of(*availableExtensions,
                [&required](const auto& available) {
                    return std::string_view{ available.extensionName } == std::string_view{ required };
                });
        });
}

auto Device::createFeatureChain(const Capabilities& capabilities) -> FeatureChain
{
    // Selection already rejected a device that lacks one of these (findMissingFeature).
    FeatureChain featureChain;
    for (const auto& feature : requiredFeatures)
        flagIn(featureChain, feature.flag) = vk::True;

    // Only chained (and its extension only enabled) where the device has mesh shaders.
    if (capabilities.meshShaders)
    {
        featureChain
            .get<vk::PhysicalDeviceMeshShaderFeaturesEXT>() //
            .setMeshShader(true)
            .setTaskShader(true);
    }
    else
    {
        featureChain.unlink<vk::PhysicalDeviceMeshShaderFeaturesEXT>();
    }

    return featureChain;
}

auto Device::createPipelineLayout(const vk::raii::Device& device, const BindlessHeap& bindlessHeap)
    -> std::expected<vk::raii::PipelineLayout, Error>
{
    // 128 bytes is the minimum maxPushConstantsSize every device guarantees. One range for all stages
    // keeps every pipeline layout-compatible, so the bindless set survives pipeline changes.
    const auto setLayout = bindlessHeap.layout();
    const vk::PushConstantRange pushConstants{
        .stageFlags = vk::ShaderStageFlagBits::eAll,
        .offset = 0,
        .size = CommandBuffer::maxPushConstantSize,
    };

    auto layout = device.createPipelineLayout(vk::PipelineLayoutCreateInfo{
        .setLayoutCount = 1,
        .pSetLayouts = &setLayout,
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &pushConstants,
    });
    if (!layout.has_value())
        return makeError(toRHI(layout.error()));

    debug::setName(device, **layout, "SharedPipelineLayout");
    return std::move(*layout);
}

auto Device::createPipelineCache(const vk::raii::Device& device, std::span<const std::byte> data)
    -> std::expected<vk::raii::PipelineCache, Error>
{
    const vk::PipelineCacheCreateInfo createInfo{
        .initialDataSize = data.size(),
        .pInitialData = data.data(),
    };

    // Not device.createPipelineCache: a debug build of Vulkan-Hpp asserts on any failure (VULKAN_HPP_ASSERT_ON_RESULT)
    // instead of returning it, and a driver may reject data whose header matched (NVIDIA does, for a cut-off file).
    vk::PipelineCache::NativeType handle{ nullptr };
    const auto result = vk::Result{ device.getDispatcher()->vkCreatePipelineCache(
        static_cast<vk::Device::NativeType>(*device),
        reinterpret_cast<const vk::PipelineCacheCreateInfo::NativeType*>(&createInfo),
        nullptr,
        &handle) };
    if (result != vk::Result::eSuccess)
        return makeError(toRHI(result));

    vk::raii::PipelineCache cache{ device, handle };
    debug::setName(device, *cache, "PipelineCache");
    return cache;
}

auto Device::queryProperties(const vk::raii::PhysicalDevice& pd) -> Properties
{
    auto props = pd.getProperties2<
        vk::PhysicalDeviceProperties2,
        vk::PhysicalDeviceVulkan11Properties,
        vk::PhysicalDeviceVulkan12Properties,
        vk::PhysicalDeviceVulkan13Properties>();

    return Properties{
        .core = props.get<vk::PhysicalDeviceProperties2>(),
        .vk11 = props.get<vk::PhysicalDeviceVulkan11Properties>(),
        .vk12 = props.get<vk::PhysicalDeviceVulkan12Properties>(),
        .vk13 = props.get<vk::PhysicalDeviceVulkan13Properties>(),
    };
}
}
