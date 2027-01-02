module aegis.world;

import std;

namespace aegis
{
namespace
{
// The least a timer can have left or have overshot: a normal number, which no flush-to-zero mode turns into "never started"
constexpr double leastSeconds{ std::numeric_limits<double>::min() };
// The share of a tick that may be left when a timer runs out: what the sum of the ticks can miss by rounding
constexpr double tickTolerance{ 1e-3 };
}

void Timer::start(float seconds)
{
    m_left = std::isfinite(seconds) && seconds > 0.0f ? static_cast<double>(seconds) : leastSeconds;
}

auto Timer::tick(float deltaSeconds) -> bool
{
    if (!running() || !(deltaSeconds > 0.0f))
        return false;
    const auto delta = static_cast<double>(deltaSeconds);
    m_left -= delta;
    if (m_left > delta * tickTolerance)
        return false;
    m_left = std::min(m_left, -leastSeconds);
    return true;
}

void Timer::repeat(float seconds)
{
    const double overshot = std::max(-m_left, 0.0);
    start(seconds);
    m_left = std::max(m_left - overshot, leastSeconds);
}

void Timer::stop()
{
    if (started())
        m_left = -leastSeconds;
}
}
