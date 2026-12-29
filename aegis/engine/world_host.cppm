// aegis.engine:world_host: the engine's worlds, and what replaces their entities: a scene, a save game or a reset.
// An implementation partition: the engine's own, kept out of what games import, so a change to it rebuilds only the engine.
module aegis.engine:world_host;

import std;
import aegis.audio;
import aegis.game;
import aegis.physics;
import aegis.reflect;
import aegis.render_bridge;
import aegis.render_passes;
import aegis.scripting;
import aegis.world;
import :input_router;
import :player_store;

namespace aegis
{
/// @brief The engine's worlds, and what replaces their entities: a scene file, a scene description, a save game or a
///        reset. A world's entities are replaced only here, so what the scripts that went had asked for is forgotten in
///        one place (forgetRequests). It also holds what every world's scripts spawn, save, load, change scenes and quit
///        through (their registry contexts), and runs those requests at the frame's safe point. The worlds go first when
///        it is destroyed: their registries point at the rest.
class WorldHost
{
public:
    /// @brief What the host works on; all of it outlives the host.
    struct Desc
    {
        /// @brief Instantiates the scenes and resolves the assets a save game references.
        AssetLibrary& assets;
        /// @brief The registered types, the game's from Engine::start on.
        const reflect::TypeRegistry& types;
        /// @brief The input every world's scripts and canvases read.
        InputRouter& input;
        /// @brief The audio every world plays through.
        audio::AudioEngine& audio;
        /// @brief The project's collision layers (ProjectFile::physics), which every world's physics starts with.
        const physics::CollisionLayers& physics;
        /// @brief The game state and the player's requests, which every world's registry points at too
        ///        (PlayerStore::attach).
        PlayerStore& player;
        /// @brief The save folder (AppDesc::saveFolder); empty for none: a save or a load of a game fails.
        const std::filesystem::path& saveFolder;
    };

    explicit WorldHost(const Desc& desc);

    WorldHost(const WorldHost&) = delete;
    WorldHost(WorldHost&&) = delete;
    auto operator=(const WorldHost&) -> WorldHost& = delete;
    auto operator=(WorldHost&&) -> WorldHost& = delete;

    /// @brief A new, empty world with the engine's systems and the game's (setGameSetup) and instances of its own
    ///        (Engine::createWorld, which sets its clock).
    [[nodiscard]] auto create() -> world::World&;
    /// @brief Destroys 'world', one of these, with its entities and instances (Engine::destroyWorld). What its scripts
    ///        asked for, in their onDestroy too, is forgotten without an answer.
    void destroy(world::World& world);
    /// @brief Adds the game's systems to every world, after the engine's (scripts, transforms, cameras): to the worlds
    ///        there are and to each new one, and again to each one a scene loads into. Engine::start sets it before the
    ///        first scene loads (GameModule::setupWorld).
    void setGameSetup(std::function<void(world::World& world)> setup);

    // The worlds as the frame reads them (Worlds): they are reset and destroyed only through the host
    [[nodiscard]] auto contains(const world::World& world) const -> bool { return m_worlds.contains(world); }
    /// @brief The worlds, in the order they were created.
    [[nodiscard]] auto all() -> std::vector<world::World*> { return m_worlds.all(); }
    /// @brief The instances of 'world', one of these, as its last sync() left them.
    [[nodiscard]] auto instances(const world::World& world) -> render_passes::InstanceStore& { return m_worlds.instances(world); }
    /// @brief Updates 'world', one of these, by 'deltaSeconds' in 'mode', beginning it first if needed (Worlds::update).
    void update(world::World& world, float deltaSeconds, world::UpdateMode mode) { m_worlds.update(world, deltaSeconds, mode); }
    /// @brief Brings the instances of 'world', one of these, up to date with it, after its update.
    void sync(world::World& world) { m_worlds.sync(world); }

    /// @brief Replaces the entities of 'world', one of these, with the scene file 'scene' (Engine::loadScene).
    /// @return EngineErrorCode::SceneFailed if the file does not load; the world is then empty.
    [[nodiscard]] auto loadScene(world::World& world, assets::AssetId scene) -> std::expected<void, EngineError>;
    /// @brief GameContext::loadScene's, for 'world': empties it, lets 'initialize' create the scene, then releases the
    ///        assets nothing holds any more, after its requests, so the assets it shares with the old scene stay loaded.
    void buildScene(world::World& world, const std::function<void(SceneContext& context)>& initialize);
    /// @brief Empties 'world' for a new scene that has no file yet, and releases the assets nothing holds any more
    ///        (Engine::newScene).
    void newScene(world::World& world);
    /// @brief Writes a save game of 'world', one of these, to the save slot 'slot' (Engine::saveGame).
    /// @return EngineErrorCode::SaveGameFailed; the slot's file is then as it was.
    [[nodiscard]] auto saveGame(world::World& world, std::string_view slot) -> std::expected<void, EngineError>;
    /// @brief Replaces the entities of 'world', one of these, with the save game in the save slot 'slot'
    ///        (Engine::loadGame).
    /// @return EngineErrorCode::SaveGameFailed; a file that is missing or doesn't read leaves the world as it was.
    [[nodiscard]] auto loadGame(world::World& world, std::string_view slot) -> std::expected<void, EngineError>;

    /// @brief Takes the assets that published since the last call (AssetLibrary::takeReadied): the worlds read their
    ///        static sets again if a mesh or material is among them, and the instances whose scenes were pending get
    ///        their entities.
    void takePublishedAssets();
    /// @brief Publishes every requested asset, waiting for them (AssetLibrary::waitForAssets), and takes them
    ///        (takePublishedAssets), until no job is left: Engine::waitForAssets' part without the wait for the
    ///        pipelines, which is the frame's.
    void waitForAssets();

    /// @brief The worlds whose scripts asked to end the game (ScriptContext::quit) since the last call, for the shell
    ///        (Engine::runQuitRequests).
    [[nodiscard]] auto takeQuits() -> std::vector<world::World*>;
    /// @brief Runs the scene changes the worlds' scripts asked for (ScriptContext::loadScene), at the safe point, each
    ///        answered with a SceneChangeFinished in its world. A scene the project lacks, or any for a world in
    ///        'quitting', is refused with the world as it was; one that doesn't load is logged and leaves it empty.
    ///        With 'waitForAssets' (AppDesc::waitForStartupAssets) it waits for the assets of each scene that loaded.
    /// @return Whether it waited for assets: the prepare that follows in the same frame then waits for its pipelines
    ///         (Engine::runShell sets m_waitForPipelines).
    auto runSceneRequests(std::span<world::World* const> quitting, bool waitForAssets) -> bool;
    /// @brief Runs the loads the worlds' scripts asked for (ScriptContext::loadGame), at the safe point, each answered
    ///        with a SaveGameFinished in its world.
    void runLoadRequests();

private:
    /// @brief Adds the engine's systems and the game's (setGameSetup) to a new or reset world.
    void setUpWorld(world::World& world);
    /// @brief Empties 'world' and sets it up again, ready for a scene's entities. It has no scene file then, and what
    ///        its scripts asked for, in their onDestroy too, is forgotten; the player data they asked to save is still
    ///        written, without an answer.
    void resetWorld(world::World& world);
    /// @brief Forgets what the scripts of 'world' asked for, without an answer: its queued saves and its load, its scene
    ///        change, its quit and its scene file, and that it asked to save player data, which is still written. For a
    ///        world that was just emptied (resetWorld, destroy), so what its scripts' onDestroy asked for goes too.
    void forgetRequests(world::World& world);
    /// @brief Empties 'world' and sets it up again while its music plays on (audio::takeMusic). Every reset the engine makes
    ///        goes through here.
    void resetKeepingMusic(world::World& world);

    AssetLibrary& m_assets;
    const reflect::TypeRegistry& m_types;
    InputRouter& m_input;
    audio::AudioEngine& m_audio;
    const physics::CollisionLayers& m_physics;
    PlayerStore& m_player;
    const std::filesystem::path& m_saveFolder;
    std::unique_ptr<scripting::Spawner> m_spawner;     // What scripts spawn through: every world's registry context
    std::unique_ptr<scripting::SaveGames> m_saveGames; // What scripts save and load through: every world's registry context
    scripting::SceneChanges m_sceneChanges;            // What scripts change scenes and quit through: every world's registry context
    std::function<void(world::World&)> m_worldSetup;   // The game's systems
    // The worlds last, so they go first: their entities hold assets and their registries point at the spawner, the
    // save games and the scene changes above. What else they point at (the input, the audio, the PlayerStore) is
    // Engine's and outlives the host.
    Worlds m_worlds{ [this](world::World& world) { setUpWorld(world); } };
};
}
