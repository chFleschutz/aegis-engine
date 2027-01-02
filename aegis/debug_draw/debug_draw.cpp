module aegis.debug_draw;

import std;
import aegis.math;
import aegis.world;

namespace aegis::debug_draw
{
namespace
{
using Segment = DebugDrawSystem::Segment;

// An arrow's head: this share of the arrow, but at most so many meters long, and as wide as it is long
constexpr float headShare{ 0.25f };
constexpr float maxHeadLength{ 0.25f };

auto finite(const math::Float3& point) -> bool
{
    return std::isfinite(point.x) && std::isfinite(point.y) && std::isfinite(point.z);
}

// The world's system, if this build draws at all
auto systemOf(const world::Registry& registry) -> DebugDrawSystem*
{
    return enabled ? registry.context<DebugDrawSystem>() : nullptr;
}
}

// The calls ---------------------------------------------------------------------------------------------

void line(world::Registry& registry, const math::Float3& from, const math::Float3& to, const LineOptions& options)
{
    if (auto* system = systemOf(registry))
        system->add(registry, std::array{ Segment{ from, to, options.color } }, options.seconds);
}

void box(world::Registry& registry, const math::Float3& center, const math::Float3& halfExtents, const math::Quat& rotation, const LineOptions& options)
{
    auto* system = systemOf(registry);
    if (!system)
        return;
    // Corner i lies on the positive side of the axes whose bit is set: bit 0 x, bit 1 y, bit 2 z
    const auto corner = [&](std::uint32_t i) {
        const math::Float3 side{ (i & 1) != 0 ? 1.0f : -1.0f, (i & 2) != 0 ? 1.0f : -1.0f, (i & 4) != 0 ? 1.0f : -1.0f };
        return center + rotation * (halfExtents * side);
    };
    std::array<Segment, 12> edges;
    std::size_t count{ 0 };
    for (std::uint32_t i = 0; i < 8; ++i)
    {
        // Each edge joins two corners that differ on one axis
        for (const std::uint32_t axis : { 1u, 2u, 4u })
        {
            if ((i & axis) == 0)
                edges[count++] = { corner(i), corner(i | axis), options.color };
        }
    }
    system->add(registry, edges, options.seconds);
}

void sphere(world::Registry& registry, const math::Float3& center, float radius, const LineOptions& options)
{
    auto* system = systemOf(registry);
    if (!system)
        return;
    std::array<Segment, std::size_t{ 3 } * circleSegments> segments;
    std::size_t count{ 0 };
    const auto circle = [&](const math::Float3& u, const math::Float3& v) {
        const auto point = [&](std::uint32_t i) {
            const float angle = 2.0f * std::numbers::pi_v<float> * static_cast<float>(i % circleSegments) / static_cast<float>(circleSegments);
            return center + (u * std::cos(angle) + v * std::sin(angle)) * radius;
        };
        for (std::uint32_t i = 0; i < circleSegments; ++i)
            segments[count++] = { point(i), point(i + 1), options.color };
    };
    circle(math::worldRight, math::worldForward);
    circle(math::worldForward, math::worldUp);
    circle(math::worldUp, math::worldRight);
    system->add(registry, segments, options.seconds);
}

void arrow(world::Registry& registry, const math::Float3& from, const math::Float3& to, const LineOptions& options)
{
    auto* system = systemOf(registry);
    const float length = math::distance(from, to);
    if (!system || length == 0.0f)
        return;
    const auto direction = (to - from) / length;
    // Any vector off the arrow gives the sides of its head
    const auto other = std::abs(direction.z) < 0.9f ? math::worldUp : math::worldRight;
    const float head = std::min(length * headShare, maxHeadLength);
    const auto u = math::normalize(math::cross(direction, other)) * (head * 0.5f);
    const auto v = math::cross(direction, u);
    const auto base = to - direction * head;
    system->add(registry,
        std::array{
            Segment{ from, to, options.color },
            Segment{ to, base + u, options.color },
            Segment{ to, base - u, options.color },
            Segment{ to, base + v, options.color },
            Segment{ to, base - v, options.color },
        },
        options.seconds);
}

// DebugDrawSystem ---------------------------------------------------------------------------------------

void DebugDrawSystem::onUpdate(world::Registry& registry, float deltaSeconds)
{
    const auto& time = registry.time();
    if (time.mode == world::UpdateMode::Play)
        m_seconds += deltaSeconds;
    ++m_frame;
    m_frameOpen = true;
    dropOver(time.steps, m_frame);
}

void DebugDrawSystem::add(world::Registry& registry, std::span<const Segment> shape, float seconds)
{
    if (!std::ranges::all_of(shape, [](const Segment& segment) { return finite(segment.from) && finite(segment.to); }))
        return;
    const auto steps = registry.time().steps;
    const auto frame = m_frame + (m_frameOpen ? 0 : 1); // The one the shape shows in
    // The steps of one update replace each other's lines, and a new frame those of the last one: what is over by then
    // makes room, looked for once per step and frame
    if (m_lines.size() + shape.size() > maxSegments && (m_cleanStep != steps || m_cleanFrame != frame))
        dropOver(steps, frame);
    if (m_lines.size() + shape.size() > maxSegments)
    {
        world::warnOnce(registry, {}, std::format("Cannot draw more debug lines: the world has {} at a time at most", maxSegments));
        return;
    }
    const bool inStep = registry.events().inStep();
    const auto born = inStep ? steps : frame;
    for (const auto& segment : shape)
        m_lines.push_back({ .segment = segment, .until = m_seconds + seconds, .born = born, .inStep = inStep });
}

auto DebugDrawSystem::due(const world::Registry& registry) -> std::span<const Segment>
{
    m_frameOpen = false;
    m_due.clear();
    for (const auto& line : m_lines)
    {
        if (!over(line, registry.time().steps, m_frame))
            m_due.push_back(line.segment);
    }
    return m_due;
}

auto DebugDrawSystem::over(const Line& line, std::uint64_t steps, std::uint64_t frame) const -> bool
{
    if (m_seconds < line.until)
        return false;
    return line.born < (line.inStep ? steps : frame);
}

void DebugDrawSystem::dropOver(std::uint64_t steps, std::uint64_t frame)
{
    std::erase_if(m_lines, [&](const Line& line) { return over(line, steps, frame); });
    m_cleanStep = steps;
    m_cleanFrame = frame;
}
}
