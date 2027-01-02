// aegis.game: what a game's code uses, in one import.
//
// The engine as a game sees it (GameContext, GameModule, runGame), the world and its components, scripts, physics,
// audio, animation, particles, debug lines, reflection, the asset library, asset data and the asset stores, scene descriptions and
// their defaults, UI controls and canvases, math and logging. A game's sources write `import aegis.game;`. The types that
// scripts name most are in aegis:: itself (:names), those of aegis.platform and aegis.serialize among them, which it
// doesn't re-export. Nothing here names the device or the frame graph, so an edit to the render modules rebuilds no
// game: the launcher, the editor and the tests import aegis.engine, which re-exports this module, for the render API.
export module aegis.game;

import std;
export import aegis.animation;
export import aegis.asset_library;
export import aegis.assets.data;
export import aegis.assets.store;
export import aegis.audio;
export import aegis.core;
export import aegis.debug_draw;
export import aegis.defaults;
export import aegis.math;
export import aegis.particles;
export import aegis.physics;
export import aegis.reflect;
export import aegis.scene_description;
export import aegis.scripting;
export import aegis.ui;
export import aegis.world;

export import :game_types;
export import :names;
export import :player_settings;
export import :ui_canvas;

export namespace aegis
{
enum class EngineErrorCode
{
    InvalidArguments,
    WindowFailed,
    DeviceFailed,
    RendererFailed,
    AssetsFailed,
    TypesFailed,
    FrameGraphFailed,
    SceneFailed,
    ProjectFailed,
    AudioFailed,
    SaveGameFailed,
    PlayerDataFailed,
    ScreenshotFailed,
};

struct EngineError
{
    EngineErrorCode code;
    std::string message;
};

[[nodiscard]] auto describe(const EngineError& error) -> std::string;

/// @brief What a game sees of the engine (the glossary's Game context): the engine passes itself as one to the game's
///        onStartup and setupWorld (GameModule, Engine::start). It grows only when a game needs more. Scripts get
///        none: they change scenes and quit through their own members (loadScene, scene, quit).
/// @note A game that wants its own passes imports aegis.engine in one file and, from onStartup, casts its context to
///       the Engine it is (`static_cast<Engine&>(context)`) to reach the render API (Engine::setGraphBuild).
class GameContext
{
public:
    GameContext(const GameContext&) = delete;
    GameContext(GameContext&&) = delete;

    auto operator=(const GameContext&) -> GameContext& = delete;
    auto operator=(GameContext&&) -> GameContext& = delete;

    /// @brief The main world: scenes load into it (loadScene). It exists for the engine's lifetime.
    [[nodiscard]] virtual auto world() -> world::World& = 0;
    /// @brief Finds assets by path and loads them by ID.
    [[nodiscard]] virtual auto assets() -> AssetLibrary& = 0;
    /// @brief The registered components and scripts, the built-in ones and the game's (GameModule::registerTypes).
    [[nodiscard]] virtual auto types() -> reflect::TypeRegistry& = 0;
    /// @brief The game's state (scripting::registerGameState): its data that outlives its scenes, which every world
    ///        shares. It exists once the game's types are registered, so setupWorld and onStartup can use it. A play in
    ///        the editor starts from the defaults (Engine::beginPlay): give start values as the members' defaults, not in
    ///        onStartup, which runs once. Player data in it (scripting::registerPlayerData) was read from its files by
    ///        then: scripting::GameState::playerDataRead tells whether the player had one.
    [[nodiscard]] virtual auto gameState() -> scripting::GameState& = 0;
    /// @brief The audio every world plays through.
    [[nodiscard]] virtual auto audio() -> audio::AudioEngine& = 0;

    /// @brief Replaces the main world's entities with a scene from a description. The assets it requested load in the
    ///        background, as for the scene file overload. It begins with its next update.
    /// @tparam T Description of the scene (Derived from SceneDescription)
    template<SceneDescriptionDerived T, typename... Args>
    void loadScene(Args&&... args)
    {
        buildScene([&args...](SceneContext& context) {
            T description{ std::forward<Args>(args)... };
            description.initialize(context);
        });
    }

    /// @brief Replaces the main world's entities with the scene file 'scene': its entities with the IDs, components
    ///        and scripts the file gives them. Register the game's types first. It returns once the entities exist:
    ///        the assets they reference are requested and publish at the frame's safe point as they finish, and until
    ///        then their users skip them. The world begins with its next update.
    /// @return EngineErrorCode::SceneFailed, naming the file and line, if the file does not load; the world is
    ///         then empty.
    [[nodiscard]] virtual auto loadScene(assets::AssetId scene) -> std::expected<void, EngineError> = 0;

    /// @brief Ends the run after this frame.
    virtual void quit() = 0;

protected:
    GameContext() = default;
    ~GameContext() = default;

    /// @brief The scene-from-a-description loadScene's: empties the main world, calls 'initialize' with it, then
    ///        releases the assets nothing holds any more (after the new scene's requests, so the ones it shares stay).
    virtual void buildScene(const std::function<void(SceneContext& context)>& initialize) = 0;
};

/// @brief A game as the launcher sees it. AEGIS_GAME_MODULE (`aegis/launch/game_module.h`) defines the one
///        function that returns it; the launcher (`<Game>`, `<Game>-Editor` and `<Game>-Cook`, see aegis_add_game) hands it
///        to runGame (or, in the editor flavor, editor::runGame), which starts it in the engine (Engine::start), or in the
///        cook flavor to runCook, which only registers its types.
struct GameModule
{
    /// @brief The game's name, also the window title.
    std::string_view name;
    /// @brief The scene file the engine loads after onStartup (Engine::start), by its path in the project; empty for
    ///        none. --scene replaces it.
    std::string_view startupScene;
    /// @brief Lists the game's components, scripts, game state and player data, one call each:
    ///        `types.script<Door>("Door");`. They join the engine's types. A wrong one ends the start with its error
    ///        (registerGameTypes). Null for none.
    void (*registerTypes)(GameTypes& types){ nullptr };
    /// @brief Adds the game's systems to each world, after the engine's; null for none.
    auto (*setupWorld)(GameContext& context, world::World& world) -> void{ nullptr };
    /// @brief Runs once the engine is created, the types are registered and the shell exists (Engine::start), e.g. to
    ///        set the game's passes; null for none. An error stops the start: InvalidArguments makes the launcher return
    ///        exitUsage, any other exitFailure.
    auto (*onStartup)(GameContext& context) -> std::expected<void, EngineError>{ nullptr };
};

/// @brief The runtime flavor's launcher: parses the command line, creates the engine with its GameShell and runs 'game'
///        in it, after its types, its onStartup and its startup scene (or the scene --scene names). 'configuredProject'
///        is the project folder compiled in (AEGIS_GAME_PROJECT_DIR, in every build but Shipping), empty for none:
///        --project and `project/` beside the executable come first. 'importer' imports the project's sources on an import cache
///        miss (assets::importer() from aegis.assets.importers; the launcher's main passes it). `--pak <file>` runs the
///        game on that cooked pak instead of the project (LaunchFlavor::pak), unless 'shipped'. With 'shipped' it
///        runs the shipped game instead, on the pak beside the executable (LaunchFlavor::shipped), and 'importer' and
///        'configuredProject' go unused: the launcher's main passes it in a Shipping build, with null and nothing.
/// @return The exit code for main (exitSuccess, exitFailure or exitUsage, see aegis.engine).
[[nodiscard]] auto runGame(const GameModule& game, int argc, char** argv, const std::filesystem::path& configuredProject,
    const assets::Importer* importer, bool shipped) -> int;

/// @brief The cook flavor's launcher (`<Game>-Cook <pak>`): writes the game's pak, every asset its scenes reach, and
///        exits, with no window, device or editor. 'configuredProject' and 'importer' are runGame's, but this flavor has
///        both in a Shipping build too. `--project <dir>` names another project, `--content <dir>` the engine content.
/// @return The exit code for main (exitSuccess, exitFailure or exitUsage, see aegis.engine).
[[nodiscard]] auto runCook(const GameModule& game, int argc, char** argv, const std::filesystem::path& configuredProject,
    const assets::Importer* importer) -> int;
}
