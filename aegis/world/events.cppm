export module aegis.world:events;

import std;

export namespace aegis::world
{
/// @brief An event: a plain struct that systems and scripts send each other within a world. Events are not saved,
///        so a type needs no registration.
template<typename T>
concept Event = std::is_object_v<T> && !std::is_const_v<T> && std::movable<T>;

/// @brief A world's typed event queues, one per event type: what is emitted during a frame is read during the next
///        one, by every system and script, whatever order they run in. Fixed steps, of which a frame runs none or
///        several, read through readStep(), which gives each event to exactly one step.
/// @note World::update swaps the queues before anything else runs (deferred commands included), so an event emitted
///       in update N, in a deferred command or in World::begin is readable from update N+1 on: read() gives it
///       throughout that update, readStep() in the first fixed step from then on, of whichever update runs it. An
///       event emitted in an update that could run no step (a time scale of 0, UpdateMode::Edit), or after it and
///       before the next, reaches read() only. World::reset drops every event.
class Events
{
public:
    Events() = default;
    Events(const Events&) = delete;
    Events(Events&&) = default;
    auto operator=(const Events&) -> Events& = delete;
    auto operator=(Events&&) -> Events& = default;

    /// @brief Queues 'event' for the next frame
    template<Event T>
    void emit(T event)
    {
        queue<T>().pending.push_back(std::move(event));
    }

    /// @brief The events of type T emitted during the previous frame, in the order they were emitted
    /// @note The span stays valid until the next swap(); emit() doesn't touch it.
    template<Event T>
    [[nodiscard]] auto read() const -> std::span<const T>
    {
        const auto* queue = find<T>();
        return queue ? std::span<const T>{ queue->readable }.subspan(queue->frameBegin) : std::span<const T>{};
    }

    /// @brief The events of type T that became readable since the last fixed step ran, in the order they were emitted:
    ///        what a system reads in onFixedUpdate, so that each event reaches exactly one step at any frame rate.
    ///        Script::events does it for a script.
    /// @note The span stays valid until the next swap(); emit() and endStep() don't touch it.
    template<Event T>
    [[nodiscard]] auto readStep() const -> std::span<const T>
    {
        const auto* queue = find<T>();
        return queue ? std::span<const T>{ queue->readable }.first(queue->stepCount) : std::span<const T>{};
    }

    /// @brief The events of type T that whatever is running should see: what readStep() gives while the world runs its
    ///        fixed steps, else what read() gives. So a free function that reads events is right in every hook.
    /// @note The span stays valid until the next swap(), as theirs do.
    template<Event T>
    [[nodiscard]] auto readCurrent() const -> std::span<const T>
    {
        return m_inStep ? readStep<T>() : read<T>();
    }

    /// @brief Whether the world runs a fixed step now: what a free function that scripts call in every hook asks when a
    ///        step and a frame differ for it
    [[nodiscard]] auto inStep() const -> bool { return m_inStep; }

    /// @brief Makes the pending events of every type readable and drops those of the last frame, but for the ones no
    ///        fixed step has read yet (World::update)
    /// @param reachSteps Whether the pending events reach a fixed step; false for those of a pause
    void swap(bool reachSteps = true)
    {
        for (auto& [type, queue] : m_queues)
            queue->swap(reachSteps);
    }

    /// @brief Begins a fixed step: until endStep(), readCurrent() gives the step's events (World::update)
    void beginStep() { m_inStep = true; }

    /// @brief Ends a fixed step: the next one's readStep() gives only what becomes readable after this (World::update)
    void endStep()
    {
        m_inStep = false;
        for (auto& [type, queue] : m_queues)
            queue->stepCount = 0;
    }

    /// @brief Drops every pending and readable event (World::reset)
    void clear()
    {
        for (auto& [type, queue] : m_queues)
            queue->clear();
    }

private:
    struct QueueBase
    {
        virtual ~QueueBase() = default;
        virtual void swap(bool reachSteps) = 0;
        virtual void clear() = 0;

        std::size_t frameBegin{ 0 }; // Where the frame's events begin in Queue::readable
        std::size_t stepCount{ 0 };  // How many of Queue::readable, from its start, the next fixed step reads
    };

    template<typename T>
    struct Queue final : QueueBase
    {
        std::vector<T> readable; // Those of earlier frames that still wait for a fixed step, then the frame's
        std::vector<T> pending;  // Emitted this frame

        void swap(bool reachSteps) override
        {
            if (stepCount == 0)
            {
                readable.swap(pending);
            }
            else
            {
                readable.erase(readable.begin() + static_cast<std::ptrdiff_t>(stepCount), readable.end());
                std::ranges::move(pending, std::back_inserter(readable));
            }
            pending.clear();
            frameBegin = stepCount;
            if (reachSteps)
                stepCount = readable.size();
        }

        void clear() override
        {
            readable.clear();
            pending.clear();
            frameBegin = 0;
            stepCount = 0;
        }
    };

    template<typename T>
    auto find() const -> const Queue<T>*
    {
        const auto found = m_queues.find(std::type_index{ typeid(T) });
        return found == m_queues.end() ? nullptr : static_cast<const Queue<T>*>(found->second.get());
    }

    template<typename T>
    auto queue() -> Queue<T>&
    {
        auto& slot = m_queues[std::type_index{ typeid(T) }];
        if (!slot)
            slot = std::make_unique<Queue<T>>();
        return static_cast<Queue<T>&>(*slot);
    }

    std::unordered_map<std::type_index, std::unique_ptr<QueueBase>> m_queues;
    bool m_inStep{ false }; // Between beginStep() and endStep()
};
}
