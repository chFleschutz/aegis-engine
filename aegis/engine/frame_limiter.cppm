// aegis.engine:frame_limiter: the wait Engine::run ends a frame with under a frame limit (AppDesc::frameLimit).
// An implementation partition: the engine's own, kept out of what games import, so a change to it rebuilds only the engine.
module aegis.engine:frame_limiter;

import std;

namespace aegis
{
/// @brief Waits for a point in time: asleep until shortly before it, then yielding, so the wait ends on time without
///        keeping a core busy.
class FrameLimiter
{
public:
    using Clock = std::chrono::steady_clock;

    FrameLimiter();
    ~FrameLimiter();

    FrameLimiter(const FrameLimiter&) = delete;
    FrameLimiter(FrameLimiter&&) = delete;
    auto operator=(const FrameLimiter&) -> FrameLimiter& = delete;
    auto operator=(FrameLimiter&&) -> FrameLimiter& = delete;

    auto waitUntil(Clock::time_point end) -> void;

private:
    /// @brief How long before the end the sleep stops: more than a sleep wakes up late by.
    static constexpr std::chrono::milliseconds SLEEP_MARGIN{ 2 };

    auto sleepFor(Clock::duration duration) -> void;

    void* m_timer{ nullptr }; // Windows: the waitable timer it sleeps on; null elsewhere and if it can't be created
};
}
