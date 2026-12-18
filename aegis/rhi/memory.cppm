module;
#include <vk_mem_alloc.h>

export module aegis.rhi:memory;
import std;
import :common;
import :fwd;
import :memory_stats;
import aegis.rhi.types;
import vulkan;

export namespace aegis::rhi
{
class Allocator
{
    friend Device;

public:
    Allocator(const Allocator&) = delete;
    Allocator(Allocator&& other) noexcept;
    ~Allocator();

    auto operator=(const Allocator&) -> Allocator& = delete;
    auto operator=(Allocator&& other) noexcept -> Allocator&;

    auto operator*() const noexcept -> VmaAllocator { return m_allocator; }

    [[nodiscard]] auto allocateBuffer(
        const vk::BufferCreateInfo& bufferInfo,
        MemoryUsage usage) const
        -> std::expected<std::pair<BufferAllocation, VmaAllocationInfo>, Error>;

    [[nodiscard]] auto allocateImage(
        const vk::ImageCreateInfo& imageInfo,
        MemoryUsage usage) const
        -> std::expected<ImageAllocation, Error>;

    /// @brief Every heap's use and budget, from vmaGetHeapBudgets.
    [[nodiscard]] auto memoryStats() const -> MemoryStats;

    /// @brief Tells VMA a frame went by, which fetches the driver's budget anew (with the memory budget extension).
    auto setCurrentFrame(std::uint64_t frame) const -> void;

private:
    /// @param memoryBudget Whether the device enabled VK_EXT_memory_budget, for VMA to read the budget from.
    [[nodiscard]] static auto create(
        const vk::raii::Instance& instance,
        const vk::raii::Device& device,
        const vk::raii::PhysicalDevice& physicalDevice,
        bool memoryBudget)
        -> std::expected<Allocator, Error>;

    Allocator(VmaAllocator allocator, bool memoryBudget);

    VmaAllocator m_allocator;
    bool m_memoryBudget;
};

class BufferAllocation
{
    friend Allocator;

public:
    BufferAllocation(const BufferAllocation&) = delete;
    BufferAllocation(BufferAllocation&& other) noexcept;
    ~BufferAllocation();

    auto operator=(const BufferAllocation&) -> BufferAllocation& = delete;
    auto operator=(BufferAllocation&& other) noexcept -> BufferAllocation&;

    [[nodiscard]] auto operator*() const noexcept -> vk::Buffer { return m_buffer; }

    [[nodiscard]] auto queryMemoryProperties() const noexcept -> vk::MemoryPropertyFlags;

    auto flush(std::size_t offset, std::size_t size) const -> void;
    auto invalidate(std::size_t offset, std::size_t size) const -> void;

private:
    [[nodiscard]] static auto create(
        VmaAllocator allocator,
        const vk::BufferCreateInfo& bufferInfo,
        MemoryUsage usage)
        -> std::expected<std::pair<BufferAllocation, VmaAllocationInfo>, Error>;

    BufferAllocation(VmaAllocator allocator, VmaAllocation allocation, vk::Buffer buffer);

    VmaAllocator m_allocator;
    VmaAllocation m_allocation;
    vk::Buffer m_buffer;
};

class ImageAllocation
{
    friend Allocator;

public:
    ImageAllocation(const ImageAllocation&) = delete;
    ImageAllocation(ImageAllocation&& other) noexcept;
    ~ImageAllocation();

    auto operator=(const ImageAllocation&) -> ImageAllocation& = delete;
    auto operator=(ImageAllocation&& other) noexcept -> ImageAllocation&;

    [[nodiscard]] auto image() const noexcept -> vk::Image { return m_image; }
    /// @brief The bytes the allocation takes, alignment included.
    [[nodiscard]] auto size() const noexcept -> std::size_t { return m_size; }

private:
    [[nodiscard]] static auto create(
        VmaAllocator allocator,
        const vk::ImageCreateInfo& imageInfo,
        MemoryUsage usage)
        -> std::expected<ImageAllocation, Error>;

    ImageAllocation(VmaAllocator allocator, VmaAllocation allocation, vk::Image image, std::size_t size);

    VmaAllocator m_allocator;
    VmaAllocation m_allocation;
    vk::Image m_image;
    std::size_t m_size;
};
}
