module;
#include <cassert>

export module aegis.rhi:resource_pool;
import std;
import :fwd;
import :resource_handle;

export namespace aegis::rhi
{
/// @brief Generational slot storage. Slots live in fixed-size chunks that never move, so a reference
///        returned by get() stays valid while the pool grows, until its resource is popped or replaced.
///        Freed slots are reused oldest first, so reuse spreads over all free slots and one slot's
///        generation advances only as often as the pool cycles through them.
template<typename T>
class ResourcePool
{
public:
    static constexpr std::uint32_t ChunkSize{ 256 };

    /// @brief Whether the handle's resource is still in the pool: its slot holds a resource of the
    ///        handle's generation. False once the resource is popped, also after its slot is reused.
    [[nodiscard]] auto isAlive(ResourceHandle<T> handle) const noexcept -> bool
    {
        if (!handle.isValid() || handle.index() >= m_slotCount)
            return false;

        const auto& slot = slotAt(handle.index());
        return slot.resource.has_value() && slot.generation == handle.generation();
    }

    [[nodiscard]] auto get(ResourceHandle<T> handle) -> T&
    {
        assert(isAlive(handle) && "Handle is out of date or its resource was popped");
        return slotAt(handle.index()).resource.value();
    }

    [[nodiscard]] auto get(ResourceHandle<T> handle) const -> const T&
    {
        assert(isAlive(handle) && "Handle is out of date or its resource was popped");
        return slotAt(handle.index()).resource.value();
    }

    [[nodiscard]] auto push(T resource) -> ResourceHandle<T>
    {
        // Not a structured binding: MSVC resolves std::pair's tuple protocol in the instantiating
        // translation unit, which need not include <utility>.
        const auto next = fetchNextSlot();
        const auto index = next.first;
        auto& slot = next.second;
        // The last index is never handed out: with the last generation it would pack to the invalid value.
        assert(index < ResourceHandle<T>::IndexMask);
        assert(!slot.resource.has_value());

        slot.resource = std::move(resource);
        return ResourceHandle<T>{ index, slot.generation };
    }

    /// @brief How many resources are alive: pushed and neither popped nor lost.
    [[nodiscard]] auto liveCount() const noexcept -> std::size_t { return m_slotCount - m_freeSlots.size(); }

    auto pop(ResourceHandle<T> handle) -> T
    {
        assert(isAlive(handle) && "Handle is out of date or its resource was popped");
        auto& slot = slotAt(handle.index());

        m_freeSlots.push_back(handle.index());
        T resource = std::move(*slot.resource);
        slot.resource = std::nullopt;
        // Every generation in turn, GenerationMask included, before it wraps to 0.
        slot.generation = (slot.generation + 1) & ResourceHandle<T>::GenerationMask;
        return resource;
    }

    /// @brief Replaces the resource at the handle with the newResource and returns the old resource
    /// @note This function does not invalidate the handle (no generation bump)
    auto replace(ResourceHandle<T> handle, T newResource) -> T
    {
        assert(isAlive(handle) && "Handle is out of date or its resource was popped");
        auto& slot = slotAt(handle.index());

        return std::move(std::exchange(slot.resource, std::move(newResource)).value());
    }

private:
    struct Slot
    {
        std::optional<T> resource;
        std::uint32_t generation{ 0 };
    };

    using Chunk = std::array<Slot, ChunkSize>;

    auto slotAt(std::uint32_t index) -> Slot& { return (*m_chunks[index / ChunkSize])[index % ChunkSize]; }
    auto slotAt(std::uint32_t index) const -> const Slot& { return (*m_chunks[index / ChunkSize])[index % ChunkSize]; }

    auto fetchNextSlot() -> std::pair<std::uint32_t, Slot&>
    {
        if (m_freeSlots.empty())
        {
            auto index = m_slotCount;
            if (index % ChunkSize == 0)
                m_chunks.push_back(std::make_unique<Chunk>());

            ++m_slotCount;
            return { index, slotAt(index) };
        }

        auto index = m_freeSlots.front();
        m_freeSlots.pop_front();
        return { index, slotAt(index) };
    }

    // Growing appends a chunk; existing chunks, and the slots in them, never move.
    std::vector<std::unique_ptr<Chunk>> m_chunks{};
    std::uint32_t m_slotCount{ 0 };
    // FIFO: the slot freed first is reused first.
    std::deque<std::uint32_t> m_freeSlots{};
};
}
