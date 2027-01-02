// aegis.debug_draw: lines in the world that show what code computes, such as a ray it cast or a box it searches. Scripts and
// systems draw them with one call each; the engine takes those still due when it prepares a frame and draws them. Pure
// code: it needs no device and no engine.
export module aegis.debug_draw;

import std;
import aegis.math;
import aegis.world;

export namespace aegis::debug_draw
{
/// @brief Whether this build draws debug lines: not in a Shipping build, where the calls below do nothing.
#ifdef AEGIS_SHIPPING
inline constexpr bool enabled{ false };
#else
inline constexpr bool enabled{ true };
#endif

/// @brief The most segments a world holds at a time. A shape that doesn't fit whole is dropped, with one warning.
inline constexpr std::size_t maxSegments{ 65'536 };
/// @brief The segments sphere draws each of its three circles with.
inline constexpr std::uint32_t circleSegments{ 32 };

/// @brief How a shape is drawn, and for how long: `{ .color = { 1, 0, 0, 1 }, .seconds = 1.0f }`
struct LineOptions
{
    /// @brief Linear, with straight alpha. Where the scene hides a line, it is drawn dimmed.
    math::Float4 color{ 1.0f, 1.0f, 1.0f, 1.0f };
    /// @brief How long the shape stays, in the world's scaled time: it stands still while the game is paused. It stays at
    ///        least as long as with 0: one drawn in a fixed step until the next fixed step, so it doesn't flicker when
    ///        there are more frames than steps, and one drawn anywhere else for that frame.
    float seconds{ 0.0f };
};

// Each takes a world's registry (a script's world()) and a shape in world space. A shape with a point that is not finite is
// dropped, and in a world without a DebugDrawSystem (a test's, a tool's) the calls do nothing.

/// @brief A line from 'from' to 'to'
void line(world::Registry& registry, const math::Float3& from, const math::Float3& to, const LineOptions& options = {});

/// @brief The 12 edges of a box (half its size along each axis, turned by 'rotation'), as physics::overlapBox takes one
void box(world::Registry& registry, const math::Float3& center, const math::Float3& halfExtents, const math::Quat& rotation,
    const LineOptions& options = {});

/// @brief A sphere as three circles around its center, one across each axis of the world
void sphere(world::Registry& registry, const math::Float3& center, float radius, const LineOptions& options = {});

/// @brief A line from 'from' to 'to' with a head at 'to'; nothing where the two are the same point
void arrow(world::Registry& registry, const math::Float3& from, const math::Float3& to, const LineOptions& options = {});

/// @brief Holds the debug lines of a world and how long each still shows. The engine adds one to each of its worlds, before
///        every other system, so that what they draw in an update belongs to that update.
class DebugDrawSystem final : public world::System
{
public:
    /// @brief One line from 'from' to 'to' in world space, in a linear color with straight alpha
    struct Segment
    {
        math::Float3 from;
        math::Float3 to;
        math::Float4 color;
    };

    [[nodiscard]] auto phase() const -> world::Phase override { return world::Phase::PreUpdate; }
    /// @brief In an edited world too, where a system that draws every update must not pile its lines up. Only
    ///        UpdateMode::Play moves the time of LineOptions::seconds on: a play the editor paused keeps those lines.
    [[nodiscard]] auto runsInEdit() const -> bool override { return true; }
    /// @brief Starts the next frame, and lets go of the lines that are over
    void onUpdate(world::Registry& registry, float deltaSeconds) override;

    /// @brief Adds the segments of one shape, drawn now, or none of them (the module's functions call it)
    void add(world::Registry& registry, std::span<const Segment> shape, float seconds);

    /// @brief The segments to draw after the world's update, in the order they were drawn: those not over by now. The frame
    ///        is then complete: what is drawn until the next update (a deferred command, an onDestroy) belongs to that one.
    /// @return Valid until the next call
    [[nodiscard]] auto due(const world::Registry& registry) -> std::span<const Segment>;

private:
    struct Line
    {
        Segment segment;
        double until;       // It shows before this time of m_seconds, and while its step or frame is the last one
        std::uint64_t born; // The fixed step it was drawn in (Time::steps), or the frame (m_frame)
        bool inStep;
    };

    /// @brief Whether 'line' no longer shows in the frame 'frame', after 'steps' fixed steps
    [[nodiscard]] auto over(const Line& line, std::uint64_t steps, std::uint64_t frame) const -> bool;
    void dropOver(std::uint64_t steps, std::uint64_t frame);

    std::vector<Line> m_lines;
    std::vector<Segment> m_due;     // What due() returned
    double m_seconds{ 0.0 };        // The scaled time played so far
    std::uint64_t m_frame{ 0 };     // Counts the updates
    bool m_frameOpen{ false };      // From an update's start until due()
    std::uint64_t m_cleanStep{ 0 }; // The fixed step and the frame dropOver last ran for
    std::uint64_t m_cleanFrame{ 0 };
};
}
