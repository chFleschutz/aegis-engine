module aegis.test;

import std;
import aegis.engine;
import aegis.math;
import aegis.physics;
import aegis.platform;
import aegis.world;

namespace aegis::test
{
namespace
{
// The frame rates the course is played at.
constexpr std::array courseRates{ 30, 60, 144 };
// The simulated time of a run over the course, a multiple of each frame time: the player stands still at its end.
constexpr double courseSeconds{ 12.5 };
// How far apart the runs may end, in meters: every press lands in the same step at each rate. A script sees a contact in
// the update after its step, so the jump pad launches the player a few steps later at 30 frames per second than at 144;
// it goes on at the speed of its sprint, so that changes when the player lands, not where it is then.
constexpr float endTolerance{ 0.05f };
// The run that walks off the start platform
constexpr int fallRate{ 60 };
constexpr double fallSeconds{ 4.0 };
// How far the player may stand from where it should, in meters: a character keeps a gap of about 2 cm to the ground
constexpr float standTolerance{ 0.05f };
// The player stands still below this speed, in m/s
constexpr float stillSpeed{ 0.01f };
// How much the player's height may change along the wall, in meters
constexpr float wallRunTolerance{ 0.05f };

// The scene's entities the check reads, by name. The checkpoints are numbered from 1 in the order of the course.
constexpr std::string_view playerName{ "Player" };
constexpr std::string_view cameraName{ "Player Camera" };
constexpr std::string_view checkpointPrefix{ "Checkpoint " };
constexpr int checkpointCount{ 4 };
constexpr std::string_view wallName{ "Wall" };
constexpr std::string_view beamName{ "Beam" };
constexpr std::string_view upperName{ "Upper Platform" };
constexpr std::string_view finishName{ "Finish Platform" };
constexpr std::string_view killZoneName{ "Kill Zone" };

auto key(platform::Key key, platform::KeyAction action) -> platform::InputEvent
{
    return platform::KeyEvent{ .key = key, .action = action };
}

auto down(platform::Key pressed) -> platform::InputEvent
{
    return key(pressed, platform::KeyAction::Press);
}

auto up(platform::Key released) -> platform::InputEvent
{
    return key(released, platform::KeyAction::Release);
}

// The sticks of a connected gamepad, as GLFW reports them: a stick pushed forward is at -1
auto sticks(float leftX, float leftY, float rightX, float rightY) -> platform::InputEvent
{
    platform::GamepadEvent event{ .connected = true };
    event.axes[static_cast<std::size_t>(platform::GamepadAxis::LeftX)] = leftX;
    event.axes[static_cast<std::size_t>(platform::GamepadAxis::LeftY)] = leftY;
    event.axes[static_cast<std::size_t>(platform::GamepadAxis::RightX)] = rightX;
    event.axes[static_cast<std::size_t>(platform::GamepadAxis::RightY)] = rightY;
    return event;
}

constexpr double tick{ 1.0 / 6.0 }; // The times are multiples of it (TimedInput)

// How far the cursor moves left to turn the player by 90 degrees, at the scene's mouse sensitivity of 0.002 radians
constexpr double quarterTurn{ 0.5 * math::pi<double> / 0.002 };

// The course with keyboard and mouse: a sprint forward along y until the player is on the upper platform, then left onto
// the finish platform
const std::array courseInput{
    TimedInput{ 0 * tick, platform::CursorEvent{ 0.0, 0.0 } }, // Where the cursor starts, no movement
    TimedInput{ 0 * tick, down(platform::Key::W) },
    TimedInput{ 0 * tick, down(platform::Key::LeftShift) },
    // Over the gap, with a second jump in the air
    TimedInput{ 7 * tick, down(platform::Key::Space) },
    TimedInput{ 8 * tick, up(platform::Key::Space) },
    TimedInput{ 10 * tick, down(platform::Key::Space) },
    TimedInput{ 11 * tick, up(platform::Key::Space) },
    // To the wall on the right, along it over the pit and off it
    TimedInput{ 24 * tick, down(platform::Key::Space) },
    TimedInput{ 24 * tick, down(platform::Key::D) },
    TimedInput{ 25 * tick, up(platform::Key::Space) },
    TimedInput{ 26 * tick, up(platform::Key::D) },
    TimedInput{ 34 * tick, down(platform::Key::Space) },
    TimedInput{ 35 * tick, up(platform::Key::Space) },
    // Under the beam: Crouch goes up below it, where the player can't stand up yet
    TimedInput{ 44 * tick, down(platform::Key::LeftControl) },
    TimedInput{ 47 * tick, up(platform::Key::LeftControl) },
    // The jump pad has thrown it onto the upper platform: stop, look left, walk
    TimedInput{ 66 * tick, up(platform::Key::W) },
    TimedInput{ 66 * tick, up(platform::Key::LeftShift) },
    TimedInput{ 67 * tick, platform::CursorEvent{ -quarterTurn, 0.0 } },
    TimedInput{ 68 * tick, down(platform::Key::W) },
    TimedInput{ 74 * tick, up(platform::Key::W) },
};

// Off the start platform's right side with a gamepad: look right and up, then walk forward until it falls
const std::array fallInput{
    TimedInput{ 0 * tick, sticks(0.0f, 0.0f, 0.0f, 0.0f) },
    TimedInput{ 1 * tick, sticks(0.0f, 0.0f, 0.0f, -1.0f) },
    TimedInput{ 2 * tick, sticks(0.0f, 0.0f, 1.0f, 0.0f) },
    TimedInput{ 5 * tick, sticks(0.0f, -1.0f, 0.0f, 0.0f) },
    TimedInput{ 10 * tick, sticks(0.0f, 0.0f, 0.0f, 0.0f) },
};

// An axis-aligned box in world space
struct Box
{
    math::Float3 low;
    math::Float3 high;
};

// What one run found, read once its engine is gone.
struct MovementRun
{
    int rate{ 0 };
    std::vector<int> checkpoints;                       // Their numbers, in the order the player first touched them
    bool fell{ false };                                 // It touched the Kill Zone
    std::uint32_t wallFrames{ 0 };                      // Frames it was beside the wall between its ends' margins
    std::pair<float, float> wallHeights{ 1e9f, -1e9f }; // The lowest and the highest its feet were in them
    std::uint32_t beamFrames{ 0 };                      // Frames it was under the beam
    std::uint32_t heldLowFrames{ 0 };                   // ... with Crouch up
    float beamHeight{ 0.0f };                           // The tallest its capsule was under the beam
    bool onUpper{ false };                              // It stood on the upper platform
    Box finish{};
    math::Float3 start{ 0.0f };
    math::Float3 end{ 0.0f }; // Its feet after the last update
    float endHeight{ 0.0f };  // Its capsule's height then
    float startHeight{ 0.0f };
    bool grounded{ false };
    float speed{ 0.0f };
    math::Float3 forward{ 0.0f }; // Where it faces at the end
    float highestLook{ 0.0f };    // The most its camera looked up, as the up part of its forward direction
    bool finished{ false };       // The run covered its frames
    std::vector<std::string> errors;
};

// The box an entity's box Collider fills. The entity is a root without a rotation.
auto boxOf(world::Registry& registry, std::string_view name) -> std::optional<Box>
{
    const auto entity = findByName(registry, name);
    if (!entity || !registry.has<physics::Collider, Transform>(entity))
        return std::nullopt;
    const auto& collider = registry.get<physics::Collider>(entity);
    const auto* shape = std::get_if<physics::BoxShape>(&collider.shape);
    if (!shape)
        return std::nullopt;
    const auto& transform = registry.get<Transform>(entity);
    const auto center = transform.location + collider.offset * transform.scale;
    const auto half = shape->halfExtents * transform.scale;
    return Box{ center - half, center + half };
}

// Plays recorded input into the engine's headless input and watches the player (see runMovement).
class MovementShell final : public Shell
{
public:
    MovementShell(MovementRun& run, std::span<const TimedInput> input, std::uint32_t frames) :
        m_run{ run },
        m_timeline{ input },
        m_frames{ frames }
    {
    }

    auto onStartup(Engine& engine, ShellReply& /*first*/) -> std::expected<void, EngineError> override
    {
        m_engine = &engine;
        m_input = engine.headlessInput();
        if (!m_input)
            return std::unexpected{ EngineError{ .code = EngineErrorCode::InvalidArguments, .message = "--movement needs the headless input" } };
        return {};
    }

    void onFrame(FrameContext& frame) override
    {
        auto& registry = frame.world.registry();
        if (m_frame == 0)
            find(registry);
        else
            watch(registry);

        // The simulation's time as of the last update: its fixed steps so far
        const auto& time = registry.time();
        const double now = static_cast<double>(time.steps) * time.fixedStepSeconds;
        m_input->beginFrame();
        for (; m_next < m_timeline.size() && m_timeline[m_next].seconds <= now + timelineEpsilon; ++m_next)
            m_input->apply(m_timeline[m_next].event);

        frame.update(frame.world, world::UpdateMode::Play);
        ++m_frame;
    }

    void onShutdown() override
    {
        if (m_frame != m_frames || !m_engine || !m_player)
            return;
        auto& registry = m_engine->world().registry();
        watch(registry);
        if (m_next != m_timeline.size())
            m_run.errors.push_back("the run ended before its last input");
        const auto& controller = registry.get<physics::CharacterController>(m_player);
        m_run.end = registry.get<Transform>(m_player).location;
        m_run.endHeight = controller.height;
        m_run.grounded = controller.grounded;
        m_run.speed = math::length(physics::linearVelocity(Entity{ registry, m_player }).value_or(math::Float3{ std::numeric_limits<float>::infinity() }));
        m_run.forward = registry.get<Transform>(m_player).forward();
        m_run.finished = true;
    }

private:
    void find(world::Registry& registry)
    {
        m_player = findByName(registry, playerName);
        m_camera = findByName(registry, cameraName);
        m_killZone = findByName(registry, killZoneName);
        const auto wall = boxOf(registry, wallName);
        const auto beam = boxOf(registry, beamName);
        const auto upper = boxOf(registry, upperName);
        const auto finish = boxOf(registry, finishName);
        for (int number = 1; number <= checkpointCount; ++number)
            m_checkpoints.push_back(findByName(registry, std::format("{}{}", checkpointPrefix, number)));
        if (!m_player || !registry.has<physics::CharacterController>(m_player) || !m_camera || !m_killZone || !wall || !beam || !upper || !finish ||
            std::ranges::any_of(m_checkpoints, [](world::Entity entity) { return !entity; }))
        {
            m_run.errors.push_back("the scene lacks its player, its camera, a checkpoint or a part of its course");
            m_player = {};
            return;
        }
        m_wall = *wall;
        m_beam = *beam;
        m_upper = *upper;
        m_run.finish = *finish;
        m_run.start = registry.get<Transform>(m_player).location;
        m_run.startHeight = registry.get<physics::CharacterController>(m_player).height;
    }

    // The player as the last update left it
    void watch(world::Registry& registry)
    {
        if (!m_player)
            return;
        for (const auto& contact : registry.events().read<physics::ContactBegin>())
        {
            if (contact.a != m_player && contact.b != m_player)
                continue;
            const auto other = contact.a == m_player ? contact.b : contact.a;
            m_run.fell = m_run.fell || other == m_killZone;
            if (const auto found = std::ranges::find(m_checkpoints, other); found != m_checkpoints.end())
            {
                const int number = static_cast<int>(found - m_checkpoints.begin()) + 1;
                if (!std::ranges::contains(m_run.checkpoints, number))
                    m_run.checkpoints.push_back(number);
            }
        }

        const auto& controller = registry.get<physics::CharacterController>(m_player);
        const auto feet = registry.get<Transform>(m_player).location;
        // Clear of the approach at the wall's near end and of the jump off it at the far one
        if (feet.y > m_wall.low.y + 2.0f && feet.y < m_wall.high.y - 3.0f)
        {
            ++m_run.wallFrames;
            m_run.wallHeights = { std::min(m_run.wallHeights.first, feet.z), std::max(m_run.wallHeights.second, feet.z) };
        }
        if (feet.y > m_beam.low.y && feet.y < m_beam.high.y && feet.z < m_beam.low.z)
        {
            ++m_run.beamFrames;
            m_run.heldLowFrames += m_input->action("Crouch").down() ? 0 : 1;
            m_run.beamHeight = std::max(m_run.beamHeight, controller.height);
        }
        m_run.onUpper = m_run.onUpper || (controller.grounded && standsOn(feet, m_upper));
        m_run.highestLook = std::max(m_run.highestLook, registry.get<Transform>(m_camera).forward().z);
    }

public:
    // Whether a character with its feet there stands on the box
    static auto standsOn(const math::Float3& feet, const Box& box) -> bool
    {
        return feet.x > box.low.x && feet.x < box.high.x && feet.y > box.low.y && feet.y < box.high.y && std::abs(feet.z - box.high.z) < standTolerance;
    }

private:
    MovementRun& m_run;
    std::span<const TimedInput> m_timeline;
    std::uint32_t m_frames;
    Engine* m_engine{ nullptr };
    platform::InputState* m_input{ nullptr };
    std::uint32_t m_frame{ 0 };
    std::size_t m_next{ 0 }; // The first event of the timeline not applied yet
    world::Entity m_player;
    world::Entity m_camera;
    world::Entity m_killZone;
    std::vector<world::Entity> m_checkpoints;
    Box m_wall{};
    Box m_beam{};
    Box m_upper{};
};

// Plays the movement scene with 'input' for 'seconds' of simulation at 'rate' frames per second, saving the last frame
// to 'screenshot' (none when empty).
auto runOnce(int rate, double seconds, std::span<const TimedInput> input, const std::filesystem::path& screenshot) -> MovementRun
{
    MovementRun run{ .rate = rate };
    const auto frames = static_cast<std::uint32_t>(std::lround(seconds * rate));
    playExamplesScene({ .scene = movementSceneFile, .extent = movementExtent, .rate = rate, .frames = frames, .screenshot = screenshot }, [&](Engine&) { return std::make_unique<MovementShell>(run, input, frames); }, run.errors);
    if (!run.finished && run.errors.empty())
        run.errors.push_back("the run ended early");
    return run;
}

auto text(const math::Float3& v) -> std::string
{
    return std::format("({:.3f}, {:.3f}, {:.3f})", v.x, v.y, v.z);
}

// What a run over the whole course must have done.
auto checkCourse(const MovementRun& run) -> std::vector<std::string>
{
    auto errors = run.errors;
    if (!run.finished)
        return errors;
    if (!std::ranges::equal(run.checkpoints, std::views::iota(1, checkpointCount + 1)))
        errors.push_back(std::format("it passed the checkpoints {}, not 1 to {} in order", run.checkpoints, checkpointCount));
    if (run.fell)
        errors.push_back(std::format("it fell into the '{}'", killZoneName));
    if (const auto [low, high] = run.wallHeights; run.wallFrames == 0 || low < 0.0f || high - low > wallRunTolerance)
        errors.push_back(std::format("along the '{}' its feet were between {:.3f} and {:.3f} m high ({} frames), not at one height above the platforms",
            wallName, low, high, run.wallFrames));
    if (run.beamFrames == 0 || run.beamHeight >= run.startHeight)
        errors.push_back(std::format("it was under the '{}' in {} frames, up to {:.2f} m tall", beamName, run.beamFrames, run.beamHeight));
    if (run.heldLowFrames == 0)
        errors.push_back(std::format("Crouch was never up under the '{}', so nothing kept the player from standing up", beamName));
    if (!run.onUpper)
        errors.push_back(std::format("it never stood on the '{}'", upperName));
    if (run.endHeight != run.startHeight)
        errors.push_back(std::format("it ended {:.2f} m tall, not {:.2f} m", run.endHeight, run.startHeight));
    if (!run.grounded || run.speed > stillSpeed || !MovementShell::standsOn(run.end, run.finish))
        errors.push_back(std::format("it ended at {} at {:.3f} m/s, not standing still on the '{}'", text(run.end), run.speed, finishName));
    return errors;
}

// What the run off the start platform must have done.
auto checkFall(const MovementRun& run) -> std::vector<std::string>
{
    auto errors = run.errors;
    if (!run.finished)
        return errors;
    if (!run.fell)
        errors.push_back(std::format("it never touched the '{}'", killZoneName));
    if (run.checkpoints != std::vector{ 1 })
        errors.push_back(std::format("it passed the checkpoints {}, not only the first", run.checkpoints));
    // The player starts at the first checkpoint, so its respawn place is its start
    if (!run.grounded || run.speed > stillSpeed || math::length(run.end - run.start) > standTolerance)
        errors.push_back(std::format("it ended at {} at {:.3f} m/s, not standing still at the first checkpoint {}", text(run.end), run.speed, text(run.start)));
    // The right stick turned it to the right (+x) and its camera up
    if (run.forward.x < 0.9f)
        errors.push_back(std::format("the right stick pushed right left it facing {}, not right", text(run.forward)));
    if (run.highestLook < 0.3f)
        errors.push_back(std::format("the right stick pushed forward turned the camera up to {:.3f} only", run.highestLook));
    return errors;
}
}

auto runMovement(const Options& options) -> int
{
    int exitCode{ exitSuccess };
    std::vector<MovementRun> runs;
    for (const auto rate : courseRates)
    {
        runs.push_back(runOnce(rate, courseSeconds, courseInput, rate == courseRates.back() ? std::filesystem::path{ options.screenshot } : std::filesystem::path{}));
        const auto& run = runs.back();
        const auto errors = checkCourse(run);
        for (const auto& message : errors)
            std::println("Movement check failed at 1/{} s: {}", rate, message);
        if (!errors.empty())
            exitCode = exitFailure;
        else
            std::println("Movement at 1/{} s: the player crossed the gap, ran along the wall for {} frames at one height, slid under the beam, "
                         "took the jump pad and stands on the finish platform at {}",
                rate, run.wallFrames, text(run.end));
    }

    // The same course at every frame rate
    float worst{ 0.0f };
    for (std::size_t i = 0; i < runs.size(); ++i)
    {
        for (std::size_t j = i + 1; j < runs.size(); ++j)
        {
            if (!runs[i].finished || !runs[j].finished)
                continue; // checkCourse reported it
            const auto distance = math::length(runs[i].end - runs[j].end);
            worst = std::max(worst, distance);
            if (distance > endTolerance)
            {
                std::println("Movement check failed: the runs at 1/{} s and 1/{} s end {:.3f} m apart, more than {} m", runs[i].rate, runs[j].rate, distance, endTolerance);
                exitCode = exitFailure;
            }
        }
    }
    if (exitCode == exitSuccess)
        std::println("Movement verified: the runs at 1/30, 1/60 and 1/144 s end at most {:.3f} m apart", worst);

    const auto fall = runOnce(fallRate, fallSeconds, fallInput, {});
    const auto errors = checkFall(fall);
    for (const auto& message : errors)
        std::println("Movement fall check failed: {}", message);
    if (!errors.empty())
        exitCode = exitFailure;
    else
        std::println("Movement fall verified at 1/{} s: a gamepad turned the player and walked it off the start platform, and the kill zone put it "
                     "back at the first checkpoint, standing still",
            fallRate);
    return exitCode;
}
}
