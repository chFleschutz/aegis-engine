export module aegis.rhi:memory_stats;
import std;

export namespace aegis::rhi
{
/// @brief What one memory heap holds of the device's allocations (Device::memoryStats). Plain numbers, in bytes.
struct MemoryHeapStats
{
    bool deviceLocal{ false };
    /// @brief The heap's size.
    std::uint64_t size{ 0 };
    /// @brief Allocated from the heap in VMA's blocks: the device memory the engine holds.
    std::uint64_t blockBytes{ 0 };
    /// @brief Taken by the allocations inside those blocks, at most blockBytes; the rest is free space in the blocks.
    std::uint64_t allocationBytes{ 0 };
    std::uint32_t allocationCount{ 0 };
    /// @brief What the process uses of the heap: the driver's figure with MemoryStats::budgetFromDriver (all of the
    ///        process's memory in it, the swapchain's too), else VMA's estimate, its own blocks.
    std::uint64_t usage{ 0 };
    /// @brief How much of the heap the process can use before allocations may fail or slow down: the driver's figure
    ///        with MemoryStats::budgetFromDriver, else VMA's estimate (80% of the heap).
    std::uint64_t budget{ 0 };
};

/// @brief The device's memory use per heap (Device::memoryStats).
struct MemoryStats
{
    /// @brief Every memory heap of the device, in its order.
    std::vector<MemoryHeapStats> heaps;
    /// @brief Whether usage and budget come from the driver (VK_EXT_memory_budget), rather than VMA's estimate.
    bool budgetFromDriver{ false };
};
}
