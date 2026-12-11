module;

#include <stb/stb_image.h>

module aegis.test;

import std;
import aegis.core;
import aegis.engine;
import aegis.math;
import aegis.physics;
import aegis.platform;
import aegis.ui;
import aegis.world;

#ifdef AEGIS_TEST_EXAMPLES
// The Examples game's module (AEGIS_GAME_MODULE in games/examples/game.cpp), linked in from Examples-module: the
// gameplay scene's scripts are the game's. It is defined outside any module, so it is declared there too.
extern "C++"
{
namespace aegis::launch
{
auto gameModule() -> ::aegis::GameModule;
}
}
#endif

namespace aegis::test
{
namespace
{
// The simulated time every run covers, a multiple of each frame time.
constexpr double gameplaySeconds{ 6.0 };
// The frame times of the runs, as the denominators of a second.
constexpr std::array gameplayRates{ 30, 60, 144 };
// How far the boxes' rest positions may lie apart across the runs, in meters: the runs apply the input in the same
// frames, so this only allows for rounding.
constexpr float restTolerance{ 0.01f };
// How far each box must have moved from where it began: the character pushed it.
constexpr float pushedDistance{ 0.25f };
// How far the vase and the crate may move over the last settleFrames frames and still lie at rest, in meters (the crate
// along z)
constexpr float settleDistance{ 1e-3f };
// The frames the vase and the crate are watched for at the end
constexpr std::uint32_t settleFrames{ 30 };
// How far a body at rest may sink into what it lies on: Jolt lets contacts penetrate a little (its penetration slop)
constexpr float restSlop{ 0.05f };
// How far the marker's global matrix may differ from the platform's times its local one, per element.
constexpr float matrixTolerance{ 1e-4f };
// How far the Gate rises once the ball reaches the Goal Zone: the offset of the Goal Zone's ContactMover, in meters
constexpr math::Float3 gateRise{ 0.0f, 0.0f, 2.0f };
// How far the Gate's global location may lie from where the rise puts it: the move is one addition, so this only allows
// for rounding
constexpr float gateTolerance{ 1e-4f };

// The scene's entities the checks read, by name.
constexpr std::string_view platformName{ "Platform" };
constexpr std::string_view markerName{ "Platform Marker" }; // The platform's child
constexpr std::string_view crateName{ "Spawned Crate" };    // The entity of the prefab the Spawn action spawns
constexpr std::string_view spawnerName{ "Crate Spawner" };  // Where the crate spawns: it drops from the spawner's height
constexpr std::string_view floorName{ "Floor" };            // A static box the crate falls onto
constexpr std::string_view boxPrefix{ "Box " };
constexpr std::string_view ballName{ "Ball" };            // A dynamic sphere on the layer Ball, which its Launcher script launches
constexpr std::string_view goalName{ "Goal Zone" };       // A sensor on the ball's path
constexpr std::string_view ghostName{ "Ghost" };          // A static box on the layer Ghost, on the ball's path: the layers ignore each other
constexpr std::string_view meshFloorName{ "Mesh Floor" }; // A static triangle-mesh plane above the main floor
constexpr std::string_view vaseName{ "Vase" };            // A dynamic convex hull dropped onto the mesh floor
constexpr std::string_view gateName{ "Gate" };            // A static box without a collider, the target of the Goal Zone's ContactMover
constexpr std::string_view hudName{ "HUD" };              // The HUD's canvas, whose ScoreCounter script counts the ball's goals
constexpr std::string_view pauseName{ "Pause Menu" };     // The pause menu's canvas, hidden and modal, with its PauseMenu script

// The HUD's and the pause menu's controls, by control path
constexpr std::string_view scorePath{ "Hud/Score" };
constexpr std::string_view resumePath{ "Menu/Items/Resume" };
constexpr std::string_view timeScalePath{ "Menu/Items/TimeScale" };
// What the score reads after the ball passed the Goal Zone once
constexpr std::string_view scoreText{ "Score: 1" };

// The pause: Escape (the Pause action) is pressed before the first frame whose start has the fixed steps at or past
// pauseSeconds, after the timeline's last event and the ball's goal, and a click on Resume follows. A multiple of 1/6 s,
// as the timeline's times are, so every run pauses before the same step.
constexpr double pauseSeconds{ 4.0 };
// The frames of the pause, counted from the one Escape is applied in (the shell's onFrame, before that frame's update)
constexpr std::uint32_t pauseReleaseFrame{ 1 }; // Escape goes up
constexpr std::uint32_t pausedFrame{ 2 };       // The menu shows and the time scale is 0; the primary button goes down on Resume
constexpr std::uint32_t clickReleaseFrame{ 3 }; // ... and up: the canvas system emits a ControlPressed
constexpr std::uint32_t resumedFrame{ 6 };      // The PauseMenu script read it in the update before last: the menu is hidden again
// The updates the time scale is 0 in: from the one after the PauseMenu script saw Escape (World::setTimeScale applies
// from the next update) to the one it read the ControlPressed in. They run no fixed steps, so every run renders this
// many frames more to cover gameplaySeconds of simulation.
constexpr std::uint32_t pausedUpdates{ 4 };
// How far the ball may move over the paused updates, in meters: nothing steps, so this only allows for rounding
constexpr float pausedTolerance{ 1e-5f };

// An input event at a time of the simulation, in seconds.
struct TimedInput
{
    double seconds;
    platform::InputEvent event;
};

auto key(platform::Key key, platform::KeyAction action) -> platform::InputEvent
{
    return platform::KeyEvent{ .key = key, .action = action };
}

// The input of every run: walk forward (W, the axis MoveY) into the boxes for 3 s and press Spawn (E) at 1 s. A time is
// of the simulation: an event is applied before the first frame whose start has the world's fixed steps at or past it.
// Not the frame clock's: a run whose frame time doesn't add up to the step exactly in floats runs a step a frame late,
// which would let that step see the event early. Each time is a multiple of 1/6 s, where a frame of every frame time
// begins, so each run applies it before the same step.
const std::array timeline{
    TimedInput{ 0.0, key(platform::Key::W, platform::KeyAction::Press) },
    TimedInput{ 1.0, key(platform::Key::E, platform::KeyAction::Press) },
    TimedInput{ 1.5, key(platform::Key::E, platform::KeyAction::Release) },
    TimedInput{ 3.0, key(platform::Key::W, platform::KeyAction::Release) },
};
constexpr double spawnSeconds{ 1.0 };
// An event is due once the steps reach its time within this: a sum of steps is not exact.
constexpr double timelineEpsilon{ 1e-4 };

// What one run found, read once its engine is gone.
struct GameplayRun
{
    int rate{ 0 };
    std::map<std::string, math::Float3, std::less<>> start; // Each box's location before the first update
    std::map<std::string, math::Float3, std::less<>> rest;  // ... and after the last
    std::uint32_t crates{ 0 };                              // Entities named crateName after the last update
    std::uint32_t platformChecked{ 0 };                     // Frames in which the platform had moved and the marker was checked
    std::uint64_t soundsStarted{ 0 };
    std::uint64_t soundsPlaying{ 0 };                        // After the last update: the looping Ambient Hum still plays
    std::map<std::string, math::Float3, std::less<>> bodies; // The ball's and the vase's locations after the last update
    math::Float3 ballStart;
    float ghostFarSide{ 0.0f }; // How far the ball must travel to have passed the Ghost: its start to the Ghost's far side
    bool goalReached{ false };  // The Goal Zone sent a ContactBegin with the ball
    bool ghostTouched{ false }; // ... and the Ghost one (its layer ignores the ball's, so it must not)
    float meshFloorTop{ 0.0f }; // The mesh floor's height (the plane is flat)
    math::Float3 vaseStart;
    std::optional<math::Float3> vaseSettling;  // The vase's location settleFrames before the last update
    float crateSpawnHeight{ 0.0f };            // The spawner's height, which the crate drops from
    float floorTop{ 0.0f };                    // The top of the floor's box Collider
    std::optional<math::Float3> crateSettling; // The crate's global location settleFrames before the last update (it is the
                                               // child of the holder the spawn places)
    std::optional<math::Float3> crateRest;     // ... and after it
    std::optional<math::Float3> gateStart;     // The Gate's location before the first update
    std::optional<math::Float3> gateEnd;       // Its global location after the last update: where it is drawn
    std::optional<std::string> score;          // The HUD's score text after the last update
    std::uint32_t pausedUpdates{ 0 };          // The updates whose time scale was 0
    bool resumed{ false };                     // The pause menu showed on Escape and hid again on a click on Resume
    std::vector<std::string> errors;
};

auto findByName(world::Registry& registry, std::string_view name) -> world::Entity
{
    for (auto&& [entity, entityName] : registry.view<Name>().each())
    {
        if (entityName.name == name)
            return world::Entity{ entity };
    }
    return {};
}

auto countByName(world::Registry& registry, std::string_view name) -> std::uint32_t
{
    std::uint32_t count{ 0 };
    for (auto&& [entity, entityName] : registry.view<Name>().each())
    {
        if (entityName.name == name)
            ++count;
    }
    return count;
}

// The boxes: the dynamic bodies named boxPrefix and a number, by name, at their Transform's location.
auto boxLocations(world::Registry& registry) -> std::map<std::string, math::Float3, std::less<>>
{
    std::map<std::string, math::Float3, std::less<>> boxes;
    for (auto&& [entity, body, name, transform] : registry.view<physics::RigidBody, Name, Transform>().each())
    {
        if (body.motionType == physics::MotionType::Dynamic && name.name.starts_with(boxPrefix))
            boxes.insert_or_assign(name.name, transform.location);
    }
    return boxes;
}

// The distance from 'from' to the far side of a box entity's Collider, along the line from 'from' to its center: what
// a body moving along that line travels to have passed through it. The box's Transform has no rotation.
auto farSide(world::Registry& registry, world::Entity box, const math::Float3& from) -> std::optional<float>
{
    if (!registry.has<physics::Collider>(box) || !registry.has<Transform>(box))
        return std::nullopt;
    const auto& collider = registry.get<physics::Collider>(box);
    const auto* shape = std::get_if<physics::BoxShape>(&collider.shape);
    if (!shape)
        return std::nullopt;
    const auto& transform = registry.get<Transform>(box);
    const auto center = transform.location + collider.offset * transform.scale;
    const auto distance = math::length(center - from);
    if (distance == 0.0f)
        return std::nullopt;
    const auto direction = (center - from) / distance;
    const auto half = shape->halfExtents * transform.scale;
    return distance + std::abs(direction.x) * half.x + std::abs(direction.y) * half.y + std::abs(direction.z) * half.z;
}

// The height of the top of a box entity's Collider. The box's Transform has no rotation.
auto topOf(world::Registry& registry, world::Entity box) -> std::optional<float>
{
    if (!box || !registry.has<physics::Collider>(box) || !registry.has<Transform>(box))
        return std::nullopt;
    const auto& collider = registry.get<physics::Collider>(box);
    const auto* shape = std::get_if<physics::BoxShape>(&collider.shape);
    if (!shape)
        return std::nullopt;
    const auto& transform = registry.get<Transform>(box);
    return transform.location.z + (collider.offset.z + shape->halfExtents.z) * transform.scale.z;
}

// Whether a contact pairs the entities 'a' and 'b', in either order
auto pairs(const physics::ContactBegin& contact, world::Entity a, world::Entity b) -> bool
{
    return (contact.a == a && contact.b == b) || (contact.a == b && contact.b == a);
}

auto maxDifference(const math::Float4x4& a, const math::Float4x4& b) -> float
{
    float difference{ 0.0f };
    for (std::size_t row = 0; row < 4; ++row)
    {
        for (std::size_t column = 0; column < 4; ++column)
            difference = std::max(difference, std::abs(a[row, column] - b[row, column]));
    }
    return difference;
}

// Plays the timeline into the engine's headless input and watches the scene while it runs (see runGameplay).
class GameplayShell final : public Shell
{
public:
    GameplayShell(GameplayRun& run, std::uint32_t frames) :
        m_run{ run },
        m_frames{ frames }
    {
    }

    auto onStartup(Engine& engine) -> std::expected<void, EngineError> override
    {
        m_input = engine.headlessInput();
        if (!m_input)
            return std::unexpected{ EngineError{ .code = EngineErrorCode::InvalidArguments, .message = "--gameplay needs the headless input" } };
        return {};
    }

    void onFrame(FrameContext& frame) override
    {
        auto& registry = frame.world.registry();
        // The simulation's time as of the last update: its fixed steps so far
        const auto& time = registry.time();
        const double now = static_cast<double>(time.steps) * time.fixedStepSeconds;
        if (m_frame == 0)
        {
            m_run.start = boxLocations(registry);
            m_platform = findByName(registry, platformName);
            m_marker = findByName(registry, markerName);
            if (!m_platform || !m_marker)
                error(std::format("the scene has no '{}' or no '{}'", platformName, markerName));
            findPhysics(registry);
        }
        readContacts(registry);
        if (m_frame + settleFrames == m_frames)
        {
            if (m_vase)
                m_run.vaseSettling = registry.get<Transform>(m_vase).location;
            if (const auto crate = findByName(registry, crateName); crate && registry.has<GlobalTransform>(crate))
                m_run.crateSettling = registry.get<GlobalTransform>(crate).location();
        }

        if (time.timeScale == 0.0f)
            ++m_run.pausedUpdates;

        m_input->beginFrame();
        for (; m_next < timeline.size() && timeline[m_next].seconds <= now + timelineEpsilon; ++m_next)
            m_input->apply(timeline[m_next].event);
        pause(frame, now);

        if (now + timelineEpsilon < spawnSeconds && countByName(registry, crateName) != 0)
            error(std::format("'{}' exists at {:.3f} s, before the Spawn action", crateName, now));
        checkPlatform(registry);
        frame.update(frame.world, world::UpdateMode::Play);
        ++m_frame;
    }

    // After the last update: where the boxes came to rest, and the crate.
    void onShutdown() override
    {
        if (m_frame != m_frames || !m_world)
            return;
        auto& registry = m_world->registry();
        m_run.rest = boxLocations(registry);
        m_run.crates = countByName(registry, crateName);
        for (const auto entity : { m_ball, m_vase })
        {
            if (entity && registry.valid(entity))
                m_run.bodies.insert_or_assign(registry.get<Name>(entity).name, registry.get<Transform>(entity).location);
        }
        if (const auto crate = findByName(registry, crateName); crate && registry.has<GlobalTransform>(crate))
            m_run.crateRest = registry.get<GlobalTransform>(crate).location();
        if (m_gate && registry.valid(m_gate) && registry.has<GlobalTransform>(m_gate))
            m_run.gateEnd = registry.get<GlobalTransform>(m_gate).location();
        if (const auto hud = findByName(registry, hudName); hud && registry.has<UiCanvas>(hud))
        {
            const auto* tree = registry.get<UiCanvas>(hud).tree();
            if (const auto* score = tree ? tree->find<ui::Label>(scorePath) : nullptr)
                m_run.score = score->text();
        }
    }

    void setWorld(world::World& world) { m_world = &world; }

private:
    // Before the first update: the entities of the physics checks, and where they begin
    void findPhysics(world::Registry& registry)
    {
        const auto spawner = findByName(registry, spawnerName);
        if (spawner && registry.has<Transform>(spawner))
            m_run.crateSpawnHeight = registry.get<Transform>(spawner).location.z;
        else
            error(std::format("the scene has no '{}' with a Transform", spawnerName));
        if (const auto top = topOf(registry, findByName(registry, floorName)))
            m_run.floorTop = *top;
        else
            error(std::format("the scene has no '{}' with a box Collider", floorName));
        // A root entity, so its Transform's location is its global one
        m_gate = findByName(registry, gateName);
        if (m_gate && registry.has<Transform>(m_gate) && !registry.get<Parent>(m_gate).entity)
            m_run.gateStart = registry.get<Transform>(m_gate).location;
        else
            error(std::format("the scene has no root entity '{}' with a Transform", gateName));

        m_ball = findByName(registry, ballName);
        m_goal = findByName(registry, goalName);
        m_ghost = findByName(registry, ghostName);
        m_vase = findByName(registry, vaseName);
        const auto meshFloor = findByName(registry, meshFloorName);
        bool found{ true };
        for (const auto& [entity, name] : { std::pair{ m_ball, ballName }, std::pair{ m_goal, goalName }, std::pair{ m_ghost, ghostName },
                 std::pair{ meshFloor, meshFloorName }, std::pair{ m_vase, vaseName } })
        {
            if (!entity || !registry.has<Transform>(entity))
            {
                error(std::format("the scene has no '{}' with a Transform", name));
                found = false;
            }
        }
        if (!found)
        {
            m_ball = m_goal = m_ghost = m_vase = {};
            return;
        }
        m_run.ballStart = registry.get<Transform>(m_ball).location;
        m_run.meshFloorTop = registry.get<Transform>(meshFloor).location.z;
        m_run.vaseStart = registry.get<Transform>(m_vase).location;
        if (const auto distance = farSide(registry, m_ghost, m_run.ballStart))
            m_run.ghostFarSide = *distance;
        else
            error(std::format("'{}' has no box Collider", ghostName));
    }

    // The contacts that the last update's fixed steps began
    void readContacts(world::Registry& registry)
    {
        if (!m_ball)
            return;
        for (const auto& contact : registry.events().read<physics::ContactBegin>())
        {
            if (pairs(contact, m_ball, m_goal))
                m_run.goalReached = true;
            if (pairs(contact, m_ball, m_ghost))
                m_run.ghostTouched = true;
        }
    }

    // As the last update left them: in a frame after the platform moved, its child's global matrix is the platform's
    // times the child's local one, so the child followed in the same update (#257).
    void checkPlatform(world::Registry& registry)
    {
        if (!m_platform || !m_marker || !registry.has<GlobalTransform>(m_platform) || !registry.has<GlobalTransform>(m_marker))
            return;
        const auto platform = registry.get<GlobalTransform>(m_platform).matrix;
        const bool moved = m_lastPlatform && maxDifference(platform, *m_lastPlatform) > 0.0f;
        m_lastPlatform = platform;
        if (!moved)
            return;
        const auto expected = platform * registry.get<Transform>(m_marker).matrix();
        const auto difference = maxDifference(registry.get<GlobalTransform>(m_marker).matrix, expected);
        if (difference > matrixTolerance)
            error(std::format("in frame {} the platform moved, and its child's global matrix differs from the platform's times its "
                              "local one by {}",
                m_frame, difference));
        ++m_run.platformChecked;
    }

    // The pause menu: Escape shows it and pauses the game, which then stands still; a click on Resume hides it and
    // restores the time scale its Slider sets
    void pause(FrameContext& frame, double now)
    {
        auto& registry = frame.world.registry();
        if (!m_pauseFrame)
        {
            if (now + timelineEpsilon >= pauseSeconds)
            {
                m_pauseFrame = m_frame;
                m_input->apply(key(platform::Key::Escape, platform::KeyAction::Press));
            }
            return;
        }
        const auto since = m_frame - *m_pauseFrame;
        if (since == pauseReleaseFrame)
        {
            // After the last update that stepped: the PauseMenu script saw Escape in it
            m_input->apply(key(platform::Key::Escape, platform::KeyAction::Release));
            m_pausedAt = now;
            if (m_ball)
                m_pausedBall = registry.get<Transform>(m_ball).location;
        }
        else if (since == pausedFrame)
        {
            auto* canvas = pauseCanvas(registry);
            if (!canvas)
                return;
            if (!canvas->visible || frame.world.timeScale() != 0.0f || registry.time().timeScale != 0.0f)
            {
                error(std::format("after Escape '{}' is {}, the world's time scale is {} and the last update's {}, expected it shown at 0",
                    pauseName, canvas->visible ? "shown" : "hidden", frame.world.timeScale(), registry.time().timeScale));
                return;
            }
            const auto* resume = canvas->tree()->find(resumePath);
            if (!resume)
            {
                error(std::format("'{}' has no control '{}'", pauseName, resumePath));
                return;
            }
            // The tree is laid out at the view's extent, which shows the game: the cursor is in both their pixels
            m_resumeAt = resume->rect().position + resume->rect().size * 0.5f;
            frame.engine.feedCanvasInput({ .cursor = m_resumeAt, .primaryDown = true, .primaryPressed = true });
            m_clicked = true;
        }
        else if (since == clickReleaseFrame && m_clicked)
            frame.engine.feedCanvasInput({ .cursor = m_resumeAt, .primaryReleased = true });
        else if (since + 1 == resumedFrame && m_clicked)
        {
            // After the last update at a time scale of 0: nothing stepped since Escape
            if (now != m_pausedAt)
                error(std::format("the fixed steps went on from {:.3f} s to {:.3f} s while the game was paused", m_pausedAt, now));
            if (m_ball && math::length(registry.get<Transform>(m_ball).location - m_pausedBall) > pausedTolerance)
                error(std::format("'{}' moved while the game was paused", ballName));
        }
        else if (since == resumedFrame && m_clicked)
        {
            auto* canvas = pauseCanvas(registry);
            if (!canvas)
                return;
            const auto* slider = canvas->tree()->find<ui::Slider>(timeScalePath);
            if (!slider)
            {
                error(std::format("'{}' has no Slider '{}'", pauseName, timeScalePath));
                return;
            }
            if (canvas->visible || frame.world.timeScale() != slider->value() || registry.time().timeScale != slider->value())
            {
                error(std::format("after the click on Resume '{}' is {}, the world's time scale is {} and the last update's {}, expected it "
                                  "hidden at the Slider's {}",
                    pauseName, canvas->visible ? "shown" : "hidden", frame.world.timeScale(), registry.time().timeScale, slider->value()));
                return;
            }
            m_run.resumed = true;
        }
    }

    // The pause menu's canvas, with its tree
    auto pauseCanvas(world::Registry& registry) -> UiCanvas*
    {
        const auto entity = findByName(registry, pauseName);
        if (!entity || !registry.has<UiCanvas>(entity) || !registry.get<UiCanvas>(entity).tree())
        {
            error(std::format("the scene has no entity '{}' with a UiCanvas and its control tree", pauseName));
            return nullptr;
        }
        return &registry.get<UiCanvas>(entity);
    }

    void error(std::string message)
    {
        // One per kind is enough: a broken check fails every frame
        if (std::ranges::find(m_run.errors, message) == m_run.errors.end() && m_run.errors.size() < 10)
            m_run.errors.push_back(std::move(message));
    }

    GameplayRun& m_run;
    std::uint32_t m_frames;
    platform::InputState* m_input{ nullptr };
    world::World* m_world{ nullptr };
    std::uint32_t m_frame{ 0 };
    std::size_t m_next{ 0 }; // The first event of the timeline not applied yet
    world::Entity m_platform;
    world::Entity m_marker;
    world::Entity m_ball;
    world::Entity m_goal;
    world::Entity m_ghost;
    world::Entity m_vase;
    world::Entity m_gate;
    std::optional<math::Float4x4> m_lastPlatform;
    std::optional<std::uint32_t> m_pauseFrame; // The frame Escape was applied in
    double m_pausedAt{ 0.0 };                  // The simulated time when the pause began
    math::Float3 m_pausedBall;                 // The ball's location then
    math::Float2 m_resumeAt;                   // Where the click on Resume goes, in the view's pixels
    bool m_clicked{ false };
};

// Runs the gameplay scene once, its world's clock fixed at 1/rate s, for gameplaySeconds of simulation and the paused
// updates, saving the last frame to 'screenshot' (none when empty).
auto runOnce(int rate, [[maybe_unused]] const std::filesystem::path& screenshot) -> GameplayRun
{
    GameplayRun run{ .rate = rate };
#ifdef AEGIS_TEST_EXAMPLES
    const auto frameSeconds = 1.0f / static_cast<float>(rate);
    const auto frames = static_cast<std::uint32_t>(std::lround(gameplaySeconds * rate)) + pausedUpdates;
    auto engine = Engine::create({
        .title = "aegis-test",
        .width = gameplayExtent.x,
        .height = gameplayExtent.y,
        .headless = true,
        .frames = frames,
        .screenshot = screenshot.string(),
        .pipelineCache = false,
    });
    if (!engine)
    {
        run.errors.push_back(std::format("failed to create the engine: {}", describe(engine.error())));
        return run;
    }

    // The game's types before its scene loads, and its systems in every world, as the launcher does
    const auto game = aegis::launch::gameModule();
    if (game.registerTypes)
    {
        auto& types = (*engine)->types();
        if (auto registered = game.registerTypes(types).and_then([&types] { return types.validate(); }); !registered)
        {
            run.errors.push_back(std::format("registering the {} game's types failed: {}", game.name, reflect::describe(registered.error())));
            return run;
        }
    }
    if (game.setupWorld)
        (*engine)->setWorldSetup([&engine = **engine, setup = game.setupWorld](world::World& world) { setup(engine, world); });

    auto shell = std::make_unique<GameplayShell>(run, frames);
    shell->setWorld((*engine)->world());
    (*engine)->setShell(std::move(shell));
    (*engine)->world().clock() = core::FrameClock::fixed(frameSeconds);

    const auto scene = (*engine)->assets().find(gameplaySceneFile);
    if (!scene)
    {
        run.errors.push_back(std::format("'{}' is not in the sample project", gameplaySceneFile));
        return run;
    }
    if (auto loaded = (*engine)->loadScene(*scene); !loaded)
    {
        run.errors.push_back(describe(loaded.error()));
        return run;
    }
    (*engine)->waitForAssets();
    if ((*engine)->run() != exitSuccess)
        run.errors.push_back("the engine's run failed (see the log)");
    run.soundsStarted = (*engine)->audio().stats().started;
    run.soundsPlaying = (*engine)->audio().stats().playing;
    engine->reset(); // The shell has finished with the run
#else
    run.errors.push_back("aegis-test was built without the Examples game (the samples are not checked out)");
#endif
    return run;
}

// The checks of one run on its own.
auto checkRun(const GameplayRun& run) -> std::vector<std::string>
{
    auto errors = run.errors;
    if (run.rest.size() != 5 || run.start.size() != 5)
        errors.push_back(std::format("{} boxes at the start and {} at the end, expected 5", run.start.size(), run.rest.size()));
    for (const auto& [name, rest] : run.rest)
    {
        const auto start = run.start.find(name);
        if (start != run.start.end() && math::length(rest - start->second) < pushedDistance)
            errors.push_back(std::format("'{}' moved {:.3f} m, less than {} m: the character didn't push it", name, math::length(rest - start->second), pushedDistance));
    }
    if (run.crates != 1)
        errors.push_back(std::format("{} '{}' entities after the Spawn action, expected 1", run.crates, crateName));
    if (run.soundsStarted != 2)
        errors.push_back(std::format("{} sounds started, expected 2: the Ambient Hum on begin and the character's first push", run.soundsStarted));
    if (run.soundsPlaying < 1)
        errors.push_back("no sound plays after the last update, though the Ambient Hum loops");
    if (run.platformChecked == 0)
        errors.push_back("the platform never moved, so its child was never checked");

    // The ball, launched through the Ghost (whose layer ignores the ball's) and the Goal Zone (a sensor)
    if (const auto ball = run.bodies.find(ballName); ball != run.bodies.end())
    {
        const auto travelled = math::length(ball->second - run.ballStart);
        if (travelled < run.ghostFarSide)
            errors.push_back(std::format("'{}' ended {:.3f} m from its start, short of the far side of '{}' {:.3f} m away: the launch "
                                         "or the layers failed",
                ballName, travelled, ghostName, run.ghostFarSide));
    }
    else
        errors.push_back(std::format("no '{}' after the last update", ballName));
    if (!run.goalReached)
        errors.push_back(std::format("'{}' sent no ContactBegin with '{}'", goalName, ballName));
    if (run.ghostTouched)
        errors.push_back(std::format("'{}' and '{}' began a contact, though their layers ignore each other", ballName, ghostName));

    // The Gate, which the Goal Zone's ContactMover raised once the ball reached it: its global transform, so the move
    // reached what the renderer draws
    if (run.gateStart)
    {
        const auto expected = *run.gateStart + gateRise;
        if (!run.gateEnd)
            errors.push_back(std::format("no '{}' with a GlobalTransform after the last update", gateName));
        else if (const auto distance = math::length(*run.gateEnd - expected); distance > gateTolerance)
            errors.push_back(std::format("'{}' ended at ({:.3f}, {:.3f}, {:.3f}), {:.4f} m from ({:.3f}, {:.3f}, {:.3f}) where the Goal "
                                         "Zone's ContactMover raises it",
                gateName, run.gateEnd->x, run.gateEnd->y, run.gateEnd->z, distance, expected.x, expected.y, expected.z));
    }

    // The vase, a convex hull dropped onto the triangle-mesh floor, lies on it at rest
    if (const auto vase = run.bodies.find(vaseName); vase != run.bodies.end())
    {
        const auto height = vase->second.z;
        if (height < run.meshFloorTop - restSlop || height >= run.vaseStart.z)
            errors.push_back(std::format("'{}' ended at a height of {:.3f} m, not on '{}' ({:.3f} m) below its drop height ({:.3f} m)",
                vaseName, height, meshFloorName, run.meshFloorTop, run.vaseStart.z));
        if (!run.vaseSettling)
            errors.push_back(std::format("'{}' was not watched over the last {} frames", vaseName, settleFrames));
        else if (const auto moved = math::length(vase->second - *run.vaseSettling); moved >= settleDistance)
            errors.push_back(std::format("'{}' still moves ({:.4f} m over the last {} frames)", vaseName, moved, settleFrames));
    }
    else
        errors.push_back(std::format("no '{}' after the last update", vaseName));

    // The crate, dropped from the spawner by the Spawn action, fell onto the floor and lies at rest
    if (run.crateRest)
    {
        const auto height = run.crateRest->z;
        if (height <= run.floorTop || height >= run.crateSpawnHeight)
            errors.push_back(std::format("'{}' ended at a height of {:.3f} m, not above '{}' ({:.3f} m) below its spawn height ({:.3f} m)",
                crateName, height, floorName, run.floorTop, run.crateSpawnHeight));
        if (!run.crateSettling)
            errors.push_back(std::format("'{}' was not watched over the last {} frames", crateName, settleFrames));
        else if (const auto moved = std::abs(height - run.crateSettling->z); moved >= settleDistance)
            errors.push_back(std::format("'{}' still moves ({:.4f} m along z over the last {} frames)", crateName, moved, settleFrames));
    }
    else
        errors.push_back(std::format("no '{}' with a GlobalTransform after the last update", crateName));

    // The HUD and the pause menu
    if (!run.score)
        errors.push_back(std::format("the scene has no entity '{}' whose canvas shows a Label '{}'", hudName, scorePath));
    else if (*run.score != scoreText)
        errors.push_back(std::format("after the ball reached '{}' the HUD's '{}' reads '{}', not '{}'", goalName, scorePath, *run.score, scoreText));
    if (!run.resumed)
        errors.push_back(std::format("'{}' did not pause the game on Escape and resume it on a click on Resume", pauseName));
    if (run.pausedUpdates != pausedUpdates)
        errors.push_back(std::format("{} updates ran at a time scale of 0, not {}: the run covers another simulated time than {} s",
            run.pausedUpdates, pausedUpdates, gameplaySeconds));
    return errors;
}

// --compare: the last frame of the last run, as the engine saved it, against the reference.
auto compareFrame(const Options& options, const std::filesystem::path& file) -> std::expected<void, std::string>
{
    int width{ 0 };
    int height{ 0 };
    int channels{ 0 };
    const std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> image{
        stbi_load(file.string().c_str(), &width, &height, &channels, 4), &stbi_image_free
    };
    if (!image)
        return std::unexpected{ std::format("failed to read the frame '{}'", file.string()) };
    if (std::cmp_not_equal(width, gameplayExtent.x) || std::cmp_not_equal(height, gameplayExtent.y))
        return std::unexpected{ std::format("the frame is {}x{}, the target {}x{}", width, height, gameplayExtent.x, gameplayExtent.y) };
    return compareToReference(options, std::as_bytes(std::span{ image.get(), std::size_t{ gameplayExtent.x } * gameplayExtent.y * 4 }), gameplayExtent);
}
}

auto runGameplay(const Options& options) -> int
{
    // The last run saves its last frame: to --screenshot, or for --compare to a file of its own.
    std::filesystem::path frameFile{ options.screenshot };
    if (frameFile.empty() && !options.compare.empty())
        frameFile = std::filesystem::temp_directory_path() / std::format("aegis-test-gameplay-{:016x}.png", std::random_device{}() * 0x100000001ull);

    int exitCode{ exitSuccess };
    std::vector<GameplayRun> runs;
    for (const auto rate : gameplayRates)
    {
        runs.push_back(runOnce(rate, rate == gameplayRates.back() ? frameFile : std::filesystem::path{}));
        const auto& run = runs.back();
        const auto errors = checkRun(run);
        for (const auto& message : errors)
            std::println("Gameplay check failed at 1/{} s: {}", rate, message);
        if (!errors.empty())
            exitCode = exitFailure;
        else
            std::println("Gameplay at 1/{} s: the crate spawned and lies on the floor, two sounds started and the hum still plays, the "
                         "platform's child followed it in {} frames, the ball passed the ghost into the goal zone, raised the gate and "
                         "scored on the HUD, the vase lies on the mesh floor, and the pause menu paused and resumed the game",
                rate, run.platformChecked);
    }

    if (!options.compare.empty())
    {
        if (auto matched = compareFrame(options, frameFile); !matched)
        {
            std::println("Gameplay frame check failed: {}", matched.error());
            exitCode = exitFailure;
        }
        else
            std::println("Gameplay frame verified: the last frame matches '{}'", options.compare);
        if (options.screenshot.empty())
        {
            std::error_code ignored;
            std::filesystem::remove(frameFile, ignored);
        }
    }

    // The same simulation at every frame time: each box, the ball and the vase come to rest at the same place.
    float worst{ 0.0f };
    const auto compare = [&](const std::map<std::string, math::Float3, std::less<>> GameplayRun::* member) {
        for (const auto& [name, rest] : runs.front().*member)
        {
            for (const auto& other : runs | std::views::drop(1))
            {
                const auto found = (other.*member).find(name);
                if (found == (other.*member).end())
                    continue; // checkRun reported the missing body
                const auto distance = math::length(found->second - rest);
                worst = std::max(worst, distance);
                if (distance > restTolerance)
                {
                    std::println("Gameplay check failed: '{}' rests {:.4f} m apart at 1/{} s and 1/{} s, more than {} m", name, distance,
                        runs.front().rate, other.rate, restTolerance);
                    exitCode = exitFailure;
                }
            }
        }
    };
    compare(&GameplayRun::rest);
    compare(&GameplayRun::bodies);
    if (exitCode == exitSuccess)
        std::println("Gameplay verified: the boxes, the ball and the vase rest at most {:.5f} m apart at 1/30, 1/60 and 1/144 s", worst);
    return exitCode;
}
}
