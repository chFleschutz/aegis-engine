module;

#include <stb/stb_image.h>

module aegis.test;

import std;
import aegis.assets.data;
import aegis.audio;
import aegis.core;
import aegis.engine;
import aegis.math;
import aegis.paths;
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
constexpr std::string_view showHintPath{ "Menu/Items/ShowHint" }; // A CheckBox that shows or hides the HUD's hint
constexpr std::string_view timeScalePath{ "Menu/Items/TimeScale" };
constexpr std::string_view hintPath{ "Hud/Hint" };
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
constexpr std::uint32_t soundResumedFrame{ 7 }; // Two frames after the update that resumed the game: the Ambient Hum is heard
// The updates the time scale is 0 in: from the one after the PauseMenu script saw Escape (World::setTimeScale applies
// from the next update) to the one it read the ControlPressed in. They run no fixed steps, so every run renders this
// many frames more to cover gameplaySeconds of simulation.
constexpr std::uint32_t pausedUpdates{ 4 };
// How far the ball may move over the paused updates, in meters: nothing steps, so this only allows for rounding
constexpr float pausedTolerance{ 1e-5f };

// The keyboard run of the pause menu, after the save and load: the platform keys begin after the canvases' trees were
// built, and the run's frames leave room for its steps (two frames each, a key down and up) and the two after the resume
constexpr int menuKeysRate{ 60 };
constexpr std::uint32_t menuKeysStartFrame{ 2 };
constexpr std::uint32_t menuKeysFrames{ 24 };
// The input action the PauseMenu script shows the menu on, bound to Escape
constexpr std::string_view pauseAction{ "Pause" };
// The Slider's value after Left twice from its 1 by its step of 0.1, and how far its floats may lie from it
constexpr float menuKeysScale{ 0.8f };
constexpr float menuKeysScaleTolerance{ 1e-4f };

// The save-and-load run, after the others: the QuickSave script saves the world to this slot on F5 and loads it on F9
constexpr int saveLoadRate{ 60 };
constexpr std::string_view humName{ "Ambient Hum" }; // Its clip is the run's music too, which the load doesn't end
constexpr std::string_view quickSaveSlot{ "quick" };
// F5 goes down before the first frame whose start has the fixed steps at or past this: the ball was launched at 2 s
// and is short of the Ghost, so it overlaps no sensor and the restore begins no contact twice
constexpr double quickSaveSeconds{ 2.1 };
// F9 goes down then: the ball has reached the Goal Zone, the Gate has risen, and restoreCompareSteps after the save
// have run
constexpr double quickLoadSeconds{ 4.5 };
// The frames the load may take: it runs at the safe point of the frame F9 is seen in
constexpr std::uint32_t restoreFrames{ 5 };
// The fixed steps after the save at which the restored ball is compared with the saved run's
constexpr std::uint64_t restoreCompareSteps{ 120 };
// How far apart they may lie, in meters. The restored bodies keep their saved Jolt IDs, motion, sleep and cached contacts
// (Collider::physicsState), so the restored world steps exactly as the saved one did; this only allows for what a save
// game does not hold (a body whose collision mesh is still loading when the world restores).
constexpr float restoreTolerance{ 0.01f };
// The frames of the run: up to the load, the restored world playing from the save to the load's time again, and a
// second more
constexpr std::uint32_t saveLoadFrames{ static_cast<std::uint32_t>((2.0 * quickLoadSeconds - quickSaveSeconds + 1.0) * saveLoadRate + 0.5) };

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
    std::vector<std::byte> menuFrame;          // The last frame before the click on Resume, the menu shown (RGBA8), when
                                               // the run reads it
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
    // 'readMenu': read the frame the pause menu shows in back into GameplayRun::menuFrame
    GameplayShell(GameplayRun& run, std::uint32_t frames, bool readMenu) :
        m_run{ run },
        m_frames{ frames },
        m_readMenu{ readMenu }
    {
    }

    auto onStartup(Engine& engine, ShellReply& /*first*/) -> std::expected<void, EngineError> override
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
            // The last frame drew the menu as the PauseMenu script showed it, before the cursor reaches it
            if (m_readMenu)
            {
                if (auto pixels = frame.engine.readFrame())
                    m_run.menuFrame = std::move(*pixels);
                else
                    error(std::format("reading the frame '{}' shows in back failed: {}", pauseName, describe(pixels.error())));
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
            // Mixed since that update: the Ambient Hum, the one sound left, is on a bus the pause silences
            if (const auto sounds = frame.engine.audio().stats(); sounds.paused != 1 || sounds.peak != 0.0f)
                error(std::format("while the game was paused {} sounds were paused and the peak was {}, expected 1 and 0", sounds.paused, sounds.peak));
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
        else if (since == soundResumedFrame && m_clicked)
        {
            if (const auto sounds = frame.engine.audio().stats(); sounds.paused != 0 || sounds.peak <= 0.0f)
                error(std::format("after the resume {} sounds were paused and the peak was {}, expected 0 and more than 0", sounds.paused, sounds.peak));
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
    bool m_readMenu;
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

// The sounds the engine started over a run, and the ones that still play after it
struct SoundCounts
{
    std::uint64_t started{ 0 };
    std::uint64_t playing{ 0 };
};

// What the save-and-load run found.
struct SaveLoadRun
{
    std::optional<math::Float3> gateStart;      // The Gate's location before the first update
    bool saved{ false };                        // F5 was pressed
    bool goalBeforeLoad{ false };               // The ball reached the Goal Zone before F9
    std::optional<math::Float3> gateBeforeLoad; // The Gate's global location when F9 was pressed
    std::uint64_t soundsBeforeLoad{ 0 };        // The sounds started by then
    bool musicAfterLoad{ false };               // Before the restored world's first update the music plays, and nothing else
    bool musicAtEnd{ false };                   // After the last update it is still the world's music
    std::optional<std::uint64_t> restoredSteps; // The fixed steps of the restored world
    std::optional<math::Float3> gateAfterLoad;  // The Gate's location in the restored world, before its first update
    std::optional<float> restoredDistance;      // How far the ball lay from its saved run, restoreCompareSteps after the save
    bool goalAfterLoad{ false };                // The ball reached the Goal Zone in the restored world
    std::optional<math::Float3> gateEnd;        // The Gate's global location after the last update
    SoundCounts sounds;                         // Over the whole run
    std::vector<std::string> errors;
};

// Quick-saves the gameplay scene with F5 and loads it back with F9, through the QuickSave script, and watches the
// restored world play on as the saved one did (see runSaveLoad).
class SaveLoadShell final : public Shell
{
public:
    explicit SaveLoadShell(SaveLoadRun& run) :
        m_run{ run }
    {
    }

    auto onStartup(Engine& engine, ShellReply& /*first*/) -> std::expected<void, EngineError> override
    {
        m_engine = &engine;
        m_input = engine.headlessInput();
        if (!m_input)
            return std::unexpected{ EngineError{ .code = EngineErrorCode::InvalidArguments, .message = "--gameplay needs the headless input" } };
        return {};
    }

    void onFrame(FrameContext& frame) override
    {
        auto& registry = frame.world.registry();
        // The simulation's time as of the last update: its fixed steps so far, which a restore sets back
        const auto& time = registry.time();
        const double now = static_cast<double>(time.steps) * time.fixedStepSeconds;
        m_input->beginFrame();
        if (m_frame == 0)
        {
            find(registry);
            if (m_gate)
                m_run.gateStart = registry.get<Transform>(m_gate).location;
            startMusic(registry);
        }
        else if (m_loadFrame && !m_run.restoredSteps && time.steps < m_lastSteps)
        {
            const auto sounds = frame.engine.audio().stats();
            m_run.musicAfterLoad = m_music && audio::music(registry) == m_music && sounds.playing == 1 && sounds.paused == 0;
            restored(registry, now);
        }
        m_lastSteps = time.steps;
        readContacts(registry);

        for (; m_next < timeline.size() && timeline[m_next].seconds <= now + timelineEpsilon; ++m_next)
            m_input->apply(timeline[m_next].event);
        quickKeys(frame, now);
        if (m_ball)
            watchBall(registry, time.steps);

        frame.update(frame.world, world::UpdateMode::Play);
        ++m_frame;
    }

    void onShutdown() override
    {
        if (!m_engine)
            return;
        auto& registry = m_engine->world().registry();
        m_run.musicAtEnd = m_music && audio::music(registry) == m_music;
        if (m_gate && registry.valid(m_gate) && registry.has<GlobalTransform>(m_gate))
            m_run.gateEnd = registry.get<GlobalTransform>(m_gate).location();
    }

private:
    // The entities the run watches, by name: again after the restore, which replaces their handles
    void find(world::Registry& registry)
    {
        m_ball = findByName(registry, ballName);
        m_goal = findByName(registry, goalName);
        m_gate = findByName(registry, gateName);
        if (!m_ball || !m_goal || !m_gate || !registry.has<Transform>(m_ball) || !registry.has<Transform>(m_gate))
        {
            error(std::format("the scene has no '{}', '{}' and '{}' with a Transform", ballName, goalName, gateName));
            m_ball = m_goal = m_gate = {};
        }
    }

    // The hum's clip as the world's music, on another bus than the hum itself
    void startMusic(world::Registry& registry)
    {
        const auto hum = findByName(registry, humName);
        if (!hum || !registry.has<audio::AudioSource>(hum))
        {
            error(std::format("the scene has no '{}' with an AudioSource", humName));
            return;
        }
        const auto clip = registry.get<audio::AudioSource>(hum).clip;
        if (auto played = audio::playMusic(registry, clip); !played)
            error(std::format("the music does not play: {}", audio::describe(played.error())));
        else
            m_music = clip.id();
    }

    void readContacts(world::Registry& registry)
    {
        if (!m_ball)
            return;
        for (const auto& contact : registry.events().read<physics::ContactBegin>())
        {
            if (pairs(contact, m_ball, m_goal))
                (m_run.restoredSteps ? m_run.goalAfterLoad : m_run.goalBeforeLoad) = true;
        }
    }

    // F5 once the ball was launched and before it reaches the Ghost, F9 after it reached the Goal Zone, each released
    // in the frame after
    void quickKeys(FrameContext& frame, double now)
    {
        if (!m_saveFrame && now + timelineEpsilon >= quickSaveSeconds)
        {
            m_saveFrame = m_frame;
            m_input->apply(key(platform::Key::F5, platform::KeyAction::Press));
            m_run.saved = true;
        }
        else if (m_saveFrame && m_frame == *m_saveFrame + 1)
            m_input->apply(key(platform::Key::F5, platform::KeyAction::Release));

        if (!m_loadFrame && !m_run.restoredSteps && now + timelineEpsilon >= quickLoadSeconds)
        {
            // As the saved run left it, before the load
            auto& registry = frame.world.registry();
            m_run.soundsBeforeLoad = frame.engine.audio().stats().started;
            if (m_gate && registry.has<GlobalTransform>(m_gate))
                m_run.gateBeforeLoad = registry.get<GlobalTransform>(m_gate).location();
            m_loadFrame = m_frame;
            m_input->apply(key(platform::Key::F9, platform::KeyAction::Press));
        }
        else if (m_loadFrame && m_frame == *m_loadFrame + 1)
            m_input->apply(key(platform::Key::F9, platform::KeyAction::Release));
        else if (m_loadFrame && !m_run.restoredSteps && m_frame == *m_loadFrame + restoreFrames)
            error(std::format("F9 restored no world in {} frames", restoreFrames));
    }

    // The first frame of the restored world, before its first update and after the input's beginFrame
    void restored(world::Registry& registry, double now)
    {
        m_run.restoredSteps = registry.time().steps;
        find(registry);
        if (m_gate)
            m_run.gateAfterLoad = registry.get<Transform>(m_gate).location;
        // The timeline plays on from the restored time, so the restored world gets the input the saved one got: the
        // keys held then go down again (the load came after the timeline's last event, so every key is up)
        std::map<platform::Key, bool> held;
        m_next = 0;
        for (; m_next < timeline.size() && timeline[m_next].seconds <= now + timelineEpsilon; ++m_next)
        {
            if (const auto* event = std::get_if<platform::KeyEvent>(&timeline[m_next].event))
                held.insert_or_assign(event->key, event->action == platform::KeyAction::Press);
        }
        for (const auto& [heldKey, down] : held)
        {
            if (down)
                m_input->apply(key(heldKey, platform::KeyAction::Press));
        }
    }

    // The ball's location at each fixed step from F5 to F9, and in the restored world the step restoreCompareSteps
    // after the save: the same step of the saved run
    void watchBall(world::Registry& registry, std::uint64_t steps)
    {
        const auto location = registry.get<Transform>(m_ball).location;
        if (!m_run.restoredSteps)
        {
            if (m_saveFrame && !m_loadFrame)
                m_track.insert_or_assign(steps, location);
            return;
        }
        if (steps != *m_run.restoredSteps + restoreCompareSteps || m_run.restoredDistance)
            return;
        if (!m_track.contains(*m_run.restoredSteps))
            error(std::format("the restored world is at step {}, which the run never reached between F5 and F9", *m_run.restoredSteps));
        else if (const auto saved = m_track.find(steps); saved == m_track.end())
            error(std::format("the run did not reach step {} between F5 and F9", steps));
        else
            m_run.restoredDistance = math::length(location - saved->second);
    }

    void error(std::string message)
    {
        if (std::ranges::find(m_run.errors, message) == m_run.errors.end() && m_run.errors.size() < 10)
            m_run.errors.push_back(std::move(message));
    }

    SaveLoadRun& m_run;
    Engine* m_engine{ nullptr };
    platform::InputState* m_input{ nullptr };
    std::uint32_t m_frame{ 0 };
    std::size_t m_next{ 0 };                       // The first event of the timeline not applied yet
    std::uint64_t m_lastSteps{ 0 };                // The fixed steps in the frame before: a restore sets them back
    std::optional<std::uint32_t> m_saveFrame;      // The frame F5 was applied in
    std::optional<std::uint32_t> m_loadFrame;      // ... and F9
    std::optional<assets::AssetId> m_music;        // The clip of the music the run started
    std::map<std::uint64_t, math::Float3> m_track; // The ball's location by fixed step, from F5 to F9
    world::Entity m_ball;
    world::Entity m_goal;
    world::Entity m_gate;
};

// What the keyboard run of the pause menu found.
struct MenuKeysRun
{
    bool verified{ false }; // Every step did what it should, up to the resume
    std::vector<std::string> errors;
};

// The pause menu driven by platform keys alone, applied to the headless input as a player's keys reach the window's:
// the engine builds the canvases' input from it and keeps what they consume from the scripts. Escape pauses, Tab
// moves the focus to Resume, the CheckBox and the Slider, Space hides the HUD's hint, Left twice sets the time scale
// to 0.8, and Escape on the shown menu resumes the game without the Pause action seeing it (see runMenuKeys).
class MenuKeysShell final : public Shell
{
public:
    explicit MenuKeysShell(MenuKeysRun& run) :
        m_run{ run }
    {
    }

    auto onStartup(Engine& engine, ShellReply& /*first*/) -> std::expected<void, EngineError> override
    {
        m_input = engine.headlessInput();
        if (!m_input)
            return std::unexpected{ EngineError{ .code = EngineErrorCode::InvalidArguments, .message = "--gameplay needs the headless input" } };
        return {};
    }

    void onFrame(FrameContext& frame) override
    {
        auto& registry = frame.world.registry();
        // What the scripts saw in the last update: its input and capture last until beginFrame
        const bool pauseSeen = m_input->action(pauseAction).pressed();
        readEvents(registry);
        m_input->beginFrame();
        if (m_held)
        {
            m_input->apply(key(*m_held, platform::KeyAction::Release));
            m_held.reset();
        }
        else if (!m_failed && !m_run.verified && m_frame >= menuKeysStartFrame)
            step(frame);
        if (m_closing && pauseSeen)
            fail(std::format("the Pause action saw Escape while '{}' showed: the modal canvas did not keep it from the scripts", pauseName));
        frame.update(frame.world, world::UpdateMode::Play);
        ++m_frame;
    }

    void onShutdown() override
    {
        if (!m_failed && !m_run.verified)
            m_run.errors.push_back(std::format("the keys reached step {} of the pause menu in {} frames, not its end", m_step, m_frame));
    }

private:
    // The menu's steps, one a frame without a held key: each checks what the last key did and presses the next
    void step(FrameContext& frame)
    {
        auto& registry = frame.world.registry();
        auto* canvas = pauseCanvas(registry);
        if (!canvas)
            return;
        auto& tree = *canvas->tree();
        const auto paused = [&] { return frame.world.timeScale() == 0.0f && registry.time().timeScale == 0.0f; };
        switch (m_step)
        {
        case 0:
            if (canvas->visible)
                return fail(std::format("'{}' shows before Escape", pauseName));
            press(platform::Key::Escape);
            break;
        case 1:
            if (!canvas->visible || !paused())
                return fail(std::format("after Escape '{}' is {}, the world's time scale is {} and the last update's {}, expected it shown at 0",
                    pauseName, canvas->visible ? "shown" : "hidden", frame.world.timeScale(), registry.time().timeScale));
            press(platform::Key::Tab);
            break;
        case 2:
            if (!focused(tree, resumePath, "the first Tab"))
                return;
            press(platform::Key::Tab);
            break;
        case 3:
            if (!focused(tree, showHintPath, "the second Tab"))
                return;
            press(platform::Key::Space);
            break;
        case 4:
        {
            const auto* hint = hudControl(registry, hintPath);
            if (!hint)
                return;
            if (!m_hintChanged || hint->visible())
                return fail(std::format("Space on '{}' {} and the HUD's '{}' is {}, expected a ControlValueChanged that hides it", showHintPath,
                    m_hintChanged ? "sent a ControlValueChanged" : "sent no ControlValueChanged", hintPath, hint->visible() ? "shown" : "hidden"));
            press(platform::Key::Tab);
            break;
        }
        case 5:
            if (!focused(tree, timeScalePath, "the third Tab"))
                return;
            press(platform::Key::Left);
            break;
        case 6:
            press(platform::Key::Left);
            break;
        case 7:
        {
            const auto* slider = tree.find<ui::Slider>(timeScalePath);
            if (!slider)
                return fail(std::format("'{}' has no Slider '{}'", pauseName, timeScalePath));
            if (std::abs(slider->value() - menuKeysScale) > menuKeysScaleTolerance)
                return fail(std::format("after Left twice '{}' is {}, not {}", timeScalePath, slider->value(), menuKeysScale));
            if (!canvas->visible || !paused())
                return fail(std::format("'{}' did not stay shown at a time scale of 0 while the keys went to it", pauseName));
            press(platform::Key::Escape);
            m_closing = true;
            break;
        }
        case 8:
        case 9:
        {
            // After the update Escape went down in and the next one: the menu hid and stays hidden
            const auto* slider = tree.find<ui::Slider>(timeScalePath);
            if (!m_cancelled || canvas->visible || !slider || frame.world.timeScale() != slider->value())
                return fail(std::format("after Escape on the shown '{}' it {} a CanvasCancelled and is {}, the world's time scale {}, expected it "
                                        "hidden at the Slider's {}",
                    pauseName, m_cancelled ? "sent" : "sent no", canvas->visible ? "shown" : "hidden", frame.world.timeScale(), menuKeysScale));
            if (m_step == 9)
            {
                if (registry.time().timeScale != slider->value())
                    return fail(std::format("the update after the resume ran at a time scale of {}, not {}", registry.time().timeScale, slider->value()));
                m_run.verified = true;
            }
            break;
        }
        default:
            break;
        }
        ++m_step;
    }

    // The events of the pause menu's canvas that the last update emitted
    void readEvents(world::Registry& registry)
    {
        const auto menu = findByName(registry, pauseName);
        for (const auto& changed : registry.events().read<ControlValueChanged>())
            m_hintChanged = m_hintChanged || (changed.canvas == menu && changed.path == showHintPath && changed.value == 0.0f);
        for (const auto& cancelled : registry.events().read<CanvasCancelled>())
            m_cancelled = m_cancelled || cancelled.canvas == menu;
    }

    void press(platform::Key pressed)
    {
        m_input->apply(key(pressed, platform::KeyAction::Press));
        m_held = pressed;
    }

    // Whether the control at 'path' has the focus after 'what'
    auto focused(ui::ControlTree& tree, std::string_view path, std::string_view what) -> bool
    {
        const auto* expected = tree.find(path);
        const auto* actual = tree.focused();
        if (expected && actual == expected)
            return true;
        fail(std::format("after {} the focus is on {}, not on '{}'", what, actual ? std::format("'{}'", actual->name()) : std::string{ "no control" }, path));
        return false;
    }

    auto pauseCanvas(world::Registry& registry) -> UiCanvas*
    {
        const auto entity = findByName(registry, pauseName);
        if (!entity || !registry.has<UiCanvas>(entity) || !registry.get<UiCanvas>(entity).tree())
        {
            fail(std::format("the scene has no entity '{}' with a UiCanvas and its control tree", pauseName));
            return nullptr;
        }
        return &registry.get<UiCanvas>(entity);
    }

    auto hudControl(world::Registry& registry, std::string_view path) -> const ui::Control*
    {
        const auto entity = findByName(registry, hudName);
        const auto* tree = entity && registry.has<UiCanvas>(entity) ? registry.get<UiCanvas>(entity).tree() : nullptr;
        const auto* control = tree ? tree->find(path) : nullptr;
        if (!control)
            fail(std::format("the scene has no entity '{}' whose canvas has a control '{}'", hudName, path));
        return control;
    }

    void fail(std::string message)
    {
        if (!m_failed)
            m_run.errors.push_back(std::format("{} (step {})", message, m_step));
        m_failed = true;
    }

    MenuKeysRun& m_run;
    platform::InputState* m_input{ nullptr };
    std::uint32_t m_frame{ 0 };
    std::uint32_t m_step{ 0 };
    std::optional<platform::Key> m_held; // The key pressed last frame, released in this one
    bool m_hintChanged{ false };         // The CheckBox sent a ControlValueChanged unchecking it
    bool m_cancelled{ false };           // The menu's canvas sent a CanvasCancelled
    bool m_closing{ false };             // Escape went to the shown menu: from then on the Pause action must not see it
    bool m_failed{ false };
};

// Runs the gameplay scene for 'frames' frames, its world's clock fixed at 1/rate s, with the shell 'makeShell' makes for
// the engine, saving the last frame to 'screenshot' (none when empty). What fails goes to 'errors'.
auto playGameplay(int rate, std::uint32_t frames, [[maybe_unused]] const std::filesystem::path& screenshot,
    [[maybe_unused]] const std::function<std::unique_ptr<Shell>(Engine&)>& makeShell, std::vector<std::string>& errors) -> SoundCounts
{
    SoundCounts sounds;
#ifdef AEGIS_TEST_EXAMPLES
    const auto frameSeconds = 1.0f / static_cast<float>(rate);
    auto engine = createTestEngine({
        .title = "aegis-test",
        .width = gameplayExtent.x,
        .height = gameplayExtent.y,
        .headless = true,
        .frames = frames,
        .screenshot = screenshot.string(),
        .waitForStartupAssets = true,
        .pipelineCache = false,
    });
    if (!engine)
    {
        errors.push_back(std::format("failed to create the engine: {}", describe(engine.error())));
        return sounds;
    }

    (*engine)->world().clock() = core::FrameClock::fixed(frameSeconds);
    // The game with its types, systems and onStartup, as the launcher starts it
    const auto game = aegis::launch::gameModule();
    if (auto started = (*engine)->start({ .game = &game, .createShell = makeShell, .scene = gameplaySceneFile }); !started)
    {
        errors.push_back(describe(started.error()));
        return sounds;
    }
    if ((*engine)->run() != exitSuccess)
        errors.push_back("the engine's run failed (see the log)");
    sounds = { .started = (*engine)->audio().stats().started, .playing = (*engine)->audio().stats().playing };
    engine->reset(); // The shell has finished with the run
#else
    errors.push_back("aegis-test was built without the Examples game (the samples are not checked out)");
#endif
    return sounds;
}

// Runs the gameplay scene once, its world's clock fixed at 1/rate s, for gameplaySeconds of simulation and the paused
// updates, saving the last frame to 'screenshot' (none when empty) and with 'readMenu' reading the pause menu's frame
// into GameplayRun::menuFrame.
auto runOnce(int rate, const std::filesystem::path& screenshot, bool readMenu) -> GameplayRun
{
    GameplayRun run{ .rate = rate };
    const auto frames = static_cast<std::uint32_t>(std::lround(gameplaySeconds * rate)) + pausedUpdates;
    const auto sounds = playGameplay(rate, frames, screenshot, [&](Engine& engine) {
        auto shell = std::make_unique<GameplayShell>(run, frames, readMenu);
        shell->setWorld(engine.world());
        return shell; }, run.errors);
    run.soundsStarted = sounds.started;
    run.soundsPlaying = sounds.playing;
    return run;
}

// Plays the gameplay scene at 1/saveLoadRate s, quick-saving it with F5 and loading it back with F9 (SaveLoadShell).
// The save goes to the sample project's quick slot, which is removed afterwards unless it was there before.
auto runSaveLoad() -> SaveLoadRun
{
    SaveLoadRun run;
    const auto file = paths::saved(paths::project()) / std::format("{}.save", quickSaveSlot);
    std::error_code ignored;
    const bool existed = std::filesystem::exists(file, ignored);
    run.sounds = playGameplay(saveLoadRate, saveLoadFrames, {}, [&](Engine&) { return std::make_unique<SaveLoadShell>(run); }, run.errors);
    if (!existed)
        std::filesystem::remove(file, ignored);
    return run;
}

// Plays the gameplay scene at 1/menuKeysRate s, driving its pause menu through the platform keys (MenuKeysShell).
auto runMenuKeys() -> MenuKeysRun
{
    MenuKeysRun run;
    playGameplay(menuKeysRate, menuKeysFrames, {}, [&](Engine&) { return std::make_unique<MenuKeysShell>(run); }, run.errors);
    return run;
}

auto checkSaveLoad(const SaveLoadRun& run) -> std::vector<std::string>
{
    auto errors = run.errors;
    const auto atLocation = [](const std::optional<math::Float3>& location, const math::Float3& expected) {
        return location && math::length(*location - expected) <= gateTolerance;
    };
    if (!run.saved)
        errors.push_back("F5 was never pressed");
    if (!run.gateStart)
        return errors; // The shell reported the missing entities

    // The saved run, before the load
    const auto raised = *run.gateStart + gateRise;
    if (!run.goalBeforeLoad || !atLocation(run.gateBeforeLoad, raised))
        errors.push_back(std::format("before F9 the ball had {}reached '{}' and '{}' was {}raised", run.goalBeforeLoad ? "" : "not ", goalName, gateName,
            atLocation(run.gateBeforeLoad, raised) ? "" : "not "));
    if (run.soundsBeforeLoad != 3)
        errors.push_back(std::format("{} sounds started before F9, expected 3: the music, the Ambient Hum on begin and the character's first push", run.soundsBeforeLoad));

    // The restored world
    if (!run.restoredSteps)
    {
        errors.push_back("F9 restored no world");
        return errors;
    }
    if (!atLocation(run.gateAfterLoad, *run.gateStart))
        errors.push_back(std::format("the restored '{}' is not back at its start", gateName));
    if (!run.restoredDistance)
        errors.push_back(std::format("the restored '{}' was not compared {} steps after the save", ballName, restoreCompareSteps));
    else if (*run.restoredDistance > restoreTolerance)
        errors.push_back(std::format("{} steps after the save the restored '{}' lies {:.4f} m from the saved run's, more than {} m", restoreCompareSteps, ballName,
            *run.restoredDistance, restoreTolerance));
    if (!run.goalAfterLoad)
        errors.push_back(std::format("the restored '{}' never reached '{}'", ballName, goalName));
    if (!atLocation(run.gateEnd, raised))
        errors.push_back(std::format("after the restored ball reached '{}' '{}' is not raised once", goalName, gateName));
    if (!run.musicAfterLoad || !run.musicAtEnd)
        errors.push_back(std::format("the music did not play on {}", run.musicAfterLoad ? "until the run's end" : "through the load"));
    // The load sets the world up anew: the hum plays again, the character's ContactSound doesn't. The music never stopped
    if (run.sounds.started != run.soundsBeforeLoad + 1)
        errors.push_back(std::format("{} sounds started after F9, expected 1: the Ambient Hum again", run.sounds.started - run.soundsBeforeLoad));
    return errors;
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

// The file beside 'path' for the pause menu's frame: <name>-menu.png
auto menuPath(const std::string& path) -> std::string
{
    const std::filesystem::path file{ path };
    return (file.parent_path() / std::format("{}-menu{}", file.stem().string(), file.extension().string())).generic_string();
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

// --screenshot and --compare for the frame the last run's pause menu shows in: saved and compared beside the last
// frame's files, under the same tolerance. Fails on a run that read no frame.
auto checkMenuFrame(const Options& options, const GameplayRun& run) -> bool
{
    if (run.menuFrame.size() != std::size_t{ gameplayExtent.x } * gameplayExtent.y * 4)
    {
        std::println("Gameplay menu frame check failed: the run read no frame of '{}' at {}x{}", pauseName, gameplayExtent.x, gameplayExtent.y);
        return false;
    }
    bool passed{ true };
    if (!options.screenshot.empty())
    {
        if (auto saved = savePng(menuPath(options.screenshot), run.menuFrame, gameplayExtent); !saved)
        {
            std::println("Gameplay menu frame check failed: {}", saved.error());
            passed = false;
        }
    }
    if (!options.compare.empty())
    {
        auto menuOptions = options;
        menuOptions.compare = menuPath(options.compare);
        if (!options.screenshot.empty())
            menuOptions.screenshot = menuPath(options.screenshot);
        if (auto matched = compareToReference(menuOptions, run.menuFrame, gameplayExtent); !matched)
        {
            std::println("Gameplay menu frame check failed: {}", matched.error());
            passed = false;
        }
        else
            std::println("Gameplay menu frame verified: the frame '{}' shows in matches '{}'", pauseName, menuOptions.compare);
    }
    return passed;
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
        const bool last = rate == gameplayRates.back();
        runs.push_back(runOnce(rate, last ? frameFile : std::filesystem::path{}, last && !frameFile.empty()));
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
    if (!frameFile.empty() && !checkMenuFrame(options, runs.back()))
        exitCode = exitFailure;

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

    // Quick save and quick load, through the keys and the QuickSave script
    const auto saveLoad = runSaveLoad();
    const auto errors = checkSaveLoad(saveLoad);
    for (const auto& message : errors)
        std::println("Gameplay save and load check failed: {}", message);
    if (!errors.empty())
        exitCode = exitFailure;
    else
        std::println("Gameplay save and load verified at 1/{} s: F5 saved and F9 restored the world at step {}, the gate went back down, "
                     "{} steps after the save the ball lay {:.5f} m from the saved run's, it reached the goal zone again and raised the "
                     "gate once, the music played on and only the ambient hum started again",
            saveLoadRate, *saveLoad.restoredSteps, restoreCompareSteps, *saveLoad.restoredDistance);

    // The pause menu through the platform keys alone, as a player's input reaches the canvases
    const auto menuKeys = runMenuKeys();
    for (const auto& message : menuKeys.errors)
        std::println("Gameplay menu keys check failed: {}", message);
    if (!menuKeys.errors.empty())
        exitCode = exitFailure;
    else
        std::println("Gameplay menu keys verified at 1/{} s: Escape paused the game and showed the menu, Tab moved the focus to Resume, "
                     "the CheckBox and the Slider, Space hid the HUD's hint, Left twice set the time scale to {}, and Escape on the menu "
                     "resumed the game at it without the Pause action seeing it",
            menuKeysRate, menuKeysScale);
    return exitCode;
}
}
