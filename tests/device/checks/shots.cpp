module aegis.test;

import std;
import aegis.engine;
import aegis.math;
import aegis.particles;
import aegis.physics;
import aegis.platform;
import aegis.world;

namespace aegis::test
{
namespace
{
// Frames from a press to what it spawned: the press is applied before an update, whose end asks for the spawns, and the
// next update makes them
constexpr std::uint32_t spawnFrames{ 2 };
// The frame rate of the run, a divisor of the world's 60 fixed steps per second: each frame runs two
constexpr int shotsRate{ 30 };
// The frames Fire is pressed in. The first ten shots follow each other: the moving target, which starts in the line of fire
// and swings out of it and back within 2 s, takes the first and the last, the wall behind it the others.
constexpr std::array firstShots{ 3u, 9u, 15u, 21u, 27u, 33u, 39u, 45u, 51u, 57u };
// By then every impact of them is gone (its Expire destroys it 8 s after the shot)
constexpr std::uint32_t recoveredFrame{ 320 };
// The others are for the picture: three as the target passes the line of fire on its way out and back, so their marks lie
// side by side on it, and one at the wall while it is farthest to the left.
constexpr std::array pictureShots{ 363u, 420u, 423u, 449u };
// The run ends with the last shot's flash, tracer and sparks in the frame
constexpr std::uint32_t shotsFrames{ pictureShots.back() + spawnFrames };
// The frame before the first press, whose entities the world must be back to: its scripts and emitters have run once
constexpr std::uint32_t baselineFrame{ 2 };
// Frames after an impact by which its sparks must have died: they live for up to 0.525 s
constexpr std::uint32_t sparksDoneFrames{ 30 };
// Frames the muzzle flash shows for, at most: 0.05 s
constexpr std::uint32_t flashFrames{ 3 };

// How far a mark may drift on what it lies on, and a tracer's end from where it belongs, in meters: rounding
constexpr float markTolerance{ 1e-3f };
// How far a new mark on the moving target may lie from the line of fire: how far the target moves in a frame, about 5 cm,
// and rounding
constexpr float aimTolerance{ 0.06f };
// How far a mark on the moving target must have moved with it
constexpr float carriedDistance{ 0.5f };

// The scene's entities the check reads, and the roots of the prefabs a shot spawns, by name
constexpr std::string_view weaponName{ "Weapon" };
constexpr std::string_view flashName{ "Muzzle Flash" };
constexpr std::string_view movingTargetName{ "Moving Target" };
constexpr std::string_view backWallName{ "Back Wall" };
constexpr std::string_view impactName{ "Impact" };
constexpr std::string_view tracerName{ "Tracer" };
constexpr std::string_view markName{ "Bullet Hole" };
constexpr std::string_view sparksName{ "Sparks" };

struct ShotsRun
{
    bool skipped{ false };       // --gpu-driven without mesh shaders
    std::uint32_t onTarget{ 0 }; // Impacts on the moving target
    std::uint32_t onWall{ 0 };
    float carried{ 0.0f }; // The farthest a mark moved with the target
    bool finished{ false };
    std::vector<std::string> errors;
};

auto text(const math::Float3& v) -> std::string
{
    return std::format("({:.4f}, {:.4f}, {:.4f})", v.x, v.y, v.z);
}

// 'point' in the space of 'transform'
auto inSpaceOf(const GlobalTransform& transform, const math::Float3& point) -> math::Float3
{
    return math::Float3{ math::inverse(transform.matrix) * math::Float4{ point, 1.0f } };
}

// Whether 'a' and 'b' are at most 'tolerance' apart; false for a value that is not finite
auto near(const math::Float3& a, const math::Float3& b, float tolerance) -> bool
{
    return math::length(a - b) <= tolerance;
}

// Fires the weapon of the firing range through the engine's headless input and follows what each shot leaves (see runShots).
class ShotsShell final : public Shell
{
public:
    ShotsShell(ShotsRun& run, bool gpuDriven) :
        m_run{ run },
        m_gpuDriven{ gpuDriven }
    {
    }

    auto onStartup(Engine& engine, ShellReply& /*first*/) -> std::expected<void, EngineError> override
    {
        if (m_gpuDriven && !engine.useGpuDrivenRendering())
        {
            m_run.skipped = true;
            return std::unexpected{ EngineError{ .code = EngineErrorCode::InvalidArguments, .message = std::string{ skipMeshShaders } } };
        }
        m_input = engine.headlessInput();
        if (!m_input)
            return std::unexpected{ EngineError{ .code = EngineErrorCode::InvalidArguments, .message = "--shots needs the headless input" } };
        m_engine = &engine;
        return {};
    }

    void onFrame(FrameContext& frame) override
    {
        auto& registry = frame.world.registry();
        if (m_frame == 0)
            find(registry);
        else
            watch(registry);

        m_input->beginFrame();
        if (isShot(m_frame))
            fire(platform::KeyAction::Press);
        else if (m_frame > 0 && isShot(m_frame - 1))
            fire(platform::KeyAction::Release);

        frame.update(frame.world, world::UpdateMode::Play);
        // The first shot's spawn requests what its prefabs name, which would show whenever the jobs are done: in one frame or
        // another from run to run
        if (m_frame > 0 && isShot(m_frame - 1))
            frame.engine.waitForAssets();
        ++m_frame;
    }

    void onShutdown() override
    {
        if (m_frame != shotsFrames || !m_engine)
            return;
        watch(m_engine->world().registry());
        m_run.finished = true;
    }

private:
    // An impact, followed from the frame it appeared in
    struct Impact
    {
        StableId id;
        world::Entity mark;
        world::Entity sparks;
        std::uint32_t frame; // It appeared in
        bool onTarget;
        math::Float3 place; // Its mark's location: in the moving target's space on it, else in the world
        math::Float3 start; // ... and in the world
    };

    static auto isShot(std::uint32_t frame) -> bool { return std::ranges::contains(firstShots, frame) || std::ranges::contains(pictureShots, frame); }

    // Every second shot with the mouse, the others with the key: the action has both
    void fire(platform::KeyAction action)
    {
        if (m_presses % 2 == 0)
            m_input->apply(platform::MouseButtonEvent{ .button = platform::MouseButton::Left, .action = action });
        else
            m_input->apply(platform::KeyEvent{ .key = platform::Key::F, .action = action });
        if (action == platform::KeyAction::Release)
            ++m_presses;
    }

    void error(std::string message) { m_run.errors.push_back(std::format("frame {}: {}", m_frame, std::move(message))); }

    void find(world::Registry& registry)
    {
        m_flash = findByName(registry, flashName);
        m_target = findByName(registry, movingTargetName);
        const auto wall = findByName(registry, backWallName);
        if (!findByName(registry, weaponName) || !m_flash || !registry.has<Billboard>(m_flash) || !m_target || !wall ||
            !registry.has<physics::Collider>(m_target) || !registry.has<physics::Collider>(wall))
        {
            error(std::format("the scene lacks its '{}', '{}', '{}' or '{}'", weaponName, flashName, movingTargetName, backWallName));
            m_target = {};
            return;
        }
        // Both are box colliders that face the camera, which looks along +Y
        const auto front = [&registry](world::Entity entity) {
            const auto* box = std::get_if<physics::BoxShape>(&registry.get<physics::Collider>(entity).shape);
            return box ? -box->halfExtents.y : 0.0f;
        };
        m_targetFront = front(m_target);
        const auto& transform = registry.get<Transform>(wall);
        m_wallFront = transform.location.y + front(wall) * transform.scale.y;
    }

    // The entity called 'name' at or below 'root', or a null Entity
    static auto findBelow(const world::Registry& registry, world::Entity root, std::string_view name) -> world::Entity
    {
        for (const auto entity : registry.subtree(root))
        {
            if (registry.get<Name>(entity).name == name)
                return entity;
        }
        return {};
    }

    // What the last update left
    void watch(world::Registry& registry)
    {
        if (!m_target)
            return;
        if (m_frame == baselineFrame)
            m_baseline = registry.entityCount();
        meetShots(registry);
        for (const auto& impact : m_impacts)
            follow(registry, impact);

        // The flash shows in the frame of the shot and is out a moment later
        const float flash = registry.get<Billboard>(m_flash).color.w;
        if (m_frame > 0 && isShot(m_frame - 1) && flash != 1.0f)
            error(std::format("the '{}' has the alpha {} right after a shot", flashName, flash));
        if (m_frame > flashFrames && std::ranges::none_of(std::views::iota(m_frame - flashFrames, m_frame), isShot) && flash != 0.0f)
            error(std::format("the '{}' has the alpha {} long after the last shot", flashName, flash));

        if (m_frame == recoveredFrame)
        {
            if (registry.entityCount() != m_baseline)
                error(std::format("the world has {} entities after ten shots and a wait, and had {} before them", registry.entityCount(), m_baseline));
            m_impacts.clear();
        }
    }

    // The impacts and tracers that appeared: one of each for every press so far
    void meetShots(world::Registry& registry)
    {
        const auto isNew = [&](world::Entity entity) { return m_seen.insert(registry.get<StableId>(entity).value).second; };
        std::vector<world::Entity> impacts;
        std::vector<world::Entity> tracers;
        for (auto&& [id, name] : registry.view<Name>().each())
        {
            const world::Entity entity{ id };
            if (name.name == impactName && isNew(entity))
                impacts.push_back(entity);
            else if (name.name == tracerName && registry.has<Billboard>(entity) && isNew(entity))
                tracers.push_back(entity);
        }
        const std::size_t due = m_frame >= spawnFrames && isShot(m_frame - spawnFrames) ? 1 : 0;
        if (impacts.size() != due || tracers.size() != due)
        {
            error(std::format("{} impacts and {} tracers appeared, expected {} of each", impacts.size(), tracers.size(), due));
            return;
        }
        if (due == 0)
            return;
        meetImpact(registry, impacts.front());
        checkTracer(registry, tracers.front());
    }

    void meetImpact(world::Registry& registry, world::Entity root)
    {
        const auto mark = findBelow(registry, root, markName);
        const auto sparks = findBelow(registry, root, sparksName);
        if (!mark || !registry.has<Decal>(mark) || !sparks)
        {
            error(std::format("the impact lacks its '{}' or its '{}'", markName, sparksName));
            return;
        }
        const bool onTarget = registry.isInSubtree(root, m_target);
        const auto& placed = registry.get<GlobalTransform>(mark);
        const auto location = placed.location();
        const Impact impact{
            .id = registry.get<StableId>(root),
            .mark = mark,
            .sparks = sparks,
            .frame = m_frame,
            .onTarget = onTarget,
            .place = onTarget ? inSpaceOf(registry.get<GlobalTransform>(m_target), location) : location,
            .start = location,
        };
        ++(onTarget ? m_run.onTarget : m_run.onWall);

        // On the front of what it hit, where the camera looks, projecting into it
        const auto eye = registry.get<GlobalTransform>(registry.first<MainCamera>()).location();
        const math::Float3 aimed{ eye.x, onTarget ? registry.get<GlobalTransform>(m_target).location().y + m_targetFront : m_wallFront, eye.z };
        if (!near(location, aimed, onTarget ? aimTolerance : markTolerance) || std::abs(location.y - aimed.y) > markTolerance)
            error(std::format("the mark lies at {}, not at {}", text(location), text(aimed)));
        if (!near(placed.forward(), math::world::forward<float>, markTolerance))
            error(std::format("the mark projects along {}, not into the surface", text(placed.forward())));
        if (!particles::isAlive(registry, sparks))
            error("the sparks of a new impact are not alive");
        const auto order = registry.get<Decal>(mark).order;
        if (order <= m_lastOrder)
            error(std::format("the mark's order is {}, not above the last one's {}", order, m_lastOrder));
        m_lastOrder = order;
        m_impacts.push_back(impact);
    }

    // The tracer runs from the muzzle, where it is drawn, to the impact that came with it
    void checkTracer(world::Registry& registry, world::Entity tracer)
    {
        if (m_impacts.empty())
            return;
        const auto& placed = registry.get<GlobalTransform>(tracer);
        const auto half = math::Float3{ placed.matrix.column(1) } * (registry.get<Billboard>(tracer).size.y * 0.5f);
        const auto muzzle = viewModelTransform(registry, m_flash).location();
        const auto& impact = m_impacts.back();
        if (!near(placed.location() - half, muzzle, markTolerance))
            error(std::format("the tracer starts at {}, not at the drawn muzzle {}", text(placed.location() - half), text(muzzle)));
        if (!near(placed.location() + half, impact.start, impact.onTarget ? aimTolerance : markTolerance))
            error(std::format("the tracer ends at {}, not at the mark {}", text(placed.location() + half), text(impact.start)));
    }

    // The mark keeps its place on what it lies on, and the sparks die
    void follow(world::Registry& registry, const Impact& impact)
    {
        if (!registry.find(impact.id))
            return; // Its time is over
        const auto location = registry.get<GlobalTransform>(impact.mark).location();
        const auto place = impact.onTarget ? inSpaceOf(registry.get<GlobalTransform>(m_target), location) : location;
        if (!near(place, impact.place, markTolerance))
            error(std::format("the mark of frame {} on the {} went from {} to {}", impact.frame, impact.onTarget ? "moving target" : "wall", text(impact.place), text(place)));
        if (impact.onTarget)
            m_run.carried = std::max(m_run.carried, math::length(location - impact.start));
        if (m_frame == impact.frame + sparksDoneFrames && particles::isAlive(registry, impact.sparks))
            error(std::format("the sparks of frame {} are still alive {} frames later", impact.frame, sparksDoneFrames));
    }

    ShotsRun& m_run;
    bool m_gpuDriven;
    Engine* m_engine{ nullptr };
    platform::InputState* m_input{ nullptr };
    std::uint32_t m_frame{ 0 };
    std::uint32_t m_presses{ 0 };
    world::Entity m_flash;
    world::Entity m_target;
    float m_targetFront{ 0.0f }; // The front face's Y in the target's space
    float m_wallFront{ 0.0f };   // ... and the wall's in the world
    std::size_t m_baseline{ 0 };
    std::int32_t m_lastOrder{ 0 };
    std::vector<Impact> m_impacts;
    std::set<std::uint64_t> m_seen; // The impacts and tracers met so far
};
}

auto runShots(const Options& options) -> int
{
    // The run saves its last frame: to --screenshot, or for --compare to a file of its own.
    std::filesystem::path frameFile{ options.screenshot };
    if (frameFile.empty() && !options.compare.empty())
        frameFile = std::filesystem::temp_directory_path() / std::format("aegis-test-shots-{:016x}.png", std::random_device{}() * 0x100000001ull);

    ShotsRun run;
    playExamplesScene({ .scene = shotsSceneFile, .extent = shotsExtent, .rate = shotsRate, .frames = shotsFrames, .screenshot = frameFile, .gpuDriven = options.gpuDriven }, [&](Engine&) { return std::make_unique<ShotsShell>(run, options.gpuDriven); }, run.errors);
    if (run.skipped)
    {
        std::println("{}", skipMeshShaders);
        return skipExitCode;
    }
    if (!run.finished)
        run.errors.push_back("the run ended early");
    else
    {
        // The target takes the first and the last of the ten shots and all but the last of the others
        constexpr std::uint32_t expectedOnTarget{ 5 };
        constexpr auto expectedOnWall = static_cast<std::uint32_t>(firstShots.size() + pictureShots.size()) - expectedOnTarget;
        if (run.onTarget != expectedOnTarget || run.onWall != expectedOnWall)
            run.errors.push_back(std::format("{} shots hit the moving target and {} the wall, not {} and {}", run.onTarget, run.onWall, expectedOnTarget, expectedOnWall));
        if (run.carried < carriedDistance)
            run.errors.push_back(std::format("no mark moved more than {:.3f} m with the moving target", run.carried));
    }
    for (const auto& message : run.errors)
        std::println("Shots check failed: {}", message);

    int exitCode{ run.errors.empty() ? exitSuccess : exitFailure };
    if (exitCode == exitSuccess)
        std::println("Shots verified: each press left one impact and one tracer from the drawn muzzle, {} marks moved with the target (up to {:.2f} m) and {} stayed "
                     "on the wall, the sparks died, and after ten shots and a wait the world had as many entities as before",
            run.onTarget, run.carried, run.onWall);

    if (!options.compare.empty() && run.finished)
    {
        if (auto matched = compareFrame(options, frameFile, shotsExtent); !matched)
        {
            std::println("Shots frame check failed: {}", matched.error());
            exitCode = exitFailure;
        }
        else
            std::println("Shots frame verified: the last frame matches '{}'", options.compare);
    }
    if (!options.compare.empty() && options.screenshot.empty())
    {
        std::error_code ignored;
        std::filesystem::remove(frameFile, ignored);
    }
    return exitCode;
}
}
