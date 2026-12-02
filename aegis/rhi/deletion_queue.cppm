module;
#include <cassert>

export module aegis.rhi:deletion_queue;
import std;
import :queue;

export namespace aegis::rhi
{
/// @brief Destroys freed resources once the GPU reached the timeline value they were retired at.
///        Entries are pushed in non-decreasing retire order, so 'collect' pops them from the front.
class DeletionQueue
{
    struct PendingDeletion
    {
        TimelineValue retireValue{};
        std::move_only_function<void()> destroy;
    };

public:
    DeletionQueue() = default;

    /// @brief Keeps 'resource' alive until 'retireValue' is collected; destroying it releases it.
    template<typename T>
    void push(TimelineValue retireValue, T&& resource)
    {
        defer(retireValue,
            [r = std::forward<T>(resource)]() mutable {
            });
    }

    /// @brief Runs 'fn' once 'retireValue' is collected. 'retireValue' must not be below that of
    ///        an entry pushed earlier.
    template<std::invocable F>
    void defer(TimelineValue retireValue, F&& fn)
    {
        assert((m_pending.empty() || m_pending.back().retireValue <= retireValue) && "deletions must be pushed in retire order");
        m_pending.emplace_back(retireValue, std::forward<F>(fn));
    }

    /// @brief Releases every entry retired at or below 'completed', in the order they were pushed.
    void collect(TimelineValue completed)
    {
        while (!m_pending.empty() && m_pending.front().retireValue <= completed)
        {
            // Pop before running, so an entry that pushes or collects re-entrantly sees a consistent queue.
            auto entry = std::move(m_pending.front());
            m_pending.pop_front();
            entry.destroy();
        }
    }

private:
    std::deque<PendingDeletion> m_pending;
};
}
