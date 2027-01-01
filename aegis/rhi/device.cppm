module;
#include <cassert>

export module aegis.rhi:device;
import std;
import :buffer;
import :command_buffer;
import :command_pool;
import :deletion_queue;
import :image;
import :image_view;
import :memory;
import :memory_stats;
import :pipeline;
import :query;
import :queue;
import :resource_pool;
import :sampler;
import :swapchain;
import :upload_manager;
import aegis.core;
import aegis.rhi.types;
import vulkan;

export namespace aegis::rhi::detail
{
/// @brief The kind of a physical device, in the order device selection prefers (best first).
enum class DeviceKind : std::uint8_t
{
    Discrete,
    Integrated,
    Virtual,
    Cpu,
    Other,
};

/// @brief What device selection knows about a physical device. Plain values, so a test TU can build one.
struct DeviceCandidate
{
    DeviceKind kind{ DeviceKind::Other };
    std::uint32_t apiVersion{ 0 };
    std::uint32_t maxImageDimension2D{ 0 };
    bool queuesComplete{ false };
    bool extensionsSupported{ false };
    /// @brief The first required feature the device lacks (its Vulkan name), or none.
    std::optional<std::string_view> missingFeature;
};

/// @brief The lowest Vulkan version the engine runs on (1.3.0, as vk::makeApiVersion(0, 1, 3, 0)).
inline constexpr std::uint32_t minApiVersion{ (1u << 22) | (3u << 12) };

/// @brief Scores a physical device; the highest score wins.
/// @return std::nullopt if the device cannot run the engine (API below 1.3, missing extensions,
///         queue families or required features). The device kind dominates (discrete > integrated > virtual > CPU > other);
///         maxImageDimension2D only breaks ties within a kind.
[[nodiscard]] auto rankPhysicalDevice(const DeviceCandidate& candidate) -> std::optional<std::uint64_t>;

/// @brief Whether 'deviceName' contains 'filter', ignoring case. An empty filter matches every name.
[[nodiscard]] auto matchesDeviceName(std::string_view deviceName, std::string_view filter) -> bool;

/// @brief What one queue family can do.
struct QueueFamilyInfo
{
    bool graphics{ false };
    bool compute{ false };
    bool transfer{ false };
    bool present{ false }; // Can present to the surface; always false when headless
};

inline constexpr std::uint32_t noQueueFamily{ std::numeric_limits<std::uint32_t>::max() };

/// @brief The queue family index chosen for each role, or noQueueFamily.
struct QueueFamilySelection
{
    std::uint32_t graphics{ noQueueFamily };
    std::uint32_t compute{ noQueueFamily };
    std::uint32_t transfer{ noQueueFamily };
    std::uint32_t present{ noQueueFamily };

    /// @param presentation Whether a present family is required (false when headless).
    [[nodiscard]] auto isComplete(bool presentation) const -> bool;
};

/// @brief Assigns queue families to roles. Compute and transfer prefer a dedicated family and fall
///        back to the graphics family; present prefers the graphics family and never falls back
///        (a family that cannot present to the surface must not be used for it).
/// @param presentation Whether a surface exists. Without one, 'present' stays noQueueFamily.
[[nodiscard]] auto pickQueueFamilies(std::span<const QueueFamilyInfo> families, bool presentation)
    -> QueueFamilySelection;

/// @brief The device and driver pipeline cache data must come from: the fields of its header
///        (VkPipelineCacheHeaderVersionOne) that name them.
struct PipelineCacheIdentity
{
    std::uint32_t vendorID{ 0 };
    std::uint32_t deviceID{ 0 };
    std::array<std::uint8_t, 16> uuid{}; // VkPhysicalDeviceProperties::pipelineCacheUUID
};

/// @brief Whether pipeline cache data fits a device, by its header, or why not.
enum class PipelineCacheCheck : std::uint8_t
{
    Match,
    Truncated,      // Shorter than the header, or than the header size it states
    UnknownVersion, // Not VK_PIPELINE_CACHE_HEADER_VERSION_ONE
    OtherVendor,
    OtherDevice,
    OtherDriver, // Another pipelineCacheUUID: another driver or driver version
};

/// @brief Reads the header of pipeline cache data (as vkGetPipelineCacheData writes it, least significant byte
///        first) and compares it with 'identity'. Only the header: the driver checks the rest.
[[nodiscard]] auto checkPipelineCacheHeader(std::span<const std::byte> data, const PipelineCacheIdentity& identity)
    -> PipelineCacheCheck;
}

export namespace aegis::rhi
{
/// @brief The logical device: creates, replaces and frees resources, and uploads to them.
/// @note Only the main thread, the one that creates the device, may call its mutating functions; a debug build
///       asserts it (docs/adr/0014-main-thread-owns-the-device.md).
class Device
{
    friend class Context;
    friend class PendingPipeline; // Counts the pipelines in creation

public:
    struct Desc
    {
        /// @brief If not empty, only a device whose name contains this (case-insensitive) is used, and
        ///        creation fails if none does. Empty picks the best device (detail::rankPhysicalDevice).
        std::string deviceName;
    };

    struct Properties
    {
        vk::PhysicalDeviceProperties2 core;
        vk::PhysicalDeviceVulkan11Properties vk11;
        vk::PhysicalDeviceVulkan12Properties vk12;
        vk::PhysicalDeviceVulkan13Properties vk13;
    };

    struct Capabilities
    {
        bool meshShaders{ false };
        /// @brief VK_EXT_memory_budget: memoryStats() reads usage and budget from the driver.
        bool memoryBudget{ false };
    };

    /// @brief Required only with a surface: a headless device never presents.
    static constexpr std::array presentationExtensions{
        vk::KHRSwapchainExtensionName,
    };

    /// @brief Waits for the GPU first: destroying resources it may still use is invalid.
    ~Device();

    [[nodiscard]] auto operator->() const noexcept -> const vk::raii::Device* { return &m_device; }
    [[nodiscard]] auto operator*() const noexcept -> const vk::raii::Device& { return m_device; }

    [[nodiscard]] auto physicalDevice() const noexcept -> const vk::raii::PhysicalDevice&;
    [[nodiscard]] auto device() const noexcept -> const vk::raii::Device& { return m_device; }
    [[nodiscard]] auto allocator() const noexcept -> const Allocator& { return m_allocator; }
    [[nodiscard]] auto graphicsQueue() noexcept -> Queue& { return m_graphicsQueue; }
    [[nodiscard]] auto presentQueue() noexcept -> Queue&
    {
        assert(m_presentQueue && "A headless device has no present queue");
        return *m_presentQueue;
    }

    /// @brief Created without a surface: no present queue, and no swapchain can be created.
    [[nodiscard]] auto headless() const noexcept -> bool { return !m_presentQueue; }
    [[nodiscard]] auto properties() const noexcept -> const Properties& { return m_properties; }
    [[nodiscard]] auto capabilities() const noexcept -> const Capabilities& { return m_capabilities; }
    /// @brief Whether the driver renders on the CPU (lavapipe), so its images differ from a GPU's in more than rounding.
    [[nodiscard]] auto isSoftware() const noexcept -> bool
    {
        return m_properties.core.properties.deviceType == vk::PhysicalDeviceType::eCpu;
    }
    [[nodiscard]] auto bindlessHeap() const noexcept -> const BindlessHeap& { return m_bindlessHeap; }

    /// @brief The layout every pipeline uses: set 0 is the bindless heap, plus
    ///        CommandBuffer::maxPushConstantSize bytes of push constants visible to all stages.
    [[nodiscard]] auto pipelineLayout() const noexcept -> vk::PipelineLayout { return *m_pipelineLayout; }

    /// @brief The file name for this device's pipeline cache data, `<vendorID>-<deviceID>-<driverVersion>.bin` in
    ///        hex, so another GPU or driver gets a file of its own. The rhi reads and writes no files; the caller does.
    [[nodiscard]] auto pipelineCacheName() const -> std::string;

    /// @brief The pipeline cache createPipeline() uses, for pipelines created elsewhere (ImGui's, through
    ///        ImGuiBackend). loadPipelineCache() replaces it.
    [[nodiscard]] auto pipelineCache() const noexcept -> vk::PipelineCache { return *m_pipelineCache; }

    /// @brief Replaces the empty pipeline cache every pipeline is created with by one holding 'data', as
    ///        pipelineCacheData() returned it on an earlier run. Call it before the first pipeline is created
    ///        (asserted).
    /// @note Data from another device or driver, or data the driver rejects, is ignored with a warning: the cache
    ///       stays empty and pipelines compile as they would without one.
    auto loadPipelineCache(std::span<const std::byte> data) -> void;

    /// @brief What the pipeline cache holds now, the loaded data and every pipeline created since, to store for
    ///        the next run's loadPipelineCache().
    [[nodiscard]] auto pipelineCacheData() const -> std::expected<std::vector<std::byte>, Error>;

    /// @note A returned reference stays valid until the resource is freed or replaced; creating other
    ///       resources never moves it.
    [[nodiscard]] auto get(BufferHandle handle) const -> const Buffer& { return m_buffers.get(handle); }
    [[nodiscard]] auto get(ImageHandle handle) const -> const Image& { return m_images.get(handle); }

    [[nodiscard]] auto get(ImageViewHandle handle) const -> const ImageView&
    {
        return m_imageViews.get(handle);
    }

    [[nodiscard]] auto get(SamplerHandle handle) const -> const Sampler& { return m_samplers.get(handle); }

    /// @brief Whether the handle still names a live resource: false once it is freed, also after its slot
    ///        holds a new resource. replace() keeps a handle alive.
    [[nodiscard]] auto isAlive(BufferHandle handle) const noexcept -> bool { return m_buffers.isAlive(handle); }
    [[nodiscard]] auto isAlive(ImageHandle handle) const noexcept -> bool { return m_images.isAlive(handle); }
    [[nodiscard]] auto isAlive(ImageViewHandle handle) const noexcept -> bool { return m_imageViews.isAlive(handle); }
    [[nodiscard]] auto isAlive(SamplerHandle handle) const noexcept -> bool { return m_samplers.isAlive(handle); }

    [[nodiscard]] auto createBuffer(const Buffer::Desc& desc) -> std::expected<BufferHandle, Error>;
    [[nodiscard]] auto createImage(const Image::Desc& desc) -> std::expected<ImageHandle, Error>;
    /// @brief A view of 'image', with its format and the extent of the view's base mip level.
    [[nodiscard]] auto createImageView(ImageHandle image, const ImageView::Desc& desc)
        -> std::expected<ImageViewHandle, Error>;
    /// @brief A view of a native image the rhi doesn't own (a swapchain image), which has no
    ///        ImageHandle to read 'extent' and 'format' from.
    [[nodiscard]] auto createImageView(vk::Image imageSrc, Extent3D extent, Format format, const ImageView::Desc& desc)
        -> std::expected<ImageViewHandle, Error>;
    [[nodiscard]] auto createSampler(const Sampler::Desc& desc) -> std::expected<SamplerHandle, Error>;

    auto replace(BufferHandle handle, const Buffer::Desc& desc)
        -> std::expected<BufferHandle, Error>;
    auto replace(ImageHandle handle, const Image::Desc& desc)
        -> std::expected<ImageHandle, Error>;
    /// @warning Rewrites the view's bindless descriptors in place, so no pending GPU work may still
    ///          read them; wait for the device to idle first (as Renderer::resize does).
    auto replace(ImageViewHandle view, ImageHandle image, const ImageView::Desc& desc)
        -> std::expected<ImageViewHandle, Error>;

    auto free(BufferHandle handle) -> void;
    auto free(ImageHandle handle) -> void;
    auto free(ImageViewHandle handle) -> void;
    auto free(SamplerHandle handle) -> void;

    /// @brief How many buffers, images, image views and samplers exist. A freed resource stops counting at
    ///        once, though its memory is released only when the GPU is done with it. For leak checks.
    struct LiveResources
    {
        std::size_t buffers{ 0 };
        std::size_t images{ 0 };
        std::size_t imageViews{ 0 };
        std::size_t samplers{ 0 };

        auto operator==(const LiveResources&) const -> bool = default;
    };
    [[nodiscard]] auto liveResources() const noexcept -> LiveResources
    {
        return { m_buffers.liveCount(), m_images.liveCount(), m_imageViews.liveCount(), m_samplers.liveCount() };
    }

    /// @brief The device's memory use per heap: what the engine allocated from each, and the process's usage and budget
    ///        (from the driver where the device has VK_EXT_memory_budget, MemoryStats::budgetFromDriver). A freed
    ///        resource's memory counts until the GPU is done with it (setFrameCompleted).
    [[nodiscard]] auto memoryStats() const -> MemoryStats;

    /// @brief Reports that the graphics queue reached 'frame', releasing everything retired at or
    ///        below it (see retireValue()).
    ///        Contract: 'frame' must be a value the GPU has reached on the graphics timeline, such
    ///        as one graphicsQueue().wait() returned true for. Any submit's value works,
    ///        not only a frame's: uploads, immediate commands and readbacks share the timeline.
    ///        A debug build asserts this against the timeline semaphore's counter.
    auto setFrameCompleted(TimelineValue frame) -> void;

    /// @brief Whether mips of 'format' can be generated on the GPU, which uses linear blits: the
    ///        format must support blit source/destination and linear filtering, and not be depth.
    [[nodiscard]] auto supportsMipGeneration(Format format) const -> bool;

    /// @brief Stages 'data' and records a copy into the buffer 'dst' at 'dstOffset'. Never blocks.
    /// @return ErrorCode::NotReady if the staging ring cannot fit it right now: flushUploads() (which
    ///         reclaims completed batches) and retry. Any other error is not retryable.
    [[nodiscard]] auto upload(BufferHandle dst, std::span<const std::byte> data,
        std::size_t alignment = 4, std::size_t dstOffset = 0) -> std::expected<void, Error>;

    /// @brief Stages 'data' and records a copy into every mip of the image 'dst'. Never blocks.
    /// @note With 'finalState' the batch leaves 'dst' in it; without, in ResourceState::copyDst
    ///       (copySrc when mips were generated) for the caller to transition. See
    ///       UploadManager::upload for the data layout the caller must match.
    [[nodiscard]] auto upload(ImageHandle dst, std::span<const std::byte> data, bool generateMips = false,
        std::optional<ResourceState> finalState = std::nullopt) -> std::expected<void, Error>;

    /// @brief Stages 'data', the texels of 'region' tightly packed, and records a copy into that region of the live
    ///        image 'dst', which keeps the rest of its texels. Never blocks.
    /// @param current The state 'dst' is in when the batch runs (rhi doesn't track image states); the batch leaves it
    ///        in 'finalState'. See UploadManager::uploadRegion.
    /// @return ErrorCode::NotReady if the staging ring cannot fit it right now: flushUploads() and retry.
    ///         ErrorCode::InvalidArgument for a region outside the image, or data that does not match it.
    [[nodiscard]] auto uploadRegion(ImageHandle dst, ImageRegion region, std::span<const std::byte> data,
        ResourceState current, ResourceState finalState) -> std::expected<void, Error>;

    /// @brief The bytes queued through upload and uploadRegion since the device was created: the sum of the 'data' sizes
    ///        of the uploads that returned success. A caller that spreads its uploads over frames reads it before and after a step
    ///        (the asset library's upload budget); flushUploads doesn't reset it.
    [[nodiscard]] auto queuedUploadBytes() const noexcept -> std::uint64_t { return m_queuedUploadBytes; }

    /// @brief Submits the open upload batch on the graphics queue and reclaims completed staging.
    /// @return The timeline value the submitted batch signals, or nullopt if nothing was submitted.
    ///         The queue's submit error if the submission failed; the batch is dropped then.
    [[nodiscard]] auto flushUploads() -> std::expected<std::optional<TimelineValue>, Error>;

    [[nodiscard]] auto createCommandBuffer(const CommandBuffer::Desc& desc) const
        -> std::expected<CommandBuffer, Error>;

    [[nodiscard]] auto createCommandPool(const CommandPool::Desc& desc) const
        -> std::expected<CommandPool, Error>;

    [[nodiscard]] auto createPipeline(const Pipeline::GraphicsDesc& desc) const
        -> std::expected<Pipeline, Error>;

    /// @brief Starts creating the graphics pipeline of 'desc' on a job of 'jobs' (null: at once, on this thread): the
    ///        job creates its shader modules and the pipeline, and PendingPipeline::take names it and returns the
    ///        creation's error, if any (docs/adr/0020-pipelines-compile-on-jobs.md). 'desc' and the code it names may
    ///        go once it returns. Main thread only.
    [[nodiscard]] auto startPipeline(core::JobSystem* jobs, const Pipeline::GraphicsDesc& desc) const -> PendingPipeline;

    /// @brief Creates a timestamp query pool for work on the graphics queue.
    [[nodiscard]] auto createQueryPool(const QueryPool::Desc& desc) const
        -> std::expected<QueryPool, Error>;

    [[nodiscard]] auto createPipeline(const Pipeline::ComputeDesc& desc) const
        -> std::expected<Pipeline, Error>;

    [[nodiscard]] auto createSemaphore(const Semaphore::Desc& desc) const
        -> std::expected<Semaphore, Error>;

    [[nodiscard]] auto createSwapchain(const Swapchain::Desc& desc)
        -> std::expected<Swapchain, Error>;

    [[nodiscard]] auto createSwapchain(const Swapchain::RecreateDesc& desc)
        -> std::expected<Swapchain, Error>;

    auto waitIdle() const noexcept -> void;

private:
    using FeatureChain = vk::StructureChain<
        vk::DeviceCreateInfo,
        vk::PhysicalDeviceFeatures2,
        vk::PhysicalDeviceVulkan11Features,
        vk::PhysicalDeviceVulkan12Features,
        vk::PhysicalDeviceVulkan13Features,
        vk::PhysicalDeviceMeshShaderFeaturesEXT>;

    using QueueFamilyIndices = detail::QueueFamilySelection;

    Device(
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
        vk::raii::PipelineCache pipelineCache);

    [[nodiscard]] static auto create(const vk::raii::Instance& instance, const vk::raii::SurfaceKHR& surface,
        const Desc& desc)
        -> std::expected<std::unique_ptr<Device>, Error>;

    [[nodiscard]] static auto createPhysicalDevice(const vk::raii::Instance& instance,
        const vk::raii::SurfaceKHR& surface, std::string_view deviceName)
        -> std::expected<vk::raii::PhysicalDevice, Error>;

    [[nodiscard]] static auto queryQueueFamilies(const vk::raii::PhysicalDevice& physicalDevice,
        const vk::raii::SurfaceKHR& surface)
        -> QueueFamilyIndices;

    [[nodiscard]] static auto createQueue(const vk::raii::Device& device, std::string_view name,
        std::uint32_t queueFamily)
        -> std::expected<Queue, Error>;

    [[nodiscard]] static auto createDevice(const vk::raii::PhysicalDevice& pd,
        const Capabilities& capabilities, const QueueFamilyIndices& queueFamilyIndices, bool presentation)
        -> std::expected<vk::raii::Device, Error>;

    [[nodiscard]] static auto queryCapabilities(const vk::raii::PhysicalDevice& pd) -> Capabilities;
    [[nodiscard]] static auto requiredExtensions(bool presentation) -> std::vector<const char*>;
    [[nodiscard]] static auto queryExtensions(const Capabilities& caps, bool presentation)
        -> std::vector<const char*>;
    [[nodiscard]] static auto supportsExtensions(const vk::raii::PhysicalDevice& pd, bool presentation)
        -> bool;
    [[nodiscard]] static auto createFeatureChain(const Capabilities& capabilities) -> FeatureChain;
    [[nodiscard]] static auto queryProperties(const vk::raii::PhysicalDevice& pd) -> Properties;
    [[nodiscard]] static auto createPipelineLayout(const vk::raii::Device& device,
        const BindlessHeap& bindlessHeap)
        -> std::expected<vk::raii::PipelineLayout, Error>;
    /// @param data Initial data whose header matched the device; empty for an empty cache.
    [[nodiscard]] static auto createPipelineCache(const vk::raii::Device& device, std::span<const std::byte> data)
        -> std::expected<vk::raii::PipelineCache, Error>;

    /// @brief The timeline value at which something freed now is safe to release. Already-submitted
    ///        work may reference it, and so may the work being recorded, whose submit is the next
    ///        on the graphics timeline at the earliest.
    ///        Contract: the next graphics submit signals this value, and the object is released once
    ///        setFrameCompleted() reports a value at or above it, which the GPU must have reached.
    ///        Values never decrease, since a failed submit leaves
    ///        lastSubmitted() unchanged, so the deletion queue receives them in order.
    [[nodiscard]] auto retireValue() const noexcept -> TimelineValue;

    /// @brief Bindless slots that go back to the heap with a retired object.
    struct RetiredSlots
    {
        std::optional<SampledImageDescriptor> sampled;
        std::optional<StorageImageDescriptor> storage;
        std::optional<SamplerDescriptor> sampler;
    };

    /// @brief Keeps 'object' alive, and 'slots' allocated, until retireValue() completes.
    template<typename T>
    auto retire(T&& object, RetiredSlots slots = {}) -> void;

    /// @brief Writes the bindless descriptors of the new 'view' and adds it to the pool.
    [[nodiscard]] auto addImageView(ImageView&& view, ImageUsage usage) -> std::expected<ImageViewHandle, Error>;

    vk::raii::PhysicalDevice m_physicalDevice;
    vk::raii::Device m_device;
    Allocator m_allocator;
    Queue m_graphicsQueue;
    Queue m_computeQueue;
    Queue m_transferQueue;
    std::optional<Queue> m_presentQueue; // nullopt when headless
    Properties m_properties;
    Capabilities m_capabilities;
    ResourcePool<Buffer> m_buffers;
    ResourcePool<Image> m_images;
    ResourcePool<ImageView> m_imageViews;
    ResourcePool<Sampler> m_samplers;
    DeletionQueue m_deletionQueue;
    BindlessHeap m_bindlessHeap;
    vk::raii::PipelineLayout m_pipelineLayout;
    vk::raii::PipelineCache m_pipelineCache;          // Every pipeline is created with it
    mutable bool m_pipelineCreated{ false };          // For loadPipelineCache's assert; createPipeline() is const
    mutable std::uint32_t m_pipelinesInCreation{ 0 }; // PendingPipelines alive, which must go before the device
    std::optional<UploadManager> m_uploadManager;
    std::uint64_t m_queuedUploadBytes{ 0 }; // queuedUploadBytes()
    core::ThreadCheck m_mainThread;         // The thread that created the device
};
}
