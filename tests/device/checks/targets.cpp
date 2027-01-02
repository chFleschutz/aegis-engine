module aegis.test;

import std;
import aegis.engine;
import aegis.math;
import aegis.physics;
import aegis.platform;
import aegis.reflect;
import aegis.rhi;
import aegis.scripting;
import aegis.world;
import test_support;

namespace aegis::test
{
namespace
{
// The frame rates the scene is played at, and the one whose frames are read, which the runs with a save game and without
// the target are played at too
constexpr std::array targetRates{ 30, 60, 144 };
constexpr int pictureRate{ 60 };

constexpr double tick{ 1.0 / 6.0 }; // The times are multiples of it (TimedInput): 10 fixed steps
// When Fire goes down: three hits, which take the target down, each after the flash of the one before
constexpr std::array shotTimes{ 3 * tick, 5 * tick, 7 * tick };
// The fixed steps after the last hit at which the target's place is read while it is down. By then the shots' tracer, sparks
// and debug lines are over, and it is still down.
constexpr std::uint64_t downSteps{ 80 };
// How long the check has the target down, in place of the scene's 2 s, and the fixed steps that are. An odd number of them:
// a target that waited in frames would come back in another one at 30 frames per second.
constexpr std::string_view downSeconds{ "2.25" };
constexpr std::uint64_t expectedDownSteps{ 135 };
// The fixed steps after its return that its swing is compared over, and the last step a run has to reach for them
constexpr std::uint64_t swingSteps{ 60 };
constexpr std::uint64_t lastStep{ 275 };
// The fixed steps the run without the target plays before its frame is read: enough for the camera and the lights to settle
constexpr std::uint64_t withoutTargetSteps{ 30 };
// The steps at which the run with a save game presses F5 and F9: both while the target is down, and both while it swings.
// Each is pressed in the first frame at or past its step, and the load sets the steps back to the save's.
struct QuickKey
{
    std::uint64_t step;
    platform::Key key;
};
constexpr std::array quickKeys{
    QuickKey{ 110, platform::Key::F5 },
    QuickKey{ 140, platform::Key::F9 },
    QuickKey{ 230, platform::Key::F5 },
    QuickKey{ 250, platform::Key::F9 },
};
// The frames a run may take beyond those of its steps: a save or a load runs at the safe point after the frame that asked
constexpr std::uint32_t spareFrames{ 10 };

// How far the target's place may lie from that in another run, in meters: rounding
constexpr float placeTolerance{ 1e-4f };
// How far the target must have swung in the steps compared, in meters
constexpr float swungDistance{ 0.3f };
// Of 255: how much brighter a hit makes the target at least, how much a pixel may differ that must not change, and how much
// the target and its shadow must change theirs for the comparison without them to mean something
constexpr int flashGain{ 40 };
constexpr int sameTolerance{ 2 };
constexpr int visibleGap{ 20 };

// The scene's entities the check reads, by name, the script of its targets and the one a target adds to itself
constexpr std::string_view targetName{ "Target" };
constexpr std::string_view neighbourName{ "Neighbour" };
constexpr std::string_view lampName{ "Lamp" };
constexpr std::string_view backWallName{ "Back Wall" };
constexpr std::string_view targetScript{ "Target" };
constexpr std::string_view swingScript{ "Oscillator" };

using Pixel = std::array<int, 3>; // Red, green and blue, of 255

// What is read from one frame
struct Pixels
{
    Pixel target{}; // In the middle of the target
    Pixel neighbour{};
    Pixel shadow{}; // In the middle of the target's shadow on the wall
};

// Where the target was after a fixed step, counted from the one it came back in
struct Place
{
    std::uint64_t step;
    math::Float3 location;
};

enum class Play
{
    Shots,
    SaveGame,     // The shots, and the keys of 'quickKeys'
    WithoutTarget // No shots either
};

// What one run found, read once its engine is gone
struct TargetsRun
{
    std::string name;
    bool skipped{ false };             // --gpu-driven without mesh shaders
    std::optional<std::uint64_t> down; // The fixed step of the hit that took the target down (Time::steps)
    std::optional<std::uint64_t> back; // ... and the one it came back in
    std::vector<Place> places;         // From its return on; twice where a loaded world played them again
    std::size_t loads{ 0 };            // The save games loaded
    std::size_t loadsWhileDown{ 0 };   // Those whose world has the target down
    std::optional<Pixels> before;      // The frame before the first shot
    std::optional<Pixels> flash;       // The frame after its hit
    std::optional<Pixels> gone;        // While the target is down
    bool finished{ false };
    std::vector<std::string> errors;
};

auto text(const Pixel& pixel) -> std::string
{
    return std::format("({}, {}, {})", pixel[0], pixel[1], pixel[2]);
}

// The largest difference of a channel
auto difference(const Pixel& a, const Pixel& b) -> int
{
    return std::ranges::max(std::views::zip_transform([](int x, int y) { return std::abs(x - y); }, a, b));
}

auto brightness(const Pixel& pixel) -> int
{
    return (pixel[0] + pixel[1] + pixel[2]) / 3;
}

// Notes the steps in which the target goes and comes back, and where it is after each from then on. In every fixed step, as
// a frame can run several. It ends with its world: each loaded one gets a new one.
class TargetWatch final : public world::System
{
public:
    TargetWatch(TargetsRun& run, world::Entity target) :
        m_run{ run },
        m_target{ target }
    {
    }

    // After the scripts, one of which shoots in its onUpdate
    [[nodiscard]] auto phase() const -> world::Phase override { return world::Phase::PostUpdate; }

    void onUpdate(world::Registry& registry, float /*deltaSeconds*/) override
    {
        if (!m_run.down && Entity{ registry, m_target }.hidden())
            m_run.down = registry.time().steps;
    }

    // Added after the engine's systems, so it runs after the scripts' step
    void onFixedUpdate(world::Registry& registry, float /*stepSeconds*/) override
    {
        const Entity target{ registry, m_target };
        if (!m_run.down || target.hidden())
            return;
        const auto step = registry.time().steps;
        if (!m_run.back)
        {
            m_run.back = step;
            if (target.has<Tint>())
                m_run.errors.push_back("the target still glows when it comes back");
        }
        m_run.places.push_back({ .step = step - *m_run.back, .location = target.get<Transform>().location });
    }

private:
    TargetsRun& m_run;
    world::Entity m_target;
};

// Shoots at the target through the engine's headless input and watches it (see runTargets).
class TargetsShell final : public Shell
{
public:
    TargetsShell(TargetsRun& run, Play play, const Options& options, bool readsPixels) :
        m_run{ run },
        m_play{ play },
        m_options{ options },
        m_readsPixels{ readsPixels }
    {
    }

    auto onStartup(Engine& engine, ShellReply& /*first*/) -> std::expected<void, EngineError> override
    {
        if (m_options.gpuDriven && !engine.useGpuDrivenRendering())
        {
            m_run.skipped = true;
            return std::unexpected{ EngineError{ .code = EngineErrorCode::InvalidArguments, .message = std::string{ skipMeshShaders } } };
        }
        m_input = engine.headlessInput();
        if (!m_input)
            return std::unexpected{ EngineError{ .code = EngineErrorCode::InvalidArguments, .message = "--targets needs the headless input" } };
        return {};
    }

    void onFrame(FrameContext& frame) override
    {
        auto& registry = frame.world.registry();
        const auto steps = registry.time().steps;
        if (m_frame == 0)
        {
            // Its history would blend a frame right after a change with those before
            if (auto disabled = disableTemporalAa(frame.frameGraph); !disabled)
                error(disabled.error());
        }
        if (!registry.context<TargetWatch>()) // The first frame, or the first one of a loaded world
            enterWorld(frame);
        if (m_frame == 1 && m_run.errors.empty()) // Else an entity it asks for may be missing
            findPixels(registry);
        if (m_readsPixels)
            readPixels(frame, steps);

        m_input->beginFrame();
        release();
        if (shotIsDue(registry))
        {
            press(platform::Key::F);
            if (m_nextShot++ == 0)
                m_firstShot = m_frame;
        }
        else if (m_play == Play::SaveGame && m_nextQuick < quickKeys.size() && steps >= quickKeys[m_nextQuick].step)
            press(quickKeys[m_nextQuick++].key);

        frame.update(frame.world, world::UpdateMode::Play);
        // The first shot's spawn requests what its prefabs name, which would show whenever the jobs are done
        if (m_firstShot == m_frame)
            frame.engine.waitForAssets();
        ++m_frame;
        m_run.finished = m_run.finished || registry.time().steps >= (m_play == Play::WithoutTarget ? withoutTargetSteps : lastStep);
    }

private:
    void error(std::string message)
    {
        if (m_run.errors.size() < 10)
            m_run.errors.push_back(std::format("frame {}: {}", m_frame, std::move(message)));
    }

    void press(platform::Key key)
    {
        m_input->apply(platform::KeyEvent{ .key = key, .action = platform::KeyAction::Press });
        m_pressed = key;
    }

    // What the frame before pressed
    void release()
    {
        if (const auto key = std::exchange(m_pressed, std::nullopt))
            m_input->apply(platform::KeyEvent{ .key = *key, .action = platform::KeyAction::Release });
    }

    // A world the run hasn't seen: the scene's own, then the one of each save game loaded
    void enterWorld(FrameContext& frame)
    {
        auto& world = frame.world;
        auto& registry = world.registry();
        const auto target = findByName(registry, targetName);
        if (!target || !registry.has<physics::Collider>(target) || !findByName(registry, neighbourName) || !findByName(registry, lampName) || !findByName(registry, backWallName))
        {
            error(std::format("the world lacks its '{}' with a Collider, '{}', '{}' or '{}'", targetName, neighbourName, lampName, backWallName));
            world.addSystem<TargetWatch>(m_run, world::Entity{});
            return;
        }
        if (m_frame == 0)
            setDownSeconds(frame.types, registry, target); // A save game keeps it
        else
        {
            ++m_run.loads;
            m_run.loadsWhileDown += Entity{ registry, target }.hidden() ? 1 : 0;
        }
        // It gets the Oscillator with its first return, and only once
        const auto expected = m_run.back ? 1 : 0;
        const auto* scripts = Entity{ registry, target }.tryGet<scripting::Scripts>();
        const auto swings = scripts ? std::ranges::count(scripts->entries, swingScript, &scripting::ScriptEntry::name) : 0;
        if (swings != expected)
            error(std::format("the target has {} {} scripts in {}, not {}", swings, swingScript, m_frame == 0 ? "the scene" : "the loaded world", expected));

        world.addSystem<TargetWatch>(m_run, target);
        if (m_play == Play::WithoutTarget)
            m_removes = target;
    }

    void setDownSeconds(const reflect::TypeRegistry& types, world::Registry& registry, world::Entity target)
    {
        if (!registry.has<scripting::Scripts>(target))
            return error("the target has no scripts");
        auto& scripts = registry.get<scripting::Scripts>(target).entries;
        const auto script = std::ranges::find(scripts, targetScript, &scripting::ScriptEntry::name);
        const auto* type = types.find(targetScript);
        if (script == scripts.end() || !type)
            return error(std::format("the target has no {} script", targetScript));
        if (auto set = type->setText(script->object, "downSeconds", downSeconds); !set)
            error(reflect::describe(set.error()));
    }

    // Where the middle of the two targets and of the target's shadow are in the frame: the camera and, until its first
    // return, the target stand still. Then the run without the target removes it.
    void findPixels(world::Registry& registry)
    {
        const auto placeOf = [&](std::string_view name) { return registry.get<GlobalTransform>(findByName(registry, name)).location(); };
        const auto target = placeOf(targetName);
        const auto lamp = placeOf(lampName);
        const auto wall = findByName(registry, backWallName);
        // The camera looks along +Y at the wall's front
        const float wallFront = registry.get<Transform>(wall).location.y - registry.get<Transform>(wall).scale.y;
        const auto shadow = lamp + (target - lamp) * ((wallFront - lamp.y) / (target.y - lamp.y));

        const auto& camera = registry.get<CameraMatrices>(registry.first<MainCamera>());
        const auto texelOf = [&](const math::Float3& point) {
            const auto clip = camera.projection * camera.view * math::Float4{ point, 1.0f };
            const auto place = math::Float2{ clip.x, clip.y } / clip.w * 0.5f + math::Float2{ 0.5f };
            if (!(std::min(place.x, place.y) > 0.0f && std::max(place.x, place.y) < 1.0f))
                error("a place to read is not in the frame");
            return static_cast<std::size_t>(math::saturate(place.y) * static_cast<float>(targetsExtent.y - 1)) * targetsExtent.x +
                   static_cast<std::size_t>(math::saturate(place.x) * static_cast<float>(targetsExtent.x - 1));
        };
        m_targetTexel = texelOf(target);
        m_neighbourTexel = texelOf(placeOf(neighbourName));
        m_shadowTexel = texelOf(shadow);
        if (m_removes)
            registry.destroy(m_removes);
    }

    // The frames to read, each of which shows the last update
    void readPixels(FrameContext& frame, std::uint64_t steps)
    {
        if (m_play == Play::WithoutTarget)
        {
            if (!m_run.gone && steps >= withoutTargetSteps) // Nothing moves in it
                m_run.gone = read(frame, false);
        }
        else if (!m_run.before && steps > 0 && shotIsDue(frame.world.registry()))
            m_run.before = read(frame, false);
        else if (m_firstShot && m_frame == *m_firstShot + 1)
            m_run.flash = read(frame, true);
        else if (!m_run.gone && m_run.down && steps >= *m_run.down + downSteps)
            m_run.gone = read(frame, false);
    }

    [[nodiscard]] auto shotIsDue(const world::Registry& registry) const -> bool
    {
        return m_play != Play::WithoutTarget && m_nextShot < shotTimes.size() && registry.time().simulatedSeconds() + timelineEpsilon >= shotTimes[m_nextShot];
    }

    auto read(FrameContext& frame, bool saves) -> std::optional<Pixels>
    {
        const auto pixels = frame.engine.readFrame();
        if (!pixels)
        {
            error(std::format("reading the frame back failed: {}", describe(pixels.error())));
            return std::nullopt;
        }
        if (saves && !m_options.screenshot.empty())
        {
            if (auto saved = savePng(m_options.screenshot, *pixels, targetsExtent); !saved)
                error(saved.error());
        }
        const auto at = [&](std::size_t texel) {
            const auto channel = [&](std::size_t index) { return std::to_integer<int>((*pixels)[texel * 4 + index]); };
            return Pixel{ channel(0), channel(1), channel(2) };
        };
        return Pixels{ .target = at(m_targetTexel), .neighbour = at(m_neighbourTexel), .shadow = at(m_shadowTexel) };
    }

    TargetsRun& m_run;
    Play m_play;
    const Options& m_options;
    bool m_readsPixels;
    platform::InputState* m_input{ nullptr };
    std::uint32_t m_frame{ 0 };               // The updates so far
    std::size_t m_nextShot{ 0 };              // The first of 'shotTimes' not fired yet
    std::size_t m_nextQuick{ 0 };             // ... and of 'quickKeys' not pressed yet
    std::optional<std::uint32_t> m_firstShot; // The frame it was fired in
    std::optional<platform::Key> m_pressed;   // In the frame before
    world::Entity m_removes;                  // The target, in the run without it
    std::size_t m_targetTexel{ 0 };
    std::size_t m_neighbourTexel{ 0 };
    std::size_t m_shadowTexel{ 0 };
};

auto playTargets(const Options& options, std::string name, int rate, Play play) -> TargetsRun
{
    TargetsRun run{ .name = std::move(name) };
    const bool readsPixels = play == Play::WithoutTarget || (play == Play::Shots && rate == pictureRate);
    auto steps = play == Play::WithoutTarget ? withoutTargetSteps : lastStep;
    if (play == Play::SaveGame) // What the loads play again
    {
        for (const auto& [save, load] : std::views::zip(quickKeys | std::views::stride(2), quickKeys | std::views::drop(1) | std::views::stride(2)))
            steps += load.step - save.step;
    }
    const auto frames = static_cast<std::uint32_t>(steps * static_cast<std::uint64_t>(rate) / 60) + spareFrames;

    const test_support::TempFolder saves{ "aegis-test-targets" };
    playExamplesScene(
        {
            .scene = targetsSceneFile,
            .extent = readsPixels ? targetsExtent : targetsSmallExtent,
            .rate = rate,
            .frames = frames,
            .saveFolder = saves.path(),
            .gpuDriven = options.gpuDriven,
        },
        [&](Engine&) { return std::make_unique<TargetsShell>(run, play, options, readsPixels); }, run.errors);
    if (!run.finished && run.errors.empty())
        run.errors.push_back("the run ended early");
    return run;
}

// What a run that shoots must have done by itself
void checkRun(TargetsRun& run, Play play)
{
    if (!run.errors.empty())
        return;
    if (!run.down)
        run.errors.push_back("the shots did not take the target down");
    else if (!run.back)
        run.errors.push_back(std::format("the target went down in step {} and did not come back by step {}", *run.down, lastStep));
    else if (const auto downFor = *run.back - *run.down; downFor != expectedDownSteps)
        run.errors.push_back(std::format("the target came back {} steps after the hit, not {}", downFor, expectedDownSteps));
    if (play == Play::SaveGame && (run.loads != 2 || run.loadsWhileDown != 1))
        run.errors.push_back(std::format("{} save games were loaded, {} of them with the target down, not 2 and 1", run.loads, run.loadsWhileDown));
}

// 'run' against 'first': as many steps after its return the target is in the same place
void compareRuns(const TargetsRun& first, TargetsRun& run)
{
    if (!first.back || !run.back)
        return; // checkRun said so
    std::map<std::uint64_t, math::Float3> expected;
    for (const auto& place : first.places)
        expected.insert({ place.step, place.location });
    std::set<std::uint64_t> compared;
    for (const auto& place : run.places)
    {
        if (place.step > swingSteps || !expected.contains(place.step))
            continue;
        compared.insert(place.step);
        if (const float off = math::length(place.location - expected.at(place.step)); !(off <= placeTolerance))
        {
            run.errors.push_back(std::format("{} steps after its return the target is {:.4f} m from where it is {}", place.step, off, first.name));
            return;
        }
    }
    if (compared.size() != swingSteps + 1)
        run.errors.push_back(std::format("the target's place was compared in {} steps after its return, not in {}", compared.size(), swingSteps + 1));
}

// How far the target went from where it came back, in the steps compared
auto swung(const TargetsRun& run) -> float
{
    float farthest{ 0.0f };
    for (const auto& place : run.places)
    {
        if (place.step <= swingSteps)
            farthest = std::max(farthest, math::length(place.location - run.places.front().location));
    }
    return farthest;
}

// The frames of 'run' against each other and against the one 'without' the target
auto checkPixels(const TargetsRun& run, const TargetsRun& without) -> std::vector<std::string>
{
    if (!run.before || !run.flash || !run.gone || !without.gone)
        return { "a frame to compare was not read" };
    const auto& [before, flash, gone, empty] = std::tie(*run.before, *run.flash, *run.gone, *without.gone);
    std::vector<std::string> errors;
    if (brightness(flash.target) - brightness(before.target) <= flashGain)
        errors.push_back(std::format("the target shows {} before the shot and {} after the hit, not more than {} brighter", text(before.target), text(flash.target), flashGain));
    if (difference(flash.neighbour, before.neighbour) > sameTolerance)
        errors.push_back(std::format("its neighbour went from {} to {} with the hit", text(before.neighbour), text(flash.neighbour)));
    if (difference(gone.target, empty.target) > sameTolerance)
        errors.push_back(std::format("the target's place shows {} while it is down, and {} without it", text(gone.target), text(empty.target)));
    if (difference(gone.shadow, empty.shadow) > sameTolerance)
        errors.push_back(std::format("the shadow's place shows {} while the target is down, and {} without it", text(gone.shadow), text(empty.shadow)));
    // Both comparisons would hold where neither ever showed
    if (difference(before.target, empty.target) < visibleGap || brightness(empty.shadow) - brightness(before.shadow) < visibleGap)
        errors.push_back(std::format("the target and its shadow show as {} and {} before the shots, too close to {} and {} without them",
            text(before.target), text(before.shadow), text(empty.target), text(empty.shadow)));
    return errors;
}
}

auto runTargets(const Options& options) -> int
{
    std::vector<TargetsRun> runs;
    const auto play = [&](std::string name, int rate, Play how) -> bool {
        auto run = playTargets(options, std::move(name), rate, how);
        if (how != Play::WithoutTarget)
            checkRun(run, how);
        runs.push_back(std::move(run));
        return !runs.back().skipped;
    };
    for (const auto rate : targetRates)
    {
        if (!play(std::format("at 1/{} s", rate), rate, Play::Shots))
        {
            std::println("{}", skipMeshShaders);
            return skipExitCode;
        }
    }
    play("with two save games", pictureRate, Play::SaveGame);
    const auto shooting = runs.size();
    play("without the target", pictureRate, Play::WithoutTarget);

    for (std::size_t i = 1; i < shooting; ++i)
        compareRuns(runs.front(), runs[i]);
    const float distance = runs.front().places.empty() ? 0.0f : swung(runs.front());
    if (runs.front().errors.empty() && distance < swungDistance)
        runs.front().errors.push_back(std::format("the target swung only {:.3f} m in {} steps", distance, swingSteps));
    auto& pictured = runs[static_cast<std::size_t>(std::ranges::find(targetRates, pictureRate) - targetRates.begin())];
    if (pictured.errors.empty() && runs.back().errors.empty())
        pictured.errors = checkPixels(pictured, runs.back());

    bool failed{ false };
    for (const auto& run : runs)
    {
        for (const auto& message : run.errors)
        {
            std::println("Targets check failed {}: {}", run.name, message);
            failed = true;
        }
    }
    if (failed)
        return exitFailure;
    std::println("Targets verified: the hit made the target {} brighter, it came back {} steps after the last hit in every run, a loaded one too, and then swung the "
                 "same, {:.2f} m in {} steps; while it was down the frame showed neither it nor its shadow",
        brightness(pictured.flash->target) - brightness(pictured.before->target), expectedDownSteps, distance, swingSteps);
    return exitSuccess;
}
}
