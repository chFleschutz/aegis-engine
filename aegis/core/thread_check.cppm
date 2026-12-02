module;

#include <cassert>

export module aegis.core:thread_check;

import std;

export namespace aegis::core
{
/// @brief Remembers the thread that constructed it, so an object only that thread may use can assert its callers:
///        the device, the asset slots and the profiler belong to the main thread
///        (docs/adr/0014-main-thread-owns-the-device.md).
/// @note Debug-only: in a Release build (NDEBUG) it holds nothing, every thread passes isSameThread() and
///       assertSameThread() does nothing. A copy keeps the original's thread.
class ThreadCheck
{
public:
    /// @brief Whether this build checks: false in a Release build, where every thread passes.
#ifdef NDEBUG
    static constexpr bool enabled = false;
#else
    static constexpr bool enabled = true;
#endif

    /// @brief Whether the calling thread is the one that constructed this (always true when not enabled).
    [[nodiscard]] auto isSameThread() const noexcept -> bool
    {
#ifdef NDEBUG
        return true;
#else
        return std::this_thread::get_id() == m_thread;
#endif
    }

    /// @brief Asserts that the calling thread is the one that constructed this.
    auto assertSameThread() const noexcept -> void
    {
        assert(isSameThread() && "Called from a thread other than the main thread (docs/adr/0014-main-thread-owns-the-device.md)");
    }

private:
#ifndef NDEBUG
    std::thread::id m_thread{ std::this_thread::get_id() };
#endif
};
}
