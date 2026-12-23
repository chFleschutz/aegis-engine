module;
#include <cstdio>

module aegis.test;

import std;
import aegis.assets.data;
import aegis.engine;
import aegis.math;
import aegis.reflect;
import aegis.scripting;
import aegis.world;

namespace aegis::test
{
namespace
{
// The scenes the flow goes between: the one the run starts in, and the one it changes to. An entity of each.
constexpr std::string_view firstSceneFile{ testSceneFile };
constexpr std::string_view firstEntityName{ "DamagedHelmet" };
constexpr std::string_view secondSceneFile{ "scenes/tests/normal_tangent_mirror.scene" };
constexpr std::string_view secondEntityName{ "NormalTangentMirrorTest" };
// A scene file that doesn't load here: it has a script of the Examples game, whose types this run doesn't register
constexpr std::string_view brokenSceneFile{ uiSceneFile };
// An ID no asset has
constexpr assets::AssetId unknownScene{ 0xF10F'0000'DEAD'0001 };
// A slot no save game is in
constexpr std::string_view missingSlot{ "aegis-test-flow-missing" };
// The run ends by a quit long before these frames ran out
constexpr std::uint32_t flowFrameLimit{ 600 };

// What ChainScript asks for in its onDestroy
assets::AssetId g_chainScene;

// Asks for a scene change and a quit while its world is emptied: the engine must drop both
struct ChainScript final : scripting::Script
{
    void onDestroy(scripting::ScriptContext& context) override
    {
        ++destroyed;
        context.loadScene(g_chainScene);
        context.quit();
    }

    static inline int destroyed{ 0 };
};
constexpr std::string_view chainScriptName{ "FlowChain" };

// What the flow keeps across its scenes
struct FlowState
{
    std::int32_t level{ 1 };
    assets::AssetRef<assets::StaticMesh> mesh;
};

auto registerFlowTypes(reflect::TypeRegistry& types) -> std::expected<void, reflect::Error>
{
    return scripting::registerScript<ChainScript>(types, chainScriptName)
        .and_then([](auto builder) { return builder.status(); })
        .and_then([&types] { return scripting::registerGameState<FlowState>(types, "FlowState"); })
        .and_then([](auto builder) { return builder.field("level", &FlowState::level).field("mesh", &FlowState::mesh).status(); });
}

// The world setups that ran, and those of them that didn't find the engine's game state in their world
int g_worldSetups{ 0 };
int g_setupsWithoutState{ 0 };

void setUpFlowWorld(GameContext& context, world::World& world)
{
    ++g_worldSetups;
    auto* state = world.registry().context<scripting::GameState>();
    if (state != &context.gameState() || !state->get<FlowState>())
        ++g_setupsWithoutState;
}

auto findByName(world::Registry& registry, std::string_view name) -> world::Entity
{
    for (auto&& [entity, each] : registry.view<Name>().each())
    {
        if (each.name == name)
            return world::Entity{ entity };
    }
    return {};
}

// What scripts of 'world' change scenes and quit through
auto changesOf(world::World& world) -> scripting::SceneChanges&
{
    return *world.registry().context<scripting::SceneChanges>();
}

struct FlowRun
{
    std::vector<std::string> errors;
    bool quitAsked{ false };            // The last step ran
    std::uint32_t framesAfterQuit{ 0 }; // onFrame calls from the frame that handled the quit on: 1
};

// Plays the flow one step per frame, each at the safe point before the worlds update. What a step asks for runs at the
// next frame's safe point, before that step, which finds the world changed; the event about it can be read one step
// later. A case is a function that adds its steps, run in the order the constructor calls them in.
class FlowShell final : public Shell
{
public:
    explicit FlowShell(FlowRun& run) :
        m_run{ run }
    {
        changeScene();
        restartScene();
        refuseScenes();
        changeCreatedWorld();
        keepGameState();
        failToLoad();
        quitGame();
    }

    auto onStartup(Engine& engine, ShellReply& /*first*/) -> std::expected<void, EngineError> override
    {
        for (const auto& [file, id] : { std::pair{ firstSceneFile, &m_first }, std::pair{ secondSceneFile, &m_second }, std::pair{ brokenSceneFile, &m_broken } })
        {
            const auto found = engine.assets().find(file);
            if (!found)
                return std::unexpected{ EngineError{ .code = EngineErrorCode::SceneFailed, .message = std::format("the sample project has no '{}'", file) } };
            *id = *found;
        }
        return {};
    }

    void onFrame(FrameContext& frame) override
    {
        if (m_run.quitAsked)
            ++m_run.framesAfterQuit;
        else if (m_next < m_steps.size() && m_run.errors.empty())
            m_steps[m_next++](frame);
        else
            frame.engine.quit(); // A step failed: the ones after it build on it

        frame.update(frame.world, world::UpdateMode::Play);
        if (m_created)
            frame.update(*m_created, world::UpdateMode::Play);
    }

private:
    using Step = std::function<void(FrameContext& frame)>;

    void step(Step run) { m_steps.push_back(std::move(run)); }

    void check(bool ok, std::string message)
    {
        if (!ok)
            m_run.errors.push_back(std::move(message));
    }

    // The one answer the world's scripts can read since its last update, about 'scene'
    void checkAnswer(world::World& world, assets::AssetId scene, bool ok, std::string_view what)
    {
        const auto answers = world.registry().events().read<scripting::SceneChangeFinished>();
        if (answers.size() != 1)
            return check(false, std::format("{}: {} SceneChangeFinished events, expected 1", what, answers.size()));
        const auto& answer = answers.front();
        check(answer.scene == scene, std::format("{}: the SceneChangeFinished names {}, not {}", what, answer.scene, scene));
        check(answer.ok == ok, std::format("{}: the SceneChangeFinished has ok = {} ('{}')", what, answer.ok, answer.message));
        check(answer.message.empty() == ok, std::format("{}: the SceneChangeFinished's message is '{}'", what, answer.message));
    }

    void checkScene(world::World& world, std::optional<assets::AssetId> scene, std::string_view what)
    {
        const auto held = changesOf(world).scene(world);
        const auto text = [](std::optional<assets::AssetId> id) { return id ? std::format("{}", *id) : std::string{ "none" }; };
        check(held == scene, std::format("{}: the world's scene is {}, not {}", what, text(held), text(scene)));
    }

    // Whether 'world' holds the entities of the first or of the second scene, and only those
    void checkEntities(world::World& world, bool second, std::string_view what)
    {
        const bool hasFirst = static_cast<bool>(findByName(world.registry(), firstEntityName));
        const bool hasSecond = static_cast<bool>(findByName(world.registry(), secondEntityName));
        check(hasFirst != second, std::format("{}: '{}' {}", what, firstEntityName, hasFirst ? "is still there" : "is missing"));
        check(hasSecond == second, std::format("{}: '{}' {}", what, secondEntityName, hasSecond ? "is there" : "is missing"));
    }

    // An entity whose script asks for the first scene and a quit once its world is emptied
    void addChain(world::World& world, const reflect::TypeRegistry& types)
    {
        g_chainScene = m_first;
        ChainScript::destroyed = 0;
        auto& registry = world.registry();
        const auto attached = scripting::attachScript(registry, types, registry.create("Chain"), chainScriptName);
        check(attached.has_value(), std::format("attaching the script '{}' failed", chainScriptName));
    }

    // A scene change to a second scene, which forgets the save game load asked for in the same frame
    void changeScene()
    {
        step([this](FrameContext& frame) {
            checkEntities(frame.world, false, "At the start");
            checkScene(frame.world, m_first, "At the start");
            changesOf(frame.world).requestScene(frame.world, m_second);
            frame.world.registry().context<scripting::SaveGames>()->requestLoad(frame.world, std::string{ missingSlot });
        });
        step([this](FrameContext& frame) {
            checkEntities(frame.world, true, "After the scene change");
            checkScene(frame.world, m_second, "After the scene change");
        });
        step([this](FrameContext& frame) {
            checkAnswer(frame.world, m_second, true, "After the scene change");
            check(frame.world.registry().events().read<scripting::SaveGameFinished>().empty(),
                "a save game load asked for beside a scene change ran in the new scene");
        });
    }

    // A restart: the scene again from its file, dropping what a script asks for while the old one is emptied
    void restartScene()
    {
        step([this](FrameContext& frame) { addChain(frame.world, frame.types); }); // Its onCreate runs in this frame's update
        step([this](FrameContext& frame) {
            auto& registry = frame.world.registry();
            const auto moved = findByName(registry, secondEntityName);
            m_moved = registry.get<StableId>(moved);
            m_location = registry.get<Transform>(moved).location;
            registry.get<Transform>(moved).location.x += 5.0f;
            registry.markStaticDirty(moved);
            frame.world.setTimeScale(0.0f); // As a pause menu leaves it
            const auto scene = changesOf(frame.world).scene(frame.world);
            changesOf(frame.world).requestScene(frame.world, scene.value_or(unknownScene));
        });
        step([this](FrameContext& frame) {
            auto& registry = frame.world.registry();
            const auto moved = registry.find(m_moved);
            if (!moved)
                return check(false, "After the restart: the moved entity is gone");
            check(math::length(registry.get<Transform>(moved).location - m_location) < 1e-5f, "After the restart: the moved entity is not where the file puts it");
            check(frame.world.timeScale() == 1.0f, std::format("After the restart: the time scale is {}", frame.world.timeScale()));
            check(ChainScript::destroyed == 1, std::format("After the restart: {} onDestroy calls, expected 1", ChainScript::destroyed));
            check(!findByName(registry, "Chain"), "After the restart: an entity the file doesn't have is still there");
        });
        // The frame after would run what the script's onDestroy asked for: the first scene, or a quit, which ends the run
        step([this](FrameContext& frame) {
            checkAnswer(frame.world, m_second, true, "After the restart");
            checkEntities(frame.world, true, "The frame after the restart");
            checkScene(frame.world, m_second, "The frame after the restart");
        });
    }

    // An ID without a scene behind it: refused, the world as it was
    void refuseScenes()
    {
        const auto refuse = [this](std::string_view what, assets::AssetId scene) {
            step([this, scene](FrameContext& frame) {
                auto& registry = frame.world.registry();
                registry.get<Transform>(registry.find(m_moved)).location.x += 5.0f; // A reload would undo it
                m_location = registry.get<Transform>(registry.find(m_moved)).location;
                m_entities = registry.entityCount();
                changesOf(frame.world).requestScene(frame.world, scene);
            });
            step([this, what](FrameContext& frame) {
                auto& registry = frame.world.registry();
                const auto moved = registry.find(m_moved);
                check(registry.entityCount() == m_entities && moved && registry.get<Transform>(moved).location == m_location,
                    std::format("{}: the refused change touched the world", what));
                checkScene(frame.world, m_second, what);
            });
            step([this, what, scene](FrameContext& frame) { checkAnswer(frame.world, scene, false, what); });
        };
        refuse("An unknown scene ID", unknownScene);
        refuse("A texture's ID", assets::engine::checker);
    }

    // A world beside the main one changes its own scene, and is destroyed while its script asks for another
    void changeCreatedWorld()
    {
        step([this](FrameContext& frame) {
            m_created = &frame.engine.createWorld();
            checkScene(*m_created, std::nullopt, "A new world");
            changesOf(*m_created).requestScene(*m_created, m_first);
            m_entities = frame.world.registry().entityCount();
        });
        step([this](FrameContext& frame) {
            checkEntities(*m_created, false, "The created world");
            checkScene(*m_created, m_first, "The created world");
            check(frame.world.registry().entityCount() == m_entities, "The main world changed with the created one");
            checkEntities(frame.world, true, "The main world, beside the created one");
            checkScene(frame.world, m_second, "The main world, beside the created one");
            addChain(*m_created, frame.types);
        });
        step([this](FrameContext& frame) {
            checkAnswer(*m_created, m_first, true, "The created world");
            check(frame.world.registry().events().read<scripting::SceneChangeFinished>().empty(), "The main world got the created world's SceneChangeFinished");
            frame.engine.destroyWorld(*std::exchange(m_created, nullptr));
            check(ChainScript::destroyed == 1, std::format("The destroyed world: {} onDestroy calls, expected 1", ChainScript::destroyed));
        });
        // Had the destroyed world's requests stayed, this frame's safe point would have run them on it
        step([this](FrameContext& frame) { checkScene(frame.world, m_second, "The main world, after the created one"); });
    }

    // Game state outlives the scenes and the worlds, with the asset it names, until the next play begins
    void keepGameState()
    {
        const auto stateOf = [](world::World& world) -> FlowState& { return *world.registry().context<scripting::GameState>()->get<FlowState>(); };
        step([this, stateOf](FrameContext& frame) {
            check(g_worldSetups > 0 && g_setupsWithoutState == 0,
                std::format("{} of {} world setups didn't find the game state", g_setupsWithoutState, g_worldSetups));
            check(stateOf(frame.world).level == 1, "The game state doesn't start with its default");
            stateOf(frame.world).level = 2;
            changesOf(frame.world).requestScene(frame.world, m_first);
        });
        step([this, stateOf](FrameContext& frame) {
            checkEntities(frame.world, false, "The scene change with game state");
            check(stateOf(frame.world).level == 2, std::format("After a scene change the game state holds {}, not 2", stateOf(frame.world).level));
            auto& registry = frame.world.registry();
            for (auto&& [entity, renderer] : registry.view<MeshRenderer>().each())
                stateOf(frame.world).mesh = renderer.mesh;
            check(static_cast<bool>(stateOf(frame.world).mesh), "The first scene has no loaded mesh");
            auto& created = frame.engine.createWorld();
            check(&stateOf(created) == &stateOf(frame.world), "A created world has other game state");
            stateOf(created).level = 3;
            frame.engine.destroyWorld(created);
            changesOf(frame.world).requestScene(frame.world, m_second);
        });
        step([this, stateOf](FrameContext& frame) {
            checkEntities(frame.world, true, "The second scene change with game state");
            auto& state = stateOf(frame.world);
            check(state.level == 3, std::format("After the world that wrote it is gone the game state holds {}, not 3", state.level));
            // Released with its scene, the mesh would load again into another slot
            check(frame.assets.load<assets::StaticMesh>(state.mesh.id()).slot() == state.mesh.slot(), "The mesh the game state names was released with its scene");
            frame.engine.beginPlay();
            check(stateOf(frame.world).level == 1 && !stateOf(frame.world).mesh.id().valid(), "The next play doesn't start with the default game state");
        });
    }

    // A scene file that doesn't load leaves the world empty, without a scene
    void failToLoad()
    {
        step([this](FrameContext& frame) { changesOf(frame.world).requestScene(frame.world, m_broken); });
        step([this](FrameContext& frame) {
            check(frame.world.registry().entityCount() == 0, std::format("A scene that doesn't load: the world has {} entities", frame.world.registry().entityCount()));
            checkScene(frame.world, std::nullopt, "A scene that doesn't load");
        });
        step([this](FrameContext& frame) {
            checkAnswer(frame.world, m_broken, false, "A scene that doesn't load");
            changesOf(frame.world).requestScene(frame.world, m_second);
        });
        step([this](FrameContext& frame) {
            checkEntities(frame.world, true, "A scene after one that doesn't load");
            frame.engine.newScene();
            checkScene(frame.world, std::nullopt, "A new scene");
        });
    }

    // The last case: the default onQuitRequested ends the run, and the scene asked for beside it is refused
    void quitGame()
    {
        step([this](FrameContext& frame) {
            changesOf(frame.world).requestScene(frame.world, m_first);
            changesOf(frame.world).requestQuit(frame.world);
            m_run.quitAsked = true;
        });
    }

    FlowRun& m_run;
    std::vector<Step> m_steps;
    std::size_t m_next{ 0 };
    assets::AssetId m_first;
    assets::AssetId m_second;
    assets::AssetId m_broken;
    world::World* m_created{ nullptr };
    StableId m_moved;            // An entity of the second scene
    math::Float3 m_location;     // Where it is, or the file puts it
    std::size_t m_entities{ 0 }; // The main world's, before a change that must leave them
};
}

auto runFlow() -> int
{
    FlowRun run;
    {
        auto engine = createTestEngine({
            .title = "aegis-test",
            .width = flowExtent.x,
            .height = flowExtent.y,
            .headless = true,
            .frames = flowFrameLimit,
            .waitForStartupAssets = true,
            .pipelineCache = false,
        });
        if (!engine)
        {
            std::println(stderr, "--flow: failed to create the engine: {}", describe(engine.error()));
            return exitFailure;
        }
        const GameModule game{ .name = "Flow", .registerTypes = registerFlowTypes, .setupWorld = setUpFlowWorld };
        const auto started = (*engine)->start({
            .game = &game,
            .createShell = [&run](Engine&) { return std::make_unique<FlowShell>(run); },
            .scene = firstSceneFile,
        });
        if (!started)
        {
            std::println(stderr, "--flow: {}", describe(started.error()));
            return exitFailure;
        }
        if ((*engine)->run() != exitSuccess)
            run.errors.push_back("the engine's run failed (see the log)");
        if (run.quitAsked && run.framesAfterQuit != 1)
            run.errors.push_back(std::format("{} frames ran once a script asked to quit, expected the one that handles it", run.framesAfterQuit));
        if (run.quitAsked && (*engine)->world().registry().entityCount() != 0)
            run.errors.push_back("a world that asked to quit changed its scene");
        if (!run.quitAsked && run.errors.empty())
            run.errors.push_back("the run ended before the flow's last step");
    }
    for (const auto& error : run.errors)
        std::println(stderr, "--flow: {}", error);
    if (!run.errors.empty())
        return exitFailure;
    std::println("Game flow verified: a world changed its scene, started it again from its file and kept it when the scene asked for was unknown, "
                 "a created world changed its own, game state outlived scenes and worlds until the next play, a scene that doesn't load "
                 "left its world empty, and a quit ended the run");
    return exitSuccess;
}
}
