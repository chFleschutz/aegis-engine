module;

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

module aegis.engine;

import std;
import :frame_limiter;

namespace aegis
{
#ifdef _WIN32
// std::this_thread::sleep_until wakes up at the system timer's next tick, 8 to 16 ms late (measured on Windows 11);
// a high-resolution timer at most 1.3 ms late, without raising the tick rate of the whole process (timeBeginPeriod).
FrameLimiter::FrameLimiter() :
    m_timer{ CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS) }
{
}

FrameLimiter::~FrameLimiter()
{
    if (m_timer)
        CloseHandle(m_timer);
}

auto FrameLimiter::sleepFor(Clock::duration duration) -> void
{
    // In units of 100 ns; negative means from now
    using Ticks = std::chrono::duration<LONGLONG, std::ratio<1, 10'000'000>>;
    LARGE_INTEGER due{};
    due.QuadPart = -std::chrono::duration_cast<Ticks>(duration).count();
    // Without the timer (Windows before 10 1803) the whole wait yields: on time, but it keeps a core busy
    if (m_timer && SetWaitableTimerEx(m_timer, &due, 0, nullptr, nullptr, nullptr, 0))
        WaitForSingleObject(m_timer, INFINITE);
}
#else
FrameLimiter::FrameLimiter() = default;
FrameLimiter::~FrameLimiter() = default;

auto FrameLimiter::sleepFor(Clock::duration duration) -> void
{
    std::this_thread::sleep_for(duration);
}
#endif

auto FrameLimiter::waitUntil(Clock::time_point end) -> void
{
    if (const auto sleep = end - Clock::now() - SLEEP_MARGIN; sleep > Clock::duration::zero())
        sleepFor(sleep);
    while (Clock::now() < end)
        std::this_thread::yield();
}
}
