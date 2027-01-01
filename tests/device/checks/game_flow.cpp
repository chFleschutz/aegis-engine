module;
#include "aegis/reflect/field.h"
#include <cstdio>

module aegis.test;

import std;
import aegis.assets.data;
import aegis.assets.importers;
import aegis.audio;
import aegis.core;
import aegis.engine;
import aegis.math;
import aegis.paths;
import aegis.platform;
import aegis.project_file;
import aegis.reflect;
import aegis.renderer;
import aegis.rhi;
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
// The slot the flow saves its game in
constexpr std::string_view saveSlot{ "aegis-test-flow-slot" };
// The slot an engine without a save folder is asked to save in: no file of it is ever written
constexpr std::string_view noFolderSlot{ "aegis-test-flow-no-folder" };
// The music that plays on across a scene change
constexpr std::string_view musicFile{ "sounds/music_a.wav" };
// The run ends by a quit long before these frames ran out
constexpr std::uint32_t flowFrameLimit{ 600 };

// What ChainScript asks for in its onDestroy
assets::AssetId g_chainScene;

// Asks for a scene change and a quit while its world is emptied: the engine must drop both
struct ChainScript final : scripting::Script
{
    void onDestroy() override
    {
        ++destroyed;
        loadScene(g_chainScene);
        quit();
    }

    static inline int destroyed{ 0 };
};
constexpr std::string_view chainScriptName{ "FlowChain" };

// A script whose members the flow calls as the script itself would
struct FlowScript final : scripting::Script
{
    using Script::applyPlayerSettings;
    using Script::gameState;
    using Script::input;
    using Script::loadGame;
    using Script::loadScene;
    using Script::playerData;
    using Script::quit;
    using Script::resetInputBindings;
    using Script::saveGame;
    using Script::savePlayerData;
    using Script::setActionBindings;
    using Script::setAxisBindings;
};
constexpr std::string_view flowScriptName{ "FlowScript" };

// What the flow keeps across its scenes
struct FlowState
{
    AEGIS_FIELD(level) std::int32_t level{ 1 };
    AEGIS_FIELD(mesh) assets::AssetRef<assets::StaticMesh> mesh;
};

constexpr std::string_view recordName{ "aegis-test-flow-record" };
constexpr std::string_view oldRecordName{ "aegis-test-flow-old-record" }; // An earlier name
// What the flow keeps in a file, too
struct FlowRecord
{
    AEGIS_FIELD(best) std::int32_t best{ 10 };
    AEGIS_FIELD(mesh) assets::AssetRef<assets::StaticMesh> mesh;

    static void describe(auto& type) { type.alias(oldRecordName); }
};
constexpr std::int32_t defaultBest{ 10 };
constexpr std::int32_t lastBest{ 60 }; // Saved in the run's last update

// What the flow's player chooses, none of it the default
constexpr PlayerSettings chosenSettings{ .fullscreen = true, .vsync = false, .frameLimit = 30, .musicVolume = 0.5f };
constexpr float chosenMusicBus{ 0.25f }; // What the Music bus gets for it: the slider's square

// The actions and the axis of the sample project the flow's player binds, and to what
constexpr std::string_view reboundAction{ "Jump" };
constexpr std::string_view lastReboundAction{ "Shot" }; // Bound in the run's last update
constexpr std::string_view reboundAxis{ "MoveY" };
const std::vector<platform::InputSource> chosenInputs{ platform::Key::J, platform::GamepadButton::Y };
const std::vector<platform::InputSource> lastChosenInputs{ platform::Key::G };
const std::vector<platform::AxisBinding> chosenAxis{
    { .source = platform::AxisPair{ .negative = platform::Key::K, .positive = platform::Key::I } },
    { .source = platform::GamepadAxis::RightY, .scale = -0.5f },
};

// The flow's own save folder, so its files are never those of someone who plays the samples
auto flowSaves() -> std::filesystem::path
{
    return paths::saved(paths::project()) / "aegis-test-flow";
}

auto recordFile(std::string_view name = recordName) -> std::filesystem::path
{
    return flowSaves() / std::format("{}.json", name);
}

// What the player bound
auto bindingsFile() -> std::filesystem::path
{
    return recordFile(scripting::inputBindingsFileName);
}

auto saveSlotFile() -> std::filesystem::path
{
    return flowSaves() / std::format("{}.save", saveSlot);
}

auto readText(const std::filesystem::path& file) -> std::string
{
    std::ifstream stream{ file, std::ios::binary };
    return { std::istreambuf_iterator<char>{ stream }, std::istreambuf_iterator<char>{} };
}

// Removes the save game and the player data's files, the sample's Records with them, before a check and after it
struct SavesGuard
{
    SavesGuard() { remove(); }
    SavesGuard(const SavesGuard&) = delete;
    SavesGuard(SavesGuard&&) = delete;
    ~SavesGuard() { remove(); }

    auto operator=(const SavesGuard&) -> SavesGuard& = delete;
    auto operator=(SavesGuard&&) -> SavesGuard& = delete;

    static void remove()
    {
        std::error_code ignored;
        std::filesystem::remove(recordFile(), ignored);
        std::filesystem::remove(recordFile(oldRecordName), ignored);
        std::filesystem::remove(recordFile("PlayerSettings"), ignored);
        std::filesystem::remove(recordFile("Records"), ignored);
        std::filesystem::remove(bindingsFile(), ignored);
        std::filesystem::remove(saveSlotFile(), ignored);
        std::filesystem::remove(flowSaves(), ignored); // Only when nothing else is in it
    }
};

// Whether the record's file holds 'best'
auto recordFileHolds(std::int32_t best) -> bool
{
    return readText(recordFile()).contains(std::format("\"best\": {},", best));
}

void registerFlowTypes(GameTypes& types)
{
    types.script<ChainScript>(chainScriptName);
    types.script<FlowScript>(flowScriptName);
    types.gameState<FlowState>("FlowState");
    types.playerData<FlowRecord>(recordName);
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

// What scripts of 'world' change scenes and quit through
auto changesOf(world::World& world) -> scripting::SceneChanges&
{
    return *world.registry().context<scripting::SceneChanges>();
}

// A FlowScript on an entity of its own in 'world', which goes with it: a step's, so the world updates without it
class ScopedScript
{
public:
    ScopedScript(Engine& engine, world::World& world) :
        m_entity{ world.registry(), world.registry().create(std::string{ flowScriptName }) },
        m_script{ static_cast<FlowScript*>(scripting::attachScript(world.registry(), engine.types(), m_entity, flowScriptName).value()) }
    {
    }
    ScopedScript(const ScopedScript&) = delete;
    ScopedScript(ScopedScript&&) = delete;
    ~ScopedScript() { m_entity.registry().destroy(m_entity); }

    auto operator=(const ScopedScript&) -> ScopedScript& = delete;
    auto operator=(ScopedScript&&) -> ScopedScript& = delete;

    auto operator->() const -> const FlowScript* { return m_script; }

private:
    Entity m_entity;
    FlowScript* m_script;
};

// Whether the input every world of 'engine' reads has the bindings its project gives every action and axis
auto hasProjectBindings(Engine& engine) -> bool
{
    return changedInputBindings(engine.headlessInput()->map(), engine.desc().projectFile.input).empty();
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
        keepPlayerData();
        saveGameState();
        keepPlayerSettings();
        keepBindings();
        keepMusic();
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
        const auto music = engine.assets().find(musicFile);
        if (!music)
            return std::unexpected{ EngineError{ .code = EngineErrorCode::SceneFailed, .message = std::format("the sample project has no '{}'", musicFile) } };
        m_music = *music;
        return {};
    }

    void onFrame(FrameContext& frame) override
    {
        if (m_run.quitAsked)
        {
            ++m_run.framesAfterQuit;
            // The run's last frame, whose save has no safe point to come: the run writes it before it returns
            const ScopedScript script{ frame.engine, frame.world };
            script->playerData<FlowRecord>().best = lastBest;
            script->savePlayerData<FlowRecord>();
            script->setActionBindings(lastReboundAction, lastChosenInputs);
        }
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

    // The one answer the world's scripts can read since its last update, that the record was saved
    void checkSaved(world::World& world, std::string_view what)
    {
        const auto answers = world.registry().events().read<scripting::PlayerDataSaved>();
        if (answers.size() != 1)
            return check(false, std::format("{}: {} PlayerDataSaved events, expected 1", what, answers.size()));
        check(answers.front().type == recordName && answers.front().ok,
            std::format("{}: the PlayerDataSaved of '{}' has ok = {} ('{}')", what, answers.front().type, answers.front().ok, answers.front().message));
    }

    // Player data is written when a script asks, once per frame and before a scene change, and the next play has what was
    // written last. Expects the second scene and leaves it.
    void keepPlayerData()
    {
        step([this](FrameContext& frame) {
            const ScopedScript script{ frame.engine, frame.world };
            check(script->playerData<FlowRecord>().best == defaultBest, "The player data without a file doesn't start with its default");
            check(!frame.engine.gameState().playerDataRead<FlowRecord>(), "The player data without a file counts as read");
            for (auto&& [entity, renderer] : frame.world.registry().view<MeshRenderer>().each())
                m_mesh = renderer.mesh.id();
            check(m_mesh.valid(), "The second scene has no mesh");
            script->playerData<FlowRecord>() = { .best = 20, .mesh = assets::AssetRef<assets::StaticMesh>{ m_mesh } };
            script->savePlayerData<FlowRecord>();
            script->savePlayerData<FlowRecord>();
            check(!std::filesystem::exists(recordFile()), "The player data was written before the safe point");
        });
        step([this](FrameContext&) { check(recordFileHolds(20), "The saved player data is not in its file after the safe point"); });
        step([this](FrameContext& frame) {
            checkSaved(frame.world, "The saved player data");
            const ScopedScript script{ frame.engine, frame.world };
            script->playerData<FlowRecord>().best = 30; // Not saved
            frame.engine.beginPlay();
            const auto& record = script->playerData<FlowRecord>();
            check(record.best == 20, std::format("The next play's player data holds {}, not the saved 20", record.best));
            check(record.mesh.id() == m_mesh && record.mesh.slot(), "The next play's player data doesn't have its mesh loaded");
            check(frame.engine.gameState().playerDataRead<FlowRecord>(), "The next play's player data doesn't count as read");
        });
        step([this](FrameContext& frame) {
            const ScopedScript script{ frame.engine, frame.world };
            script->playerData<FlowRecord>().best = 40;
            script->savePlayerData<FlowRecord>();
            frame.engine.beginPlay(); // The last play's save, asked for in its last update
            check(script->playerData<FlowRecord>().best == 40, "The next play lost what the last one asked to save");
            // As a build that knew the type under its earlier name left it
            std::error_code error;
            std::filesystem::rename(recordFile(), recordFile(oldRecordName), error);
            script->playerData<FlowRecord>().best = 45;
            frame.engine.beginPlay();
            check(!error && script->playerData<FlowRecord>().best == 40, "The next play didn't read the file under the type's earlier name");
            script->playerData<FlowRecord>().best = 50;
            script->savePlayerData<FlowRecord>();
            script->loadScene(m_second);
        });
        step([this](FrameContext& frame) {
            check(recordFileHolds(50), "The player data saved beside a scene change is not in its file");
            check(ScopedScript{ frame.engine, frame.world }->playerData<FlowRecord>().best == 50, "The scene change changed the player data");
        });
        step([this](FrameContext& frame) {
            checkAnswer(frame.world, m_second, true, "The scene change beside a save");
            check(frame.world.registry().events().read<scripting::PlayerDataSaved>().empty(), "The new scene got the old one's PlayerDataSaved");
        });
    }

    // A save game brings back the game state with its asset, not the player data, and one that names a game state type this
    // game doesn't have changes nothing. Expects the second scene and leaves it, and the player data as it was.
    void saveGameState()
    {
        step([this](FrameContext& frame) {
            m_entities = frame.world.registry().entityCount();
            const ScopedScript script{ frame.engine, frame.world };
            script->gameState<FlowState>() = { .level = 7, .mesh = frame.assets.load<assets::StaticMesh>(m_mesh) };
            script->playerData<FlowRecord>().best = 70;
            script->saveGame(saveSlot);
        });
        step([this](FrameContext& frame) {
            check(std::filesystem::exists(saveSlotFile()), "The save game a script asked for has no file");
            const ScopedScript script{ frame.engine, frame.world };
            script->gameState<FlowState>() = { .level = 8, .mesh = {} };
            script->playerData<FlowRecord>().best = 50;
            script->loadGame(saveSlot);
        });
        step([this](FrameContext& frame) {
            checkEntities(frame.world, true, "The loaded save game");
            const ScopedScript script{ frame.engine, frame.world };
            const auto& state = script->gameState<FlowState>();
            check(state.level == 7, std::format("After loading a save game the game state holds {}, not the saved 7", state.level));
            check(state.mesh.id() == m_mesh && state.mesh.slot(), "After loading a save game the game state doesn't have its mesh loaded");
            check(script->playerData<FlowRecord>().best == 50, std::format("Loading a save game changed the player data to {}", script->playerData<FlowRecord>().best));
        });
        step([this](FrameContext& frame) {
            const auto answers = frame.world.registry().events().read<scripting::SaveGameFinished>();
            check(answers.size() == 1 && answers.front().load && answers.front().ok, "The loaded save game's world didn't get one SaveGameFinished with ok = true");

            // As a build with another game state type wrote it
            auto text = readText(saveSlotFile());
            for (auto at = text.find("\"FlowState\""); at != std::string::npos; at = text.find("\"FlowState\"", at + 1))
                text.replace(at, std::string_view{ "\"FlowState\"" }.size(), "\"FlowOther\"");
            std::ofstream{ saveSlotFile(), std::ios::binary | std::ios::trunc } << text;
            ScopedScript{ frame.engine, frame.world }->gameState<FlowState>().level = 9;
            const auto loaded = frame.engine.loadGame(frame.world, saveSlot);
            check(!loaded && describe(loaded.error()).contains("FlowOther"), "A save game with an unknown game state type didn't fail naming it");
            const auto entities = frame.world.registry().entityCount();
            const ScopedScript script{ frame.engine, frame.world };
            check(script->gameState<FlowState>().level == 9 && entities == m_entities,
                "A save game with an unknown game state type touched the world or the game state");
            script->loadScene(m_second); // A loaded world has no scene file
        });
        step([this](FrameContext& frame) {
            checkEntities(frame.world, true, "The scene change after a loaded save game");
            checkScene(frame.world, m_second, "The scene change after a loaded save game");
        });
    }

    // The player's settings are saved when asked, and applying them without a window changes nothing but the volumes,
    // which need none
    void keepPlayerSettings()
    {
        step([this](FrameContext& frame) {
            const ScopedScript script{ frame.engine, frame.world };
            auto& settings = script->playerData<PlayerSettings>();
            check(!settings.fullscreen && settings.vsync && settings.frameLimit == 0 && settings.musicVolume == 1.0f, "The player's settings without a file don't start with their defaults");
            check(frame.engine.audio().busVolume(audio::Bus::Music) == 1.0f, "The Music bus doesn't start at its full volume");
            m_presentMode = frame.renderer.presentMode();
            settings = chosenSettings;
            script->applyPlayerSettings();
            script->savePlayerData<PlayerSettings>();
        });
        step([this](FrameContext& frame) {
            check(std::filesystem::exists(recordFile("PlayerSettings")), "The saved player's settings have no file after the safe point");
            auto& audio = frame.engine.audio();
            check(audio.busVolume(audio::Bus::Music) == chosenMusicBus, std::format("The script's apply left the Music bus at {}, expected {}", audio.busVolume(audio::Bus::Music), chosenMusicBus));
            audio.setBusVolume(audio::Bus::Music, 1.0f);
            frame.engine.applyPlayerSettings();
            check(audio.busVolume(audio::Bus::Music) == chosenMusicBus, std::format("Engine::applyPlayerSettings left the Music bus at {}, expected {}", audio.busVolume(audio::Bus::Music), chosenMusicBus));
            check(audio.busVolume(audio::Bus::Master) == 1.0f && audio.busVolume(audio::Bus::Effects) == 1.0f, "The music's volume changed another bus");
        });
        step([this](FrameContext& frame) {
            check(frame.engine.windowMode() == platform::WindowMode::Windowed, "Applying the player's settings headless changed the window's mode");
            check(frame.renderer.presentMode() == m_presentMode && !frame.renderer.needsResize(), "Applying the player's settings headless changed the present mode");
            check(frame.engine.targetExtent() == flowExtent, "Applying the player's settings headless changed the target's size");
        });
    }

    // What a script binds is what every world reads from the next safe point on, and stays in its file until a reset,
    // which removes it. Expects the second scene and leaves it, with the chosen bindings.
    void keepBindings()
    {
        step([this](FrameContext& frame) {
            const ScopedScript script{ frame.engine, frame.world };
            check(hasProjectBindings(frame.engine), "The input doesn't start with the project's bindings");
            script->setActionBindings(reboundAction, chosenInputs);
            script->setAxisBindings(reboundAxis, chosenAxis);
            check(hasProjectBindings(frame.engine) && !std::filesystem::exists(bindingsFile()), "The bindings changed before the safe point");
        });
        step([this](FrameContext& frame) {
            const ScopedScript script{ frame.engine, frame.world };
            const auto& map = script->input().map();
            check(*map.action(reboundAction) == chosenInputs && *map.axis(reboundAxis) == chosenAxis, "The input doesn't have the bindings a script set");
            const auto text = readText(bindingsFile());
            check(text.contains(reboundAction) && text.contains(reboundAxis) && !text.contains(lastReboundAction), std::format("The bindings' file doesn't have just the changed ones: {}", text));
            auto& input = *frame.engine.headlessInput();
            input.beginFrame();
            input.apply(platform::KeyEvent{ .key = platform::Key::Space, .action = platform::KeyAction::Press });
            check(!script->input().action(reboundAction).down(), "The rebound action still reads its old key");
            input.apply(platform::KeyEvent{ .key = platform::Key::J, .action = platform::KeyAction::Press });
            check(script->input().action(reboundAction).pressed(), "The rebound action doesn't read its new key");
            input.apply(platform::KeyEvent{ .key = platform::Key::Space, .action = platform::KeyAction::Release });
            input.apply(platform::KeyEvent{ .key = platform::Key::J, .action = platform::KeyAction::Release });
            input.beginFrame();
            frame.engine.beginPlay();
            check(*script->input().map().action(reboundAction) == chosenInputs, "The next play of a run that keeps the player's bindings lost them");
            script->resetInputBindings();
        });
        step([this](FrameContext& frame) {
            check(hasProjectBindings(frame.engine), "The reset didn't bring back the project's bindings");
            check(!std::filesystem::exists(bindingsFile()), "The reset left the bindings' file");
            const ScopedScript script{ frame.engine, frame.world };
            script->setActionBindings(reboundAction, chosenInputs);
            script->setAxisBindings(reboundAxis, chosenAxis);
            script->loadScene(m_second);
        });
        step([this](FrameContext& frame) {
            checkEntities(frame.world, true, "The scene change beside a binding");
            check(*ScopedScript{ frame.engine, frame.world }->input().map().action(reboundAction) == chosenInputs, "The scene change dropped the bindings asked for beside it");
        });
    }

    // The world's music outlasts the scene changes its scripts ask for, while it still waits for its clip and while it
    // plays, and never starts over. Expects the second scene, and leaves it without music.
    void keepMusic()
    {
        step([this](FrameContext& frame) {
            check(audio::playMusic(frame.world.registry(), frame.assets.load<assets::AudioClip>(m_music)), "The music does not play");
            m_soundsStarted = frame.engine.audio().stats().started;
            ScopedScript{ frame.engine, frame.world }->loadScene(m_first); // The clip may still be loading
        });
        step([this](FrameContext& frame) {
            checkEntities(frame.world, false, "The scene change with music");
            check(audio::music(frame.world.registry()) == m_music, "The first scene change ended the music");
        });
        step([this](FrameContext& frame) {
            const auto sounds = frame.engine.audio().stats();
            check(audio::music(frame.world.registry()) == m_music && sounds.playing == 1 && sounds.paused == 0,
                std::format("After the first scene change {} sounds play, {} of them paused, expected the music alone", sounds.playing, sounds.paused));
            check(sounds.started <= m_soundsStarted + 1, "The music started over in the first scene change");
            m_soundsStarted = sounds.started;
            ScopedScript{ frame.engine, frame.world }->loadScene(m_second);
        });
        const auto playsOn = [this](FrameContext& frame, std::string_view what) {
            const auto sounds = frame.engine.audio().stats();
            check(audio::music(frame.world.registry()) == m_music && sounds.playing == 1 && sounds.paused == 0, std::format("{}: the music does not play on", what));
            check(sounds.started == m_soundsStarted, std::format("{}: {} sounds started, expected none", what, sounds.started - m_soundsStarted));
        };
        step([this, playsOn](FrameContext& frame) {
            checkEntities(frame.world, true, "The second scene change with music");
            playsOn(frame, "Before the new scene's first update");
        });
        step([playsOn](FrameContext& frame) {
            playsOn(frame, "After the new scene's first update");
            audio::stopMusic(frame.world.registry(), 0.0f);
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
    assets::AssetId m_mesh; // The player data's
    assets::AssetId m_music;
    rhi::PresentMode m_presentMode{};   // Before the player's settings were applied
    std::uint64_t m_soundsStarted{ 0 }; // By the engine, before a change that must start none
    world::World* m_created{ nullptr };
    StableId m_moved;            // An entity of the second scene
    math::Float3 m_location;     // Where it is, or the file puts it
    std::size_t m_entities{ 0 }; // The main world's, before a change that must leave them
};

auto createFlowEngine() -> std::expected<std::unique_ptr<Engine>, EngineError>
{
    return createTestEngine({
        .title = "aegis-test",
        .width = flowExtent.x,
        .height = flowExtent.y,
        .headless = true,
        .frames = flowFrameLimit,
        .waitForStartupAssets = true,
        .pipelineCache = false,
        .saveFolder = flowSaves(),
    });
}

constexpr GameModule flowGame{ .name = "Flow", .registerTypes = registerFlowTypes, .setupWorld = setUpFlowWorld };

// Starts the game in a new engine, without a scene, and hands the engine to 'check'. The player's settings apply as in the
// runtime, or never, as in the editor.
void startAgain(std::vector<std::string>& errors, bool playerSettings, const std::function<void(Engine& engine)>& check)
{
    auto engine = createFlowEngine();
    if (!engine)
        return errors.push_back(std::format("failed to create another engine: {}", describe(engine.error())));
    if (const auto started = (*engine)->start({ .game = &flowGame, .playerSettings = playerSettings }); !started)
        return errors.push_back(std::format("another engine: {}", describe(started.error())));
    check(**engine);
}

// A run without the player's settings, as the editor's, neither reads nor writes the player's bindings, and what a script
// binds in it ends with the play
void checkBindingsOfOnePlay(std::vector<std::string>& errors)
{
    startAgain(errors, false, [&errors](Engine& engine) {
        if (!hasProjectBindings(engine))
            errors.push_back("a run without the player's settings read the player's bindings");
        const auto saved = readText(bindingsFile());
        {
            const ScopedScript script{ engine, engine.world() };
            script->setActionBindings(reboundAction, lastChosenInputs);
            script->quit();
        }
        if (engine.run() != exitSuccess)
            errors.push_back("the run without the player's settings failed (see the log)");
        if (*engine.headlessInput()->map().action(reboundAction) != lastChosenInputs)
            errors.push_back("a run without the player's settings doesn't bind what a script asks for");
        const ScopedScript script{ engine, engine.world() };
        script->resetInputBindings(); // Asked for in the play's last update
        script->setActionBindings(reboundAction, lastChosenInputs);
        engine.beginPlay();
        if (!hasProjectBindings(engine))
            errors.push_back("the next play of a run without the player's settings doesn't start with the project's bindings");
        if (saved.empty() || readText(bindingsFile()) != saved)
            errors.push_back("a run without the player's settings changed the file of the player's bindings");
    });
}

// Runs behind other files of the player's bindings: what the project or this build doesn't know is skipped, and a file
// that doesn't read is ignored
void checkBindingsFiles(std::vector<std::string>& errors)
{
    std::vector<std::string> warnings;
    const auto sink = log::addSink([&warnings](const log::Message& message) {
        if (message.level >= log::Level::Warn && message.text.contains("input bindings"))
            warnings.emplace_back(message.text);
    });
    const auto startWith = [&](std::string_view text, const auto& check) {
        std::ofstream{ bindingsFile(), std::ios::binary | std::ios::trunc } << text;
        warnings.clear();
        startAgain(errors, true, check);
        if (readText(bindingsFile()) != text)
            errors.push_back("starting a run changed the file of the player's bindings");
    };

    startWith(R"({ "actions": { "Dropped": ["J"], "Shot": ["HoloPad"], "Jump": ["J", "GamepadY"] } })", [&errors](Engine& engine) {
        const auto& map = engine.headlessInput()->map();
        const auto& project = engine.desc().projectFile.input;
        if (*map.action(reboundAction) != chosenInputs || *map.action(lastReboundAction) != *project.action(lastReboundAction) || map.action("Dropped"))
            errors.push_back("a file with an unknown action and an unknown input doesn't give just its other bindings");
    });
    if (warnings.size() != 2 || !warnings[0].contains("HoloPad") || !warnings[1].contains("Dropped"))
        errors.push_back(std::format("a file with an unknown action and an unknown input gave {} warnings, expected one for each", warnings.size()));

    startWith("{ oops }", [&errors](Engine& engine) {
        if (!hasProjectBindings(engine))
            errors.push_back("a bindings' file that doesn't read changed the input");
    });
    if (warnings.size() != 1 || !warnings.front().contains(bindingsFile().string()))
        errors.push_back(std::format("a bindings' file that doesn't read gave {} warnings, expected one naming it", warnings.size()));
    log::removeSink(sink);
}

// The next runs of the game: one finds what the first saved last, one the defaults behind a file that doesn't read
void checkNextRuns(std::vector<std::string>& errors)
{
    startAgain(errors, true, [&errors](Engine& engine) {
        auto& state = engine.gameState();
        const auto& record = *state.getPlayerData<FlowRecord>();
        if (!state.playerDataRead<FlowRecord>() || record.best != lastBest)
            errors.push_back(std::format("the second engine's player data holds {}, not the first one's {}", record.best, lastBest));
        if (!record.mesh.slot())
            errors.push_back("the second engine's player data doesn't have its mesh loaded");
        const auto& settings = *state.getPlayerData<PlayerSettings>();
        if (!state.playerDataRead<PlayerSettings>() || settings.fullscreen != chosenSettings.fullscreen || settings.vsync != chosenSettings.vsync ||
            settings.frameLimit != chosenSettings.frameLimit || settings.musicVolume != chosenSettings.musicVolume)
            errors.push_back(std::format("the second engine's player settings are fullscreen = {}, vsync = {}, frameLimit = {}, musicVolume = {}, not the saved ones",
                settings.fullscreen, settings.vsync, settings.frameLimit, settings.musicVolume));
        if (const auto volume = engine.audio().busVolume(audio::Bus::Music); volume != chosenMusicBus)
            errors.push_back(std::format("the second engine started with the Music bus at {}, expected {}", volume, chosenMusicBus));
        const auto& map = engine.headlessInput()->map();
        if (*map.action(reboundAction) != chosenInputs || *map.axis(reboundAxis) != chosenAxis || *map.action(lastReboundAction) != lastChosenInputs)
            errors.push_back("the second engine's input doesn't have the bindings the first one saved");
    });

    constexpr std::string_view broken{ "{\n  \"type\": \"PlayerData\",\n  oops\n}\n" };
    std::ofstream{ recordFile(), std::ios::binary | std::ios::trunc } << broken;
    std::vector<std::string> warnings;
    const auto sink = log::addSink([&warnings](const log::Message& message) {
        if (message.level >= log::Level::Warn && message.text.contains(recordName))
            warnings.emplace_back(message.text);
    });
    startAgain(errors, false, [&errors](Engine& engine) {
        auto& state = engine.gameState();
        if (state.playerDataRead<FlowRecord>() || state.getPlayerData<FlowRecord>()->best != defaultBest)
            errors.push_back("broken text in the player data's file doesn't give the defaults");
        engine.applyPlayerSettings();
        if (state.getPlayerData<PlayerSettings>()->musicVolume != chosenSettings.musicVolume || engine.audio().busVolume(audio::Bus::Music) != 1.0f)
            errors.push_back("a run that never applies the player's settings, as the editor's, doesn't read the saved volume or changed the Music bus");
    });
    log::removeSink(sink);
    if (warnings.size() != 1 || !warnings.front().contains("line 3") || !warnings.front().contains(recordFile().string()))
        errors.push_back(std::format("broken text in the player data's file gave {} warnings, expected one naming the file and line 3{}{}",
            warnings.size(), warnings.empty() ? "" : ": ", warnings.empty() ? "" : warnings.front()));
    if (readText(recordFile()) != broken)
        errors.push_back("starting with a file that doesn't read changed the file");
    checkBindingsOfOnePlay(errors);
    checkBindingsFiles(errors);
}

// An engine whose launcher named no save folder (as a shipped game that found no user data folder): in every build type
// it saves and loads no game and saves no player data, with no folder of its own to fall back to
void checkNoSaveFolder(std::vector<std::string>& errors)
{
    AppDesc desc{
        .title = "aegis-test",
        .width = flowExtent.x,
        .height = flowExtent.y,
        .headless = true,
        .frames = flowFrameLimit,
        .waitForStartupAssets = true,
        .pipelineCache = false,
    };
    if (const auto used = useDevelopmentProject(desc, &assets::importer()); !used)
        return errors.push_back(std::format("the engine without a save folder: {}", describe(used.error())));
    desc.saveFolder.clear(); // The project's saved folder, which useDevelopmentProject named
    auto engine = Engine::create(desc);
    if (!engine)
        return errors.push_back(std::format("failed to create the engine without a save folder: {}", describe(engine.error())));
    if (const auto started = (*engine)->start({ .game = &flowGame }); !started)
        return errors.push_back(std::format("the engine without a save folder: {}", describe(started.error())));

    auto& world = (*engine)->world();
    if (const auto saved = (*engine)->saveGame(world, noFolderSlot); saved || saved.error().code != EngineErrorCode::SaveGameFailed)
        errors.push_back("an engine without a save folder saved a game, or failed with another code than SaveGameFailed");
    if (const auto loaded = (*engine)->loadGame(world, noFolderSlot); loaded || loaded.error().code != EngineErrorCode::SaveGameFailed)
        errors.push_back("an engine without a save folder loaded a game, or failed with another code than SaveGameFailed");
    const auto* record = (*engine)->types().find(recordName);
    if (!record)
        return errors.push_back("the engine without a save folder doesn't know the flow's player data");
    if (const auto saved = (*engine)->savePlayerData(*record); saved || saved.error().code != EngineErrorCode::PlayerDataFailed)
        errors.push_back("an engine without a save folder saved player data, or failed with another code than PlayerDataFailed");
    // Where a fallback to the project's saved folder would have put them
    for (const auto& name : { std::format("{}.save", noFolderSlot), std::format("{}.json", recordName) })
    {
        const auto file = paths::saved(paths::project()) / name;
        std::error_code ignored;
        if (std::filesystem::remove(file, ignored))
            errors.push_back(std::format("an engine without a save folder wrote '{}'", file.string()));
    }
}
}

auto runFlow(const Options& /*options*/) -> int
{
    const SavesGuard savesGuard;
    FlowRun run;
    {
        auto engine = createFlowEngine();
        if (!engine)
        {
            std::println(stderr, "--flow: failed to create the engine: {}", describe(engine.error()));
            return exitFailure;
        }
        const auto started = (*engine)->start({
            .game = &flowGame,
            .createShell = [&run](Engine&) { return std::make_unique<FlowShell>(run); },
            .scene = firstSceneFile,
            .playerSettings = true, // So only the missing window keeps the display's from applying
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
        if (run.quitAsked && !recordFileHolds(lastBest))
            run.errors.push_back("the player data the last update asked to save is not in its file after the run");
    }
    if (run.errors.empty())
        checkNextRuns(run.errors);
    if (run.errors.empty())
        checkNoSaveFolder(run.errors);
    if (run.errors.empty())
    {
        const SavesGuard sampleGuard; // The sample starts as for a new player
        run.errors = checkFlowSample(flowSaves());
    }
    for (const auto& error : run.errors)
        std::println(stderr, "--flow: {}", error);
    if (!run.errors.empty())
        return exitFailure;
    std::println("Game flow verified: a world changed its scene, started it again from its file and kept it when the scene asked for was unknown, "
                 "a created world changed its own, game state outlived scenes and worlds until the next play and came back with a save game, player data "
                 "outlasted the play and the run once saved, the player's settings too and applying them without a window changed only the volumes, the inputs a script bound outlasted "
                 "the run but not a play in the editor, an engine without a save folder saved nothing, the music played on across scene changes, a scene that doesn't load left its world empty, a quit ended the run, and the Examples game's menu and level "
                 "were played through");
    return exitSuccess;
}
}
