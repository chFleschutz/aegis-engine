// aegis.engine: the engine as the launcher, the editor and the tests see it: Engine, its shells and how it presents
// a frame. It re-exports aegis.game, what a game sees of it (GameContext, which Engine implements).
export module aegis.engine;

import std;
export import aegis.assets;
export import aegis.game;
import aegis.serialize;
import aegis.math;
import aegis.platform;
import aegis.project_file;
import aegis.render_graph;
import aegis.render_passes;
import aegis.renderer;
import aegis.rhi;
import aegis.ui.render;

export import :camera_cuts;
export import :input_capture;

namespace aegis
{
class CanvasFrameBuilder; // The engine's own (:canvas_frames)
class FrameLimiter;       // The engine's own (:frame_limiter)
struct FrameTimer;        // The engine's own (:frame_timer)
class InputRouter;        // The engine's own (:input_router)
class PlayerStore;        // The engine's own (:player_store)
class WorldHost;          // The engine's own (:world_host)
}

export namespace aegis
{
class Presentation;

/// @brief A command-line option parseArgs leaves to the shell: its name as typed ("--editor-select") and the token after
///        it, unless that starts with "--".
struct ShellOption
{
    std::string name;
    std::optional<std::string> value;

    auto operator==(const ShellOption&) const -> bool = default;
};

/// @brief One option in the help text: its name with its argument ("--frames <n>") and what it does, a line break
///        (a newline) between the lines of a long description.
struct OptionHelp
{
    std::string_view name;
    std::string_view description;
};

/// @brief How the app starts: a window or an offscreen target, and when it stops.
struct AppDesc
{
    std::string title{ "Aegis" };
    /// @brief Window size, or the size of the offscreen target when headless.
    std::uint32_t width{ 1920 };
    std::uint32_t height{ 1080 };
    /// @brief No window, input or UI: frames render to an offscreen target and the run ends by itself.
    bool headless{ false };
    /// @brief How the window shows the frames at the start, whatever the player's settings say
    ///        (EngineStart::playerSettings); a surface without the mode gets Fifo. None: the player's settings, or Mailbox
    ///        where they don't apply. Headless, nothing.
    std::optional<rhi::PresentMode> presentMode;
    /// @brief The most frames per second a windowed run renders, 0 for no limit: run() waits at the end of a frame that
    ///        took less than its share of the second (frameLimitWait). It is the start's, 0 too, whatever the player's
    ///        settings say. None: the player's settings, or no limit where they don't apply. Headless, nothing.
    std::optional<std::uint32_t> frameLimit;
    /// @brief Frames to render before run() returns; 0 runs until the window is closed (headless: 600).
    std::uint32_t frames{ 0 };
    /// @brief Headless: save the last frame here as PNG.
    std::string screenshot;
    /// @brief Engine::start waits for every requested asset (Engine::waitForAssets) before and after the shell's onStartup,
    ///        so the shell sees the startup scene whole and the first frame shows it: what the game's launcher sets for --headless, so a
    ///        headless game run, a smoke test or a reference image, renders the same frames every time. Each frame then
    ///        also waits for the pipelines its draw batches need (render_passes::PipelineLibrary::setWaitForCreations),
    ///        so a material changed or an instance added mid-run draws from the next frame, and a scene change a script
    ///        asked for (scripting::Script::loadScene) waits for the new scene's assets. Off, the frames draw while
    ///        the assets arrive and their pipelines are created on jobs (aegis-test's checks
    ///        late-ready and reset-during-load need them late).
    bool waitForStartupAssets{ false };
    /// @brief With a shell's views: the screenshot shows each view's target only, not the window's whole frame
    ///        with the shell's UI over it. One view's goes to 'screenshot'; with several, each view's goes next to it,
    ///        named after the view (`shot-Play.png` for `shot.png`).
    bool screenshotView{ false };
    /// @brief Write one CSV row per rendered frame to this file, windowed and headless alike: the frame's interval and
    ///        how long each of run()'s phases took (FrameTimer). Empty: no clock is read for it.
    std::filesystem::path frameTimes;
    /// @brief GPU-driven rendering (mesh shaders) where the device supports it; false renders CPU-driven.
    bool gpuDriven{ true };
    /// @brief Keep the Vulkan pipeline cache in 'pipelineCacheFolder' across runs: read after the device is
    ///        created, written back at shutdown, so a later run creates its pipelines faster. aegis-test turns it off,
    ///        so device tests don't depend on what earlier runs compiled: the folder is then ignored.
    bool pipelineCache{ true };
    /// @brief Where the pipeline cache is kept; empty keeps none. The launcher names it: `paths::cache()/pipelines` for
    ///        a development run (useDevelopmentProject) and a --pak run (LaunchFlavor::pak),
    ///        `paths::userCache(game)/pipelines` for a shipped game. The editor and aegis-test of a Shipping build are
    ///        development runs: they keep the cache wherever paths::cache() names a folder.
    std::filesystem::path pipelineCacheFolder;
    /// @brief The project folder the assets come from, its index kept in `<project>/.aegis`; empty for
    ///        the samples (paths::project()). A game's launcher fills it in through paths::locate.
    std::filesystem::path project;
    /// @brief The engine content folder the asset store reads; empty for paths::content(). Only the cook sets it
    ///        (cookMain's --content): the editor's fonts come from paths::content() whatever it says.
    std::filesystem::path engineContent;
    /// @brief Where save games, player data and the player's input bindings go (`<slot>.save`, `<type>.json`,
    ///        `input.json`); empty saves nowhere (Engine::saveGame and savePlayerData fail, player data starts with its
    ///        defaults and the input with the project's bindings). The launcher names it: `paths::saved(project)` for a
    ///        development run (useDevelopmentProject), `saved/` beside the pak for a --pak run (LaunchFlavor::pak),
    ///        `paths::userData(game)/saves` for a shipped game. The editor and aegis-test of a Shipping build are
    ///        development runs: they save into their project.
    std::filesystem::path saveFolder;
    /// @brief Opens the store the assets load from, given the folders the engine picks for 'project'
    ///        (AssetLibrary::Sources): openProjectStore in development. Required: Engine::create fails without one.
    AssetStoreFactory assetStore;
    /// @brief The project's settings (input map, collision layers, icon, window title), as the launcher read them
    ///        (loadProjectFile); the default is what a folder without a project file gives.
    ProjectFile projectFile;
    /// @brief The scene file the launcher starts with, by its path in the project's content/ folder ("scenes/sponza.scene");
    ///        empty for the game's own (GameModule::startupScene).
    std::string scene;
    /// @brief An asset ID: print the import cache entry of that model, mesh of a model, texture or environment
    ///        instead of running (see dumpAsset).
    std::string dumpAsset;
    /// @brief --help: print the help text (helpText) instead of running.
    bool help{ false };
    /// @brief The options parseArgs doesn't know, in their order: the shell's to read in Shell::onStartup (the editor's
    ///        --editor-* options). The runtime's GameShell rejects any.
    std::vector<ShellOption> shellOptions;
};

/// @brief What 'main' returns: run() succeeded, run() or Engine::create failed (an error, a failed
///        screenshot or a validation error), or the command line was wrong. 'aegis-test' uses the same codes.
inline constexpr int exitSuccess{ 0 };
inline constexpr int exitFailure{ 1 };
inline constexpr int exitUsage{ 2 };

/// @brief Reads --help, --headless, --frames <n>, --screenshot <png>, --frame-times <csv>, --width <n>, --height <n>,
///        --present-mode <mailbox|fifo|immediate>, --frame-limit <fps>, --project <dir>, --scene <path> and --dump-asset <id>; the first argument (the program name) is skipped. Any other `--name`
///        goes to AppDesc::shellOptions, with the next token as its value unless that starts with "--". A headless run
///        without --frames stops after 600 frames, and waits for its startup assets (AppDesc::waitForStartupAssets).
[[nodiscard]] auto parseArgs(std::span<const char* const> args) -> std::expected<AppDesc, EngineError>;

/// @brief The same for main's argc and argv.
[[nodiscard]] auto parseArgs(int argc, char** argv) -> std::expected<AppDesc, EngineError>;

/// @brief The --help text, laid out like clang-format's: OVERVIEW, USAGE naming 'program', then OPTIONS, parseArgs's
///        but --project and --dump-asset, and 'shellOptions' (the shell's, such as editor::optionsHelp, and those the
///        launcher adds for its flavor) sorted by name, each description in one column.
[[nodiscard]] auto helpText(std::string_view program, std::string_view overview, std::span<const OptionHelp> shellOptions = {}) -> std::string;

/// @brief What follows a command-line error: a pointer to 'program' --help.
[[nodiscard]] auto tryHelp(std::string_view program) -> std::string;

/// @brief For a shell that takes no options (GameShell): EngineErrorCode::InvalidArguments naming the first one, if any.
[[nodiscard]] auto rejectShellOptions(std::span<const ShellOption> options) -> std::expected<void, EngineError>;

/// @brief The import cache entry of the asset AppDesc::dumpAsset names, as text (assets::ProjectStore::dump): a model file's entry, one mesh blob of it for the ID of a model's mesh, or the texture entry
///        of a texture or environment file or of a model's embedded texture. Reads the project's asset index; needs
///        no device.
/// @return EngineErrorCode::InvalidArguments for a malformed ID, EngineErrorCode::AssetsFailed for an unknown ID, an
///         asset that is not cached (only models, their meshes and textures, and environments are) or one without an
///         entry yet.
[[nodiscard]] auto dumpAsset(const AppDesc& desc) -> std::expected<std::string, EngineError>;

/// @brief What a launcher gives a development run: the development store (openProjectStore, with 'importer') as
///        AppDesc::assetStore, and AppDesc::project's project file (paths::project()'s for an empty one) as
///        AppDesc::projectFile. Also where the run keeps its files, each unless the launcher named one already:
///        AppDesc::saveFolder is the project's `paths::saved` and AppDesc::pipelineCacheFolder
///        `paths::cache()/pipelines`, in every build type. A folder whose base is unknown stays empty, so the run keeps
///        nothing there: only a Shipping build knows no paths::project() or paths::cache(), unless AEGIS_PROJECT_DIR
///        or AEGIS_CACHE_DIR names it.
/// @return EngineErrorCode::ProjectFailed for a project file that cannot be read.
[[nodiscard]] auto useDevelopmentProject(AppDesc& desc, const assets::Importer* importer) -> std::expected<void, EngineError>;

/// @brief Registers the engine's components, scripts and UI controls in 'types' and validates them: what Engine::create
///        gives Engine::types() before the game's (GameModule::registerTypes). Needs no device, so the cook (cookMain)
///        reads scene files with it on a machine without a GPU.
[[nodiscard]] auto registerEngineTypes(reflect::TypeRegistry& types) -> std::expected<void, reflect::Error>;

/// @brief Registers the game's components and scripts in 'types' (GameModule::registerTypes; nothing without it), then
///        validates them: what Engine::start and the cook (cookGame) do after the engine's (registerEngineTypes).
/// @return EngineErrorCode::TypesFailed, naming the game, the type and the cause: the first error of GameTypes::status,
///         else of TypeRegistry::validate.
[[nodiscard]] auto registerGameTypes(reflect::TypeRegistry& types, const GameModule& game) -> std::expected<void, EngineError>;

class Engine;

/// @brief What the game doesn't see this frame: what the shell keeps ('shell') and what the canvases consumed when
///        they last took input ('canvases'), the pointer as the mouse. A canvas with the text focus
///        (CanvasInputResult::textFocus) captures the typing (InputCapture::text). Otherwise the keys a canvas with the
///        focus reads become their platform keys: Tab with both Shift keys, Enter with KeyPadEnter, Space, the arrows,
///        Home, End, PageUp, PageDown, Backspace and Delete, and for a command (ui::InputKey::SelectAll, Copy, Cut) its
///        letter key (A, C, X) with both Control keys.
[[nodiscard]] auto withCanvasCapture(InputCapture shell, const CanvasInputResult& canvases) -> InputCapture;

/// @brief The canvases' input of a frame from the platform's 'state', with the pointer at 'cursor' and the engine's
///        clock at 'time' (seconds, ui::InputFrame::time), with the wheel's turn and the typed text. Tab, the arrows,
///        PageUp, PageDown, Backspace and Delete count as pressed when they went down or repeated this frame, so
///        holding them keeps moving the focus or a Slider; Enter, Space, Escape, Home and End only when they went down.
///        A, C and X going down with a Control key held and no Alt key (AltGr is Control with Alt on Windows, and types
///        a character) are the commands SelectAll, Copy and Cut; V going down so sets the paste to what 'clipboard'
///        returns, which is called then only (none without one). The letters are the keys at their US positions, not
///        the layout's.
[[nodiscard]] auto canvasInputFrame(const platform::InputState& state, std::optional<math::Float2> cursor, double time, const std::function<std::string()>& clipboard = {})
    -> ui::InputFrame;

/// @brief A frame given through Engine::feedCanvasInput as the canvases take it: at the engine's 'time', as a frame from
///        the platform is, whatever the frame's own.
[[nodiscard]] auto fedCanvasFrame(ui::InputFrame frame, double time) -> ui::InputFrame;

/// @brief How long a frame that has taken 'elapsed' so far still waits under a limit of 'frameLimit' frames per second
///        (AppDesc::frameLimit): the rest of its share of the second; zero without a limit (0) and after a longer frame.
[[nodiscard]] auto frameLimitWait(std::uint32_t frameLimit, std::chrono::nanoseconds elapsed) -> std::chrono::nanoseconds;

/// @brief How the window shows the game: what the player's settings mean to the window, the renderer and run()'s loop.
struct DisplaySettings
{
    platform::WindowMode windowMode{ platform::WindowMode::Windowed };
    rhi::PresentMode presentMode{ rhi::PresentMode::Mailbox };
    std::uint32_t frameLimit{ 0 };

    auto operator==(const DisplaySettings&) const -> bool = default;
};

/// @brief What Engine::applyPlayerSettings applies: with vsync Fifo, without it Immediate.
[[nodiscard]] auto displaySettings(const PlayerSettings& settings) -> DisplaySettings;

/// @brief Each bus's volume (audio::AudioEngine::setBusVolume), indexed by audio::Bus: the square of its slider, which is
///        clamped to [0, 1]. A volume scales the samples, so a slider that is one itself sounds as if most of its travel
///        did nothing.
[[nodiscard]] auto busVolumes(const PlayerSettings& settings) -> std::array<float, 6>;

/// @brief 'display' with the present mode and the frame limit 'desc' gives, if any, in place of its own: what
///        Engine::start applies, so --present-mode and --frame-limit win over the player's file.
[[nodiscard]] auto withCommandLine(DisplaySettings display, const AppDesc& desc) -> DisplaySettings;

/// @brief Changes 'map', the input map in effect, as scripts asked (Script::setActionBindings, setAxisBindings,
///        resetInputBindings), one request after the other; a reset makes it 'project'. A request for a name the map
///        lacks, or with a binding `input.json` can't hold (writeInputBindings), is left out with a warning.
/// @return Whether any request was carried out.
auto applyInputRequests(platform::InputMap& map, const platform::InputMap& project, std::span<const scripting::InputBindingRequests::Request> requests)
    -> bool;

/// @brief The cursor of a headless run: the headless input's ('state', what checks apply events to), taken as pixels of
///        the offscreen target of 'extent' (there is no window to convert screen coordinates); none until a cursor is
///        placed (platform::InputState::hasCursor) and while it is outside the target.
[[nodiscard]] auto headlessCursor(const platform::InputState& state, rhi::Extent2D extent) -> std::optional<math::Float2>;

/// @brief The order the engine lays each canvas's tree out on the main views of 'views': the indices of views() of kind
///        Main that draw the shown world (without one of their own) in the plan's order, with the one named 'gameView' last. A canvas keeps one tree, so the rectangles it
///        keeps are those of the view laid out last, which input reads (routeCanvasInput): the game view's. An empty
///        'gameView', or one the plan lacks, keeps the plan's order.
[[nodiscard]] auto canvasLayoutOrder(const render_passes::ViewPlan& views, std::string_view gameView) -> std::vector<std::uint32_t>;

/// @brief What a shell renders the world through instead of the window: a camera, and a target of its own size. One that
///        names a world is a view with a world of its own: it draws that world beside the shown one, a preview's say.
struct RenderView
{
    using Camera = render_passes::FrameScene::Camera;

    /// @brief Names the view's resources in the frame graph (its scope, render_graph::scopedName): its image is
    ///        "<name>/Final". Unique among the shell's views, without a '/'; empty is render_passes::names::mainView.
    std::string name;
    /// @brief Replaces the world's main camera this frame; none renders through the main camera of the world it draws.
    std::optional<Camera> camera;
    /// @brief The target's size, apart from the window's; at least 1x1. The scene renders into the view's "Final" at
    ///        this size, and the window shows only the UI.
    rhi::Extent2D extent;
    /// @brief The world the view draws, one of the engine's (Engine::createWorld), as its last update left it, whether or
    ///        not it updates this frame; none: the world that renders (ShellReply::render). Each world is drawn in one
    ///        place at most: the engine asserts that it is neither the world that renders nor another view's.
    ///
    ///        Such a view gets the engine's scene passes and that world's visible canvases, whatever
    ///        ShellReply::shownCanvases says, but neither the game's passes (Engine::setGraphBuild) nor the shell's
    ///        (Shell::buildGraph). It has no shadow views, so it is lit unshadowed, and its passes read settings of
    ///        their own (Presentation), at the defaults: the main views' view modes and switches leave it alone. Its
    ///        canvases take no input.
    world::World* world{ nullptr };
};

/// @brief A view the frame graph renders into a target of its own this frame (ShellReply::renderViews).
struct ViewTarget
{
    std::string name;
    rhi::Extent2D extent;
    /// @brief The view's image in the frame graph: "<name>/Final", in a state the UI can show (Presentation::uiTexture).
    render_graph::ResourceId final;
    /// @brief The graph renders it with a world of its own (RenderView::world), which each frame's reply names.
    bool ownWorld{ false };
};

/// @brief What the engine shows, for its lifetime: the UI and the frame graph that renders the world and the UI.
///        The UI is the ImGui context and both its backends: the platform one (GLFW) and the Vulkan one
///        (rhi::ImGuiBackend), which no frame-graph rebuild restarts. beginFrame opens the UI's frame after the input
///        was read, endFrame closes it (ImGui::Render) before the frame graph's UI pass records it through the backend.
///        The textures the UI shows are registered with the backend (uiTexture). The frame graph is rebuilt for the
///        shell's views (followViews) and keeps what outlives every rebuild: the frame scene's source, the passes'
///        pipelines and their settings.
class Presentation
{
public:
    /// @brief Declares the frame graph's passes for 'desc' (buildFrameGraph, with the game's passes and the shell's).
    using GraphDeclaration = std::function<void(render_graph::GraphBuilder& graph, const render_passes::DefaultPassesDesc& desc)>;

    struct Desc
    {
        /// @brief Whose input the UI follows through ImGui's GLFW backend; null (headless) draws the UI without
        ///        interaction.
        platform::Window* window{ nullptr };
        const rhi::Context& context;
        rhi::Device& device;
        /// @brief Gives the frame graph its target's format and extent.
        const renderer::Renderer& renderer;
        std::uint32_t framesInFlight;
        /// @brief Whether the frame graph renders GPU-driven (Engine::useGpuDrivenRendering).
        bool gpuDriven;
        /// @brief Where the passes' pipeline library creates the draw batches' pipelines
        ///        (render_passes::PipelineLibrary::startGraphics); null: at once.
        core::JobSystem* jobs{ nullptr };
        GraphDeclaration declare;
    };

    /// @brief Creates the ImGui context and both its backends. The frame graph follows (buildGraph).
    [[nodiscard]] static auto create(const Desc& desc) -> std::expected<std::unique_ptr<Presentation>, EngineError>;

    Presentation(const Presentation&) = delete;
    Presentation(Presentation&&) = delete;
    ~Presentation();

    auto operator=(const Presentation&) -> Presentation& = delete;
    auto operator=(Presentation&&) -> Presentation& = delete;

    /// @brief Opens the UI's frame. Headless, the display is 'extent' and time advances by 'deltaSeconds'.
    void beginFrame(rhi::Extent2D extent, float deltaSeconds);
    /// @brief Ends the UI's frame: its draw data is ready for the UI pass.
    void endFrame();
    /// @brief An ImTextureID showing 'view' (an image of the frame graph, say) with ImGui::Image, valid in this
    ///        frame only: ask again in every frame that shows it. 'filter' is how it is sampled: Linear, or Nearest to
    ///        show the texels as they are.
    /// @note The UI pass samples it: the image must be in a shader read state by then, as a view's "Final" is.
    ///       Its values reach the screen as they are, which suits one holding encoded values, as "Final" does;
    ///       drawLinearImage encodes them.
    [[nodiscard]] auto uiTexture(rhi::ImageViewHandle view, rhi::Filter filter = rhi::Filter::Linear) -> std::uint64_t;
    /// @brief Draws 'view', whose samples are linear colors (a texture of the project, say), encoded for the display,
    ///        into the current ImGui window: from 'min' to 'max' on the screen, blended by its alpha, which stays as it
    ///        is, and clipped as the window's draw list is.
    /// @note 'view' needs ImageUsage::Sampled, and its image the state uiTexture asks for.
    [[nodiscard]] auto drawLinearImage(rhi::ImageViewHandle view, rhi::Filter filter, math::Float2 min, math::Float2 max)
        -> std::expected<void, EngineError>;

    /// @brief Replaces the frame graph with one rendering the main camera onto the renderer's target, or, with
    ///        'views' (the shell's), each of them into a target of its own, and keeps 'graphRevision' (the shell's,
    ///        ShellReply::graphRevision) as the one it was built for. Frames in flight must have finished.
    [[nodiscard]] auto buildGraph(const std::vector<RenderView>& views, std::uint64_t graphRevision) -> std::expected<void, EngineError>;
    /// @brief Follows the shell's views and graph revision (ShellReply::graphRevision) of the last frame: rebuilds the
    ///        frame graph when the views' names, which of them have a world of their own or the revision changed since the
    ///        last build, else resizes the views whose extent changed. Which world a view names changes nothing here. Waits for the frames in flight first; nothing changed, it does nothing.
    [[nodiscard]] auto followViews(const std::vector<RenderView>& views, std::uint64_t graphRevision) -> std::expected<void, EngineError>;
    /// @brief Sizes every main view's "DirectionalShadowMap" for the frame's directional light 'light'
    ///        (render_passes::directionalShadowMapSize), if that changed since the last frame: waits for the frames in
    ///        flight and recreates those textures alone, keeping the graph and its passes. A new graph starts with
    ///        maxShadowCascades layers. Call once the frame scene is built and before the graph is prepared.
    [[nodiscard]] auto followLight(const std::optional<render_passes::FrameScene::DirectionalLight>& light)
        -> std::expected<void, EngineError>;
    /// @brief Sizes "ShadowAtlas" for 'scene', whose shadow views have their cameras (render_passes::shadowAtlasSize),
    ///        if that changed since the last frame: waits for the frames in flight and recreates that texture alone,
    ///        keeping the graph and its passes. A new graph starts with it at shadowAtlasExtent. Call once the frame
    ///        scene is built and before the graph is prepared.
    [[nodiscard]] auto followShadowAtlas(const render_passes::FrameScene& scene) -> std::expected<void, EngineError>;
    /// @brief Follows the renderer's resized target, unless the graph renders into views of its own. The renderer
    ///        waited for the frames in flight.
    [[nodiscard]] auto targetResized() -> std::expected<void, EngineError>;

    /// @brief The frame graph; buildGraph must have run.
    [[nodiscard]] auto frameGraph() -> render_graph::FrameGraph& { return *m_frameGraph; }
    /// @brief How many frame graphs were built (buildGraph, and followViews' rebuilds): what a check counts, a
    ///        rebuild costing a wait for the GPU and a long frame.
    [[nodiscard]] auto graphBuilds() const -> std::uint32_t { return m_graphBuilds; }
    /// @brief The views the frame graph renders into targets of their own; none: onto the renderer's target.
    [[nodiscard]] auto views() const -> const std::vector<ViewTarget>& { return m_views; }
    /// @brief The views the frame graph renders: views() at their current extents, with their shadow views. The frame
    ///        scene takes its views from it too (render_passes::ViewPlan::sceneViews).
    [[nodiscard]] auto viewPlan() const -> const render_passes::ViewPlan& { return m_viewPlan; }
    /// @brief Where the passes read the frame scene: bind each frame's before the graph records it.
    [[nodiscard]] auto frameScene() -> render_passes::FrameSceneSource& { return m_frameScene; }
    /// @brief The same for the view at 'view' of views(), which has a world of its own (ViewTarget::ownWorld): its passes
    ///        read that world's frame scene here. It lasts as long as the frame graph.
    [[nodiscard]] auto ownFrameScene(std::uint32_t view) -> render_passes::FrameSceneSource& { return m_ownFrameScenes.at(view); }
    /// @brief The passes' pipelines and BRDF LUT, which every frame graph shares.
    [[nodiscard]] auto pipelines() const -> const render_passes::PipelineLibrary& { return *m_pipelines; }
    [[nodiscard]] auto pipelines() -> render_passes::PipelineLibrary& { return *m_pipelines; }
    /// @brief Where the canvas passes read the frame's canvases: bind each frame's before the graph prepares.
    [[nodiscard]] auto canvasSource() -> ui::CanvasSource& { return m_canvasSource; }
    /// @brief The images of the glyph atlases the canvas passes draw with, which every view's pass shares.
    [[nodiscard]] auto glyphAtlases() -> ui::GlyphAtlasImages& { return m_glyphAtlases; }

private:
    struct Textures; // The registrations, kept out of this interface

    explicit Presentation(const Desc& desc);

    /// @brief buildGraph for the shell's views as targets (viewTargets).
    [[nodiscard]] auto build(std::vector<ViewTarget> views, std::uint64_t graphRevision) -> std::expected<void, EngineError>;

    /// @brief Releases every texture uiTexture handed out, before the views the UI shows are recreated. The GPU is idle.
    void releaseTextures();
    /// @brief Releases what uiTexture handed out for 'views' alone, before they are recreated. The GPU is idle.
    void releaseTextures(std::span<const rhi::ImageViewHandle> views);

    rhi::Device* m_device;
    const renderer::Renderer* m_renderer;
    bool m_gpuDriven;
    GraphDeclaration m_declare;
    // The destructor ends what goes through ImGui (the frame graph's UI pass, the textures, the backends) before
    // the ImGui context.
    bool m_glfw{ false }; // ImGui's GLFW backend is initialized
    std::unique_ptr<rhi::ImGuiBackend> m_backend;
    std::unique_ptr<Textures> m_textures;
    // What the frame graph reads, which outlives every graph: a rebuild creates no pipelines and keeps the settings
    // the renderer panel edits.
    render_passes::FrameSceneSource m_frameScene;
    // The canvases each frame binds, and the glyph atlases' images, which every view's canvas pass shares
    ui::CanvasSource m_canvasSource;
    ui::GlyphAtlasImages m_glyphAtlases;
    // Goes before the job system its creations run on (Engine's m_jobs)
    std::unique_ptr<render_passes::PipelineLibrary> m_pipelines;
    render_passes::RenderSettings m_renderSettings;
    // The settings all views with a world of their own read, so what is set for the main views leaves them alone
    render_passes::RenderSettings m_ownWorldSettings;
    // Per view with a world of its own, by its index in m_views: the source its passes read, made with their graph
    std::map<std::uint32_t, render_passes::FrameSceneSource> m_ownFrameScenes;
    std::unique_ptr<render_graph::FrameGraph> m_frameGraph;
    std::vector<ViewTarget> m_views;
    // The shell's graph revision (ShellReply::graphRevision) the frame graph was last built for, beside its views.
    std::uint64_t m_graphRevision{ 0 };
    std::uint32_t m_graphBuilds{ 0 }; // graphBuilds()
    render_passes::ViewPlan m_viewPlan;
    // The size of each main view's "DirectionalShadowMap", which followLight gives the light's (all main views share it).
    render_passes::ShadowMapSize m_shadowMapSize;
    // The extent of "ShadowAtlas", which followShadowAtlas gives the frame's spot and point shadow views'.
    rhi::Extent2D m_shadowAtlasExtent{ render_passes::shadowAtlasExtent };
};

/// @brief What the shell tells the engine about one frame (its shell reply): which worlds update and which one renders,
///        who receives input, where the game's cursor is, which canvases show, which views render and the revision of
///        the passes the shell declares. Each frame's starts from these defaults and the shell fills it in onFrame
///        (FrameContext::reply); the first frame's comes from Shell::onStartup. The engine reads the last frame's
///        before onFrame (the capture at the frame's start, the views and graph revision the frame graph follows) and
///        this frame's after it. A skipped frame (a minimized window) runs no shell and keeps the last.
struct ShellReply
{
    /// @brief A world the shell updates this frame, and how (FrameContext::update).
    struct WorldUpdate
    {
        world::World* world;
        world::UpdateMode mode;
    };

    /// @brief The worlds that update this frame, each once; the others stand still. None by default.
    std::vector<WorldUpdate> updates;
    /// @brief The world that renders this frame (FrameContext::render), in every view that names none of its own
    ///        (RenderView::world); none: the main world. Every world's spatial sounds are heard from its main camera.
    world::World* render{ nullptr };
    /// @brief The input the game doesn't see: after onFrame, before the worlds update, so a shortcut the UI ran this
    ///        frame keeps its key from the game, and (with a window) at the next frame's start, before the input is
    ///        read. None by default.
    InputCapture capture;
    /// @brief The cursor in the pixels of the view that shows the game, which the canvases of the shown world take
    ///        their pointer from; none when the game has no pointer (the default).
    std::optional<math::Float2> gameCursor;
    /// @brief Which of the shown world's canvases draw this frame (the visible ones by default). The others are neither
    ///        laid out nor drawn, so give them no input meanwhile (EditorShell filters them only in edit mode, where
    ///        canvases get no input).
    CanvasFilter shownCanvases;
    /// @brief The views to render, each into a target of its own; none (the default) renders the main camera onto the
    ///        window (or, headless, the offscreen target). The cameras follow this frame's after onFrame; the frame
    ///        graph follows them at the next frame's start, rebuilt when the list of view names changes or a view gets or
    ///        loses a world of its own (RenderView::world), and resized when a view's extent changes. Which world a view
    ///        names takes effect this frame, as its camera does. So a change of the views the UI makes reaches the graph a frame later, and
    ///        the graph's textures the UI shows stay valid until they are drawn. Keep an extent steady while a panel
    ///        is being dragged.
    std::vector<RenderView> renderViews;
    /// @brief The revision of what the shell's buildGraph declares: a counter the shell steps when the state its passes
    ///        depend on changes (which texture the editor inspects, say), and sets in every reply, onStartup's too. The
    ///        frame graph follows it with the views: rebuilt at the next frame's start when it differs from the one
    ///        the graph was last built for (a change of both rebuilds once), so setting the same value every frame
    ///        never rebuilds. A shell whose passes depend on nothing leaves it at 0. A rebuild makes every persistent
    ///        texture fresh, as a change of the views does.
    std::uint64_t graphRevision{ 0 };
};

/// @brief What a shell gets at the frame's safe point: input has been read and the ImGui frame is open,
///        and no world is being updated or rendered, so the shell can read and write the worlds directly. Here it
///        also replies what the frame does (reply), such as which worlds update this frame (update) and which one
///        renders (render).
struct FrameContext
{
    /// @brief The engine, which creates and destroys worlds (Engine::createWorld).
    Engine& engine;
    /// @brief The engine's main world (Engine::world), which scenes load into.
    world::World& world;
    /// @brief The game's and the engine's registered components and scripts (Engine::types)
    const reflect::TypeRegistry& types;
    /// @brief Loads the assets the UI assigns (AssetLibrary::resolve) and names them through its database
    AssetLibrary& assets;
    /// @brief Read-only introspection: the passes, their resources and timings. It stays as it is until the
    ///        frame has rendered, so its textures can be shown in the UI (Presentation::uiTexture).
    render_graph::FrameGraph& frameGraph;
    /// @brief The views the frame graph renders this frame (the last frame's ShellReply::renderViews), in that order; empty when
    ///        it renders onto the window. Only their images are in a state the UI can show.
    std::span<const ViewTarget> views;
    Presentation& presentation;
    const renderer::Renderer& renderer;
    /// @brief The time since the last frame, which the UI runs by; each world updates by its own (World::clock).
    float deltaSeconds;
    /// @brief Whether a canvas of the shown world had the text focus (ui::InputResult::textFocus) when the canvases took
    ///        the last frame's input: the shell runs before this frame's canvases. False when they took none then. A
    ///        shell that runs shortcuts beside a playing game leaves the typing to the game's text field while it is set.
    bool canvasTextFocus;
    /// @brief This frame's reply, at the defaults until the shell fills it; update and render write into it.
    ShellReply& reply;

    /// @brief Updates 'world', one of the engine's, in 'mode' this frame, by its own clock, once onFrame has returned
    ///        (so this frame's edits show). A world begins with its first update. A world the shell doesn't update
    ///        stays as it is, and its clock stands still. A second call for the same world replaces the mode.
    void update(world::World& world, world::UpdateMode mode);
    /// @brief Renders 'world', one of the engine's, this frame instead of the main world, as its last update left it.
    void render(world::World& world);
    /// @brief The instances of 'world', one of the engine's, as they were last rendered: a world that hasn't rendered
    ///        since it changed shows its earlier instances.
    [[nodiscard]] auto instances(const world::World& world) const -> const render_passes::InstanceStore&;
};

/// @brief Decides, each frame, what the app shows around the game: its UI, which worlds update and render and
///        who gets the input. The launcher picks it: the runtime keeps GameShell (the default), the editor
///        flavor installs editor::EditorShell. Engine::start creates it (EngineStart::createShell).
class Shell
{
public:
    Shell() = default;
    Shell(const Shell&) = delete;
    Shell(Shell&&) = delete;
    virtual ~Shell() = default;

    auto operator=(const Shell&) -> Shell& = delete;
    auto operator=(Shell&&) -> Shell& = delete;

    /// @brief Runs once, at the end of Engine::start: after the game's types, its onStartup and the startup scene
    ///        (Engine::startupScene) have loaded, and before run() builds the frame graph (buildGraph). Reads the shell's
    ///        options (AppDesc::shellOptions); EngineErrorCode::InvalidArguments for an unknown or malformed one makes
    ///        the launcher return exitUsage. 'first' is the reply the first frame reads before its onFrame (the views
    ///        run() builds the frame graph with, the capture), at the defaults unless the shell fills it.
    virtual auto onStartup(Engine& engine, ShellReply& first) -> std::expected<void, EngineError> { return {}; }
    /// @brief The safe point, once per frame: build the UI, apply edits, update the worlds that should (Play runs the
    ///        game, Edit only the systems that opt in) and reply what the frame does (FrameContext::reply).
    virtual void onFrame(FrameContext& frame) = 0;
    /// @brief Called at the safe point, before onFrame, for each world whose scripts asked to end the game
    ///        (scripting::Script::quit), before the scene changes and save game loads the worlds' scripts asked
    ///        for run. 'frame' is the one onFrame then gets. The default ends the run after this frame (Engine::quit);
    ///        the editor stops play.
    virtual void onQuitRequested(FrameContext& frame, world::World& world);
    /// @brief Asked when the user closes the window: false keeps it open, e.g. to ask about unsaved changes first and
    ///        call Engine::quit once answered.
    [[nodiscard]] virtual auto canClose() -> bool { return true; }
    /// @brief Declares the shell's passes for one main view ('view'), after the game's (Engine::setGraphBuild) and the
    ///        world's debug lines (aegis.debug_draw) and before the game's canvases (ui::CanvasPass) and the output passes (UI, present), so they can draw onto the
    ///        view's "Final" under the game's HUD, as the world does: the editor's overlays in the world, such as its
    ///        render_passes::DebugLinePass. None by default. Runs in each view's scope on every rebuild of the frame
    ///        graph: the reply's views (their names) or its graphRevision changing. Not for a view with a world of its own
    ///        (RenderView::world), as the shell's passes draw things of the shown world. It only declares passes; passes that
    ///        depend on the shell's state need the shell to step ShellReply::graphRevision when that state changes.
    virtual void buildGraph(render_graph::GraphBuilder& graph, const render_passes::DefaultPassesDesc& desc, const render_passes::ViewContext& view) {}
    /// @brief Runs before the engine tears down, while the world, the frame graph and ImGui still exist; only after
    ///        onStartup succeeded.
    virtual void onShutdown() {}
};

/// @brief The runtime: the game plays in the main world and gets all the input, with no UI around it. Its canvases
///        take the window's cursor (Engine::windowCursor).
class GameShell final : public Shell
{
public:
    /// @brief Rejects any shell option: the runtime takes none.
    auto onStartup(Engine& engine, ShellReply& first) -> std::expected<void, EngineError> override;
    /// @brief Plays the main world, its canvases at the window's cursor.
    void onFrame(FrameContext& frame) override;
};

/// @brief Declares the passes that render the scene, in place of the engine's (Engine::setGraphBuild).
using GraphBuild = std::function<void(render_graph::GraphBuilder& graph, const render_passes::DefaultPassesDesc& desc, const render_passes::ViewContext& view)>;

/// @brief What the canvas passes (ui::CanvasPass) draw from: both belong to whoever builds the graph and outlive it.
struct CanvasPassSources
{
    const ui::CanvasSource& source;
    ui::GlyphAtlasImages& atlases;
};

/// @brief Declares the frame graph's passes: render_passes::addDefaultPasses, with each main view's passes, in its
///        scope, the game's ('game', or render_passes::addScenePasses if it is empty), then with 'debugLines' a
///        render_passes::DebugLinePass, "Debug Draw", drawing them, then the shell's (Shell::buildGraph), then with
///        'canvases' a ui::CanvasPass drawing the view's canvases over them all. The debug lines need the view's "Depth"
///        and "CameraData": where the game's passes create only one of them or none, there is no such pass. A view with
///        a world of its own (render_passes::ViewPlan::View::ownWorld) gets addScenePasses and the canvases alone: the
///        game's and the shell's passes and the debug lines are of the shown world. 'debugLines' outlives the graph.
auto buildFrameGraph(render_graph::GraphBuilder& graph, const render_passes::DefaultPassesDesc& desc, const GraphBuild& game,
    Shell& shell, const CanvasPassSources* canvases = nullptr, const render_passes::DebugLines* debugLines = nullptr) -> void;

/// @brief What a launcher flavor puts around the game (launchGame): runGame's, the runtime's, keeps the defaults;
///        editor::runGame installs the editor's shell. A flavor that runs on the project keeps its save games in the
///        project and its pipeline cache in paths::cache() (useDevelopmentProject), in every build type.
struct LaunchFlavor
{
    /// @brief What --help says the executable is.
    std::string overview;
    /// @brief The shell's options, for the help text.
    std::span<const OptionHelp> shellOptions;
    /// @brief Checks the shell's options before the engine starts, so a bad one fails at once (the shell reads them
    ///        again in its onStartup); null rejects any (rejectShellOptions).
    std::function<std::expected<void, EngineError>(std::span<const ShellOption> options)> checkShellOptions;
    /// @brief The shell to install before the game's onStartup (EngineStart::createShell); null keeps GameShell.
    std::function<std::unique_ptr<Shell>()> createShell;
    /// @brief The player's settings apply (EngineStart::playerSettings): to the runtime, not to the editor.
    bool playerSettings{ false };
    /// @brief Accepts `--pak <file>`: run the game as it ships, on that cooked pak (useCookedPak) instead of the
    ///        project, refusing --project and --dump-asset beside it, with save games in `saved/` beside the pak and
    ///        the pipeline cache where a run on the project keeps it (the runtime flavor of every build but Shipping,
    ///        so device tests run the pak with validation on). Without it, --pak is a shell option like any other.
    bool pak{ false };
    /// @brief A shipped game (the runtime flavor of a Shipping build, which links no importer): it runs on the cooked
    ///        pak beside the executable, `<GameModule::name>.pak` (useCookedPak), with no project folder, and refuses
    ///        --project and --dump-asset, which its --help doesn't list.
    bool shipped{ false };
};

/// @brief The launcher of the flavors that run the game (runGame, editor::runGame): parses the command line
///        (printing the help text for --help), locates the project (--project, then `project/` beside the executable, then 'configuredProject'),
///        prints the asset --dump-asset names (without a window or device), or creates the engine on the development
///        store with 'importer' (openProjectStore), or on
///        a cooked pak (useCookedPak) instead of all of that: the one --pak names, for a flavor that takes it, or a
///        shipped flavor's own, beside the executable. It then starts the game with the flavor's shell
///        (Engine::start) and runs the engine. A failure is logged.
/// @return The exit code for main: exitUsage for a bad command line (a shell option among them), exitFailure when the
///         game can't start, else Engine::run's.
[[nodiscard]] auto launchGame(const GameModule& game, int argc, char** argv, const std::filesystem::path& configuredProject,
    const assets::Importer* importer, const LaunchFlavor& flavor) -> int;

/// @brief The cook flavor's launcher (runCook): parses its own command line, `<pak> [--project <dir>] [--content <dir>]
///        [--help]`, locates the project as launchGame does and cooks the game's assets into the pak (docs/asset-system.md
///        "Import cache and cooking"), with no window or device. --content names the engine content folder
///        (AppDesc::engineContent), which a Shipping build has none configured for. A failure is logged.
/// @return The exit code for main: exitUsage for a bad command line, exitFailure when a folder is missing or the cook
///         fails.
[[nodiscard]] auto cookMain(const GameModule& game, int argc, char** argv, const std::filesystem::path& configuredProject,
    const assets::Importer* importer) -> int;

/// @brief The text of a Make-style depfile, which tells a build what the cook of 'target' depends on (cookGame writes it
///        as `<pak>.d`): `<target>:`, then one line per input, in the order given. The paths are written as given, with
///        `/` separators and in UTF-8, escaped as GCC escapes them (a space, `#` and `$`).
[[nodiscard]] auto depfileText(const std::filesystem::path& target, std::span<const std::filesystem::path> inputs) -> std::string;

/// @brief What Engine::start starts: the game, the shell around it and the scene.
struct EngineStart
{
    /// @brief Its types, world setup and onStartup; null for none (a check's own scene).
    const GameModule* game{ nullptr };
    /// @brief Makes the shell, before the game's onStartup; null (or a null shell) keeps GameShell.
    std::function<std::unique_ptr<Shell>(Engine& engine)> createShell;
    /// @brief The scene file to load, by its path in the project, unless AppDesc::scene (--scene) names one; empty for
    ///        the game's (GameModule::startupScene). With none of the three, no scene loads.
    std::string_view scene;
    /// @brief Whether the player's settings (PlayerSettings) apply: at the start, once the game's onStartup ran, and
    ///        whenever a script asks (Script::applyPlayerSettings). They replace a window mode, present mode,
    ///        frame limit or bus volume the onStartup set: a game changes PlayerSettings there instead. Headless, only the
    ///        volumes apply. Off, the run's window, timing and volumes stay its host's, whatever the player's file says
    ///        (the editor, and aegis-test but for the headless --flow).
    ///
    ///        It is also whether the inputs the player bound outlast the run: on, `input.json` in the save folder is laid
    ///        over the project's input map with the player data, before the world setup and onStartup, and written when a
    ///        script changes a binding (Script::setActionBindings). Off, the file is neither read nor written, and
    ///        a change lasts until beginPlay.
    bool playerSettings{ false };
};

/// @brief The engine: the window, the device and the frame graph, the assets and the worlds, and the shell around the
///        game. A game sees it as its GameContext. Engine itself creates the services in order, starts the game and
///        runs each frame's steps in order. Three parts of its own, which no game and no shell sees, hold the input,
///        the player's data and the worlds: InputRouter holds the input the game reads and decides who gets it,
///        PlayerStore the game state, the player data and the player's input bindings, and WorldHost the worlds and
///        what replaces their entities (a scene, a save game, a reset). Its functions for those jobs forward to them.
class Engine final : public GameContext
{
public:
    static constexpr std::uint32_t FRAMES_IN_FLIGHT{ aegis::renderer::Renderer::maxFramesInFlight };

    /// @brief Creates the window (unless headless), the device, renderer and assets. The frame graph follows in run().
    /// @return EngineErrorCode::InvalidArguments without AppDesc::assetStore.
    [[nodiscard]] static auto create(const AppDesc& desc) -> std::expected<std::unique_ptr<Engine>, EngineError>;

    Engine(const Engine&) = delete;
    Engine(Engine&&) = delete;
    ~Engine();

    auto operator=(const Engine&) -> Engine& = delete;
    auto operator=(Engine&&) -> Engine& = delete;

    /// @brief GPU-driven rendering (mesh shaders) when AppDesc asks for it and the device supports it, CPU-driven otherwise.
    [[nodiscard]] auto useGpuDrivenRendering() const -> bool;

    /// @brief The registered components and scripts, the built-in ones included: start() registers the game's
    ///        (GameModule::registerTypes) before it loads the startup scene.
    [[nodiscard]] auto types() -> reflect::TypeRegistry& override { return m_types; }

    /// @brief Starts the game, its shell and its scene, everything before the first frame, in this order: registers the
    ///        game's types (registerGameTypes), creates the game state (gameState), with EngineStart::playerSettings lays
    ///        the player's input bindings over the project's, sets the game's world setup
    ///        (GameModule::setupWorld), creates the shell (EngineStart::createShell), runs the game's onStartup, with
    ///        EngineStart::playerSettings applies the player's settings (withCommandLine), loads
    ///        the scene (AppDesc::scene, else EngineStart::scene, else GameModule::startupScene; none when all three
    ///        are empty), with AppDesc::waitForStartupAssets waits for its assets (waitForAssets), runs the shell's
    ///        onStartup and, with AppDesc::waitForStartupAssets, waits again for what that requested. A null game skips
    ///        its parts. Call it once, after create() and before run(). It logs nothing: the host logs describe() of
    ///        the error.
    /// @return The first step's failure, with what failed before its message: EngineErrorCode::TypesFailed, the game's
    ///         or the shell's onStartup error with its code (InvalidArguments for a bad shell option, which the launcher
    ///         maps to exitUsage), SceneFailed for a scene file the project lacks or one that doesn't load.
    [[nodiscard]] auto start(const EngineStart& start) -> std::expected<void, EngineError>;

    /// @brief The one store of the game's state, the registry context of every world: scene changes and destroyed
    ///        worlds leave it alone, the load of a save game sets what the save game holds of it (loadGame), beginPlay
    ///        resets it. It exists from start() on, once the game's types are registered, with its player data
    ///        (scripting::registerPlayerData) read from the files.
    [[nodiscard]] auto gameState() -> scripting::GameState& override;

    /// @brief Brings back what a new run of the game starts from: every instance of its game state is the default again
    ///        (scripting::GameState::reset). A shell calls it before it creates the world of a new play, so that world's
    ///        setup finds the defaults too; the runtime plays once and needs no call. Player data is read from its files
    ///        again, once what scripts still asked to save is written: a change the last play didn't save is gone. The
    ///        input map is the project's again, unless the player's bindings outlast the run (EngineStart::playerSettings).
    ///        After start(), before run() or at the safe point (Shell::onFrame).
    void beginPlay();

    /// @brief Writes the player data 'type' (scripting::registerPlayerData), as it is now, to its file
    ///        `<type's name>.json` in AppDesc::saveFolder (`<project>/.aegis/saved/` in development,
    ///        `paths::userData(game)/saves/` for a shipped game), the folder created if needed and the file replaced
    ///        atomically: what a script's savePlayerData runs at the next safe point. After start(), on the main thread.
    /// @return EngineErrorCode::PlayerDataFailed without a folder to save in, for a value a file can't hold, or for a file
    ///         that can't be written, which is then as it was.
    [[nodiscard]] auto savePlayerData(const reflect::TypeInfo& type) -> std::expected<void, EngineError>;

    /// @brief The scene file start() loaded; none if it loaded none.
    [[nodiscard]] auto startupScene() const -> std::optional<assets::AssetId> { return m_startupScene; }

    /// @brief Builds the frame graph (buildFrameGraph) and runs until the window closes or AppDesc::frames have
    ///        rendered. start() must have succeeded.
    /// @return An exit code for main: exitSuccess, or exitFailure after a frame graph that fails to compile, a failed
    ///         frame, a failed screenshot or a validation error. The cause is logged.
    /// @note The player data the last update's scripts asked to save, and the inputs they bound, are written before it
    ///       returns, however the run ended.
    [[nodiscard]] auto run() -> int;

    /// @brief The audio every world plays through: a device when windowed, none when headless (the mix advances by
    ///        frame time; see audio::AudioEngine::Desc::device). Its stats count the sounds started and playing.
    [[nodiscard]] auto audio() -> audio::AudioEngine& override { return *m_platform->audio; }

    /// @brief Finds assets by path and loads them by ID.
    [[nodiscard]] auto assets() -> AssetLibrary& override { return *m_assets; }

    /// @brief The passes' pipelines and BRDF LUT, which every frame graph the engine builds shares.
    [[nodiscard]] auto pipelines() const -> const render_passes::PipelineLibrary& { return m_presentation->pipelines(); }

    /// @brief The main world: scenes load into it (loadScene), and it renders unless the shell renders another
    ///        (FrameContext::render). It exists from create() on and is never destroyed.
    [[nodiscard]] auto world() -> world::World& override { return *m_mainWorld; }

    /// @brief A new, empty world beside the main one (a play-in-editor copy, a menu beside a level), with the engine's
    ///        systems and the game's (GameModule::setupWorld), a clock of its own (a fixed step when headless) and instances
    ///        of its own. Fill it before run() or at the safe point (Shell::onFrame); it begins with its first
    ///        update (FrameContext::update).
    [[nodiscard]] auto createWorld() -> world::World&;

    /// @brief Destroys a world createWorld made, with its entities and instances, before run() or at the safe point.
    ///        This frame's update and render of it are dropped: the main world renders instead. So are the views that
    ///        name it (RenderView::world), of this frame's reply and the last.
    ///        Destroy a shown world before replying with a view that names the main one, which would then show twice.
    void destroyWorld(world::World& world);

    /// @brief Replaces the passes that render the scene with the game's: once per main view, on every rebuild of the
    ///        frame graph, it declares the passes that render the view's scene into "Final" (buildFrameGraph); empty for
    ///        the engine's (render_passes::addScenePasses). Shadow views and a main view's "DirectionalShadowMap" always
    ///        get the engine's passes, and so does a view with a world of its own (RenderView::world); a game adds its passes around addScenePasses (calling it itself) or replaces it,
    ///        and keeps no state in it. A game sets it from its onStartup, in a file that imports aegis.engine (see
    ///        GameContext). Set it before run(), which builds the frame graph.
    void setGraphBuild(GraphBuild build) { m_graphBuild = std::move(build); }

    /// @brief A scene from a description (GameContext::loadScene), beside the scene file overload below.
    using GameContext::loadScene;

    /// @brief Replaces the main world's entities with the scene file 'scene': its entities with the IDs, components
    ///        and scripts the file gives them. The game's types must be registered (start()). It returns once the entities
    ///        exist: the assets they reference are requested and publish at the frame's safe point as they finish,
    ///        and until then their users skip them. An instance of a model file holds no entities until its model has
    ///        published (serialize::PendingInstance). A headless game run waits for them before its first frame
    ///        (AppDesc::waitForStartupAssets, in start()), so its frames see every asset and entity. The world begins with its next
    ///        update. Once the scene's assets are requested, the assets nothing holds any more are released
    ///        (AssetLibrary::collect): what only the old scene used, so what both use stays loaded.
    /// @return EngineErrorCode::SceneFailed, naming the file and line, if the file does not load; the world is
    ///         then empty.
    [[nodiscard]] auto loadScene(assets::AssetId scene) -> std::expected<void, EngineError> override;

    /// @brief The same for 'world', any of the engine's: what a scene change a script asked for runs. The world's scene
    ///        (scripting::SceneChanges::scene) is then 'scene', or none if it does not load; the saves and the load its
    ///        old scripts had asked for are forgotten. Before run() or at the frame's safe point (Shell::onFrame).
    [[nodiscard]] auto loadScene(world::World& world, assets::AssetId scene) -> std::expected<void, EngineError>;

    /// @brief Writes a save game of 'world', one of the engine's, to the save slot 'slot': a snapshot of it
    ///        and of the game state, without the player data (serialize::snapshot), in `<slot>.save` in
    ///        AppDesc::saveFolder (`<project>/.aegis/saved/` in development, `paths::userData(game)/saves/` for a
    ///        shipped game), the folder created if needed and the file replaced atomically. Before run(), at the frame's
    ///        safe point (Shell::onFrame) or in a deferred command at the start of the world's update (World::defer),
    ///        where a script's saveGame runs it.
    /// @return EngineErrorCode::SaveGameFailed for a bad slot name (scripting::checkSlotName), without a save folder
    ///         (AppDesc::saveFolder), for a world the snapshot can't take, or a file that can't be written; the slot's
    ///         file is then as it was.
    [[nodiscard]] auto saveGame(world::World& world, std::string_view slot) -> std::expected<void, EngineError>;

    /// @brief Replaces the entities of 'world', one of the engine's, with the save game in the save slot 'slot': reads
    ///        and checks the file first, then empties the world and sets it up again with the engine's and the game's
    ///        systems, restores the save game with its game state (serialize::restore) and releases the assets nothing
    ///        holds any more (AssetLibrary::collect). The game state keeps its instances, and what the save game doesn't
    ///        have of it, player data above all, stays as it is; the game's world setup still sees the one from before.
    ///        The assets the save game names load in the background, as after loadScene. The saves the world's scripts
    ///        had queued, which the reset throws away, are answered as dropped
    ///        (scripting::SaveGames::dropQueuedSaves). A save game doesn't record its scene file, so the world has none
    ///        afterwards (scripting::SceneChanges::scene). Before run() or at the frame's safe point (Shell::onFrame).
    /// @return EngineErrorCode::SaveGameFailed for a bad slot name, without a save folder (AppDesc::saveFolder), for a
    ///         missing file or one that doesn't parse or fit the registered types: the world and the game state are
    ///         then as they were. A restore that fails after the world was emptied leaves it empty, and the game state
    ///         as it was.
    [[nodiscard]] auto loadGame(world::World& world, std::string_view slot) -> std::expected<void, EngineError>;

    /// @brief Publishes every requested asset, waiting for them (AssetLibrary::waitForAssets), and does with them what
    ///        the frame's safe point does: the worlds read their static sets again, and the instances whose scenes were
    ///        pending get their entities (serialize::placePendingInstances). The next frame waits for the pipelines its
    ///        draw batches need, those in creation and those it starts (PipelineLibrary::setWaitForCreations), so it
    ///        draws every batch. What start() calls with AppDesc::waitForStartupAssets, so the first frame sees the
    ///        whole scene, and what a check calls before it changes the loaded assets.
    void waitForAssets();

    /// @brief Empties the main world for a new scene that has no file yet, and releases the assets nothing holds any
    ///        more (AssetLibrary::collect): what only the old scene used. It begins with its next update.
    void newScene();

    /// @brief Sets the window's title; headless, nothing.
    void setTitle(std::string_view title);

    /// @brief Makes the window fullscreen or windowed (platform::Window::setMode) at the next frame's start, before the
    ///        renderer follows its size; headless, nothing.
    void setWindowMode(platform::WindowMode mode) { m_askedWindowMode = mode; }
    /// @brief The window's mode now: setWindowMode's from the next frame on, and Windowed again when a fullscreen window's
    ///        monitor is unplugged. Headless, Windowed.
    [[nodiscard]] auto windowMode() const -> platform::WindowMode;

    /// @brief Applies the player's settings (the player data PlayerSettings) as they are now: the window's mode
    ///        (setWindowMode), the present mode (setPresentMode) and the frame limit (setFrameLimit), whatever the command
    ///        line gave, which wins only at the start, and the buses' volumes (busVolumes), which replace those game code
    ///        set. It doesn't save them (savePlayerData). What a script's applyPlayerSettings runs at the next safe point.
    ///        After start(); headless, only the volumes, and in a run started without EngineStart::playerSettings, nothing.
    void applyPlayerSettings();

    /// @brief Asks for another present mode (AppDesc::presentMode), from the next frame on; headless, nothing.
    void setPresentMode(rhi::PresentMode mode);

    /// @brief Changes the frame limit (AppDesc::frameLimit; 0 for none), from this frame on; headless, nothing.
    void setFrameLimit(std::uint32_t framesPerSecond) { m_frameLimit = framesPerSecond; }

    /// @brief Shows the cursor over the window again (platform::CursorMode::Normal) after a game hid or disabled it;
    ///        headless, nothing.
    void restoreCursor();

    /// @brief How much larger than 100% the window's monitor shows things (high DPI), as of now; 1 headless.
    [[nodiscard]] auto contentScale() const -> float;

    /// @brief The size of what the frame renders onto: the window's framebuffer, headless the offscreen target. A shell
    ///        sizes its first views by it (Shell::onStartup).
    [[nodiscard]] auto targetExtent() const -> rhi::Extent2D;

    /// @brief The cursor in the window's pixels, as of this frame's input; none while the cursor is captured
    ///        (platform::CursorMode::Captured, a game's camera control) and while it is outside the window. Headless,
    ///        the headless input's cursor in the offscreen target's pixels, once a check placed one (headlessCursor).
    [[nodiscard]] auto windowCursor() const -> std::optional<math::Float2>;

    /// @brief Replaces this frame's canvas input from the platform with 'frame', its cursor in the pixels of the view
    ///        that shows the game (ShellReply::gameCursor's): what a headless check clicks and types with. At the safe
    ///        point (Shell::onFrame), for this frame alone; the shown world must update in Play mode to take it. Its
    ///        time is the engine's, as a platform frame's (fedCanvasFrame): presses on one control fewer than 0.4 s
    ///        apart, 24 headless frames, count on as a double click.
    void feedCanvasInput(const ui::InputFrame& frame);

    /// @brief Ends run() after this frame, without asking the shell (Shell::canClose).
    void quit() override { m_quit = true; }

    /// @brief The last frame's image of the view 'name' (FrameContext::views) as RGBA8 rows, its "Final" rounded,
    ///        read back after waiting for the GPU. For checks, at the safe point (Shell::onFrame); headless only.
    /// @return EngineErrorCode::InvalidArguments if this engine has no renderer or renders no view 'name';
    ///         DeviceFailed if the readback fails.
    [[nodiscard]] auto readView(std::string_view name) -> std::expected<std::vector<std::byte>, EngineError>;
    /// @brief Mip 0 of layer 0 of the texture the frame graph creates under the full name 'fullName' (render_graph::scopedName,
    ///        such as "Main/Inspect"), as the last frame left it, as RGBA8 rows, rounded as readView rounds a view's "Final";
    ///        read back after waiting for the GPU. For checks, at the safe point (Shell::onFrame); headless only.
    /// @return EngineErrorCode::InvalidArguments if this engine has no renderer, or its graph creates no texture 'fullName',
    ///         or one of another format than RGBA16F, declared without TransferSrc usage (TextureDesc::usage; "Final" and
    ///         "Inspect" have it), a history pair or one no pass accesses; DeviceFailed if the readback fails.
    [[nodiscard]] auto readTexture(std::string_view fullName) -> std::expected<std::vector<std::byte>, EngineError>;
    /// @brief The last frame as RGBA8 rows, the whole frame with the UI over it (what --screenshot saves of the last),
    ///        read back after waiting for the GPU. For checks, at the safe point (Shell::onFrame) of a frame after
    ///        the first, which has none to read yet; headless only.
    /// @return EngineErrorCode::InvalidArguments if this engine has no renderer or its target isn't the headless RGBA8
    ///         one; DeviceFailed if the readback fails.
    [[nodiscard]] auto readFrame() -> std::expected<std::vector<std::byte>, EngineError>;

    /// @brief The project folder (AppDesc::project); empty for the samples.
    [[nodiscard]] auto project() const -> const std::filesystem::path& { return m_desc.project; }
    /// @brief How the app was started.
    [[nodiscard]] auto desc() const -> const AppDesc& { return m_desc; }

    /// @brief No window, input or platform backend: frames render offscreen (AppDesc::headless).
    [[nodiscard]] auto headless() const -> bool { return !m_platform->window; }

    /// @brief The input every world's scripts read when headless: the project's input map, and nothing down until a
    ///        check applies events to it (beginFrame, then apply, at the safe point before the worlds update). The
    ///        canvases take their input from it too (with a cursor once the check places one, windowCursor), and keep
    ///        what they consume from the scripts as with a window. Null with a window, whose input comes from the
    ///        platform.
    [[nodiscard]] auto headlessInput() -> platform::InputState*;

private:
    friend struct FrameContext; // Its asserts and instances read the worlds

    /// @brief The world each frame scene source drew, by the name of its view with a world of its own; empty: the shared
    ///        source's. A source that drew none has no entry.
    using RenderedWorlds = std::unordered_map<std::string, const world::World*>;

    /// @brief The OS's devices: the window and its input (none headless) and the audio (without a device headless). The
    ///        worlds' systems read the input (through m_input, which holds the headless one) and play through the audio.
    struct Platform
    {
        [[nodiscard]] static auto create(const AppDesc& desc) -> std::expected<std::unique_ptr<Platform>, EngineError>;

        std::unique_ptr<platform::Window> window;
        std::unique_ptr<platform::Input> input; // After the window, whose callbacks it installs
        std::unique_ptr<audio::AudioEngine> audio;
    };

    /// @brief The Vulkan context, the device and the renderer that draws onto the window (or, headless, an offscreen
    ///        target).
    struct Gpu
    {
        /// @brief With 'window' null, the renderer draws offscreen at the size AppDesc gives.
        [[nodiscard]] static auto create(const AppDesc& desc, platform::Window* window) -> std::expected<std::unique_ptr<Gpu>, EngineError>;

        // Each after what creates it: the context creates the device, which the renderer draws with.
        std::unique_ptr<rhi::Context> context;
        std::unique_ptr<rhi::Device> device;
        std::unique_ptr<renderer::Renderer> renderer;
    };

    explicit Engine(const AppDesc& desc);

    /// @brief Replaces the shell (GameShell by default, which a null 'shell' keeps): start()'s, before the game's
    ///        onStartup.
    void setShell(std::unique_ptr<Shell> shell);
    /// @brief start()'s scene: the first of AppDesc::scene, 'scene' and 'game''s startupScene that isn't empty, found in
    ///        the project and loaded (m_startupScene); nothing when all three are empty.
    [[nodiscard]] auto loadStartupScene(std::string_view scene, const GameModule* game) -> std::expected<void, EngineError>;

    /// @brief GameContext::loadScene's: empties the main world, lets 'initialize' create the scene, then releases the
    ///        assets nothing holds any more, after its requests, so the assets it shares with the old scene stay loaded.
    void buildScene(const std::function<void(SceneContext& context)>& initialize) override;

    /// @brief Sets the window's mode, the present mode and the frame limit; headless, nothing.
    void applyDisplay(const DisplaySettings& display);
    /// @brief Sets every bus's volume from the player's settings, headless too: a volume needs no window and no device.
    void applyVolumes(const PlayerSettings& settings);
    /// @brief Switches the window to the mode setWindowMode asked for, if any. Its size may change at once, so this runs
    ///        only before the renderer follows it.
    void switchWindowMode();

    auto initialize() -> std::expected<void, EngineError>;
    auto createAssets() -> std::expected<void, EngineError>;
    /// @brief Hands the project file's (AppDesc::projectFile) input map to the input (InputRouter::setMap), and its name to the
    ///        window's title.
    void applyProjectFile();
    /// @brief Shows the project file's icon as the window's, from the texture asset's pixels. One that can't be read
    ///        logs a warning and leaves the platform's icon. Headless, nothing.
    void showProjectIcon();
    /// @brief Resizes the renderer to the window, then the frame graph to the renderer's target (targetResized).
    [[nodiscard]] auto resize() -> std::expected<void, EngineError>;
    /// @brief One iteration of run's loop, begun at 'begin': the window's events, the shell, the worlds' update and the
    ///        rendered frame (docs/editor.md, "Frame loop").
    /// @return True for a rendered frame, false for one skipped while the window is minimized; an error ends the run.
    [[nodiscard]] auto frame(std::chrono::steady_clock::time_point begin) -> std::expected<bool, EngineError>;
    /// @brief The extent of the view that shows the game, which the main camera renders into: the first of 'views'
    ///        without a camera or a world of its own, or the window.
    [[nodiscard]] auto gameViewExtent(const std::vector<RenderView>& views) const -> rhi::Extent2D;
    /// @brief The shell's view target that shows the game (gameViewExtent's), or the first that draws the shown world when
    ///        each has a camera of its own; null when none draws it, and without views of the shell's own, when the one
    ///        main view shows it, onto the window.
    [[nodiscard]] auto gameViewTarget(const std::vector<RenderView>& views) const -> const ViewTarget*;
    /// @brief Gives every world's main camera the aspect of what it renders into: the view with a world of its own that
    ///        draws it through that camera, or else gameViewExtent. A changed aspect changes the projection at once, for
    ///        a world that doesn't update, but not a new camera's, which no update has given one yet.
    void updateCameraAspect(const std::vector<RenderView>& views);
    /// @brief This frame's scene of the world 'shown': the main camera's view, or one per view the graph renders,
    ///        through 'views' camera of the same name if it has one. A main view whose camera comes from elsewhere
    ///        than in the last drawn frame (another world, main camera or shell camera) is a camera cut (followCamera). A
    ///        view that draws another world (drawsShownWorld) has no camera here.
    auto frameScene(world::World& shown, const render_passes::InstanceStore& instances, const std::vector<RenderView>& views)
        -> render_passes::FrameScene;
    /// @brief This frame's scene of the world of 'view', the view at 'index' of the plan, which has one of its own: every
    ///        view of the plan, that one alone with a camera, 'view''s or the world's main one. Unshadowed.
    auto ownWorldScene(std::uint32_t index, const RenderView& view, const render_passes::InstanceStore& instances) -> render_passes::FrameScene;
    /// @brief Refills m_debugLines with what the scripts and systems of 'shown' drew that is still due (aegis.debug_draw),
    ///        after its update.
    void takeDebugLines(world::World& shown);
    /// @brief Sets FrameScene::Camera::cut of the camera of 'view', which comes from 'source' (detail::CameraCuts::follow).
    void followCamera(render_passes::FrameScene::View& view, const detail::CameraSource& source);
    /// @brief Brings the instances of 'world' up to date for the passes that read the frame scene source of the view
    ///        'view' (empty: the shared one), all of them written if that source drew another world last frame, and adds
    ///        the world to 'rendered'.
    auto syncDrawn(const std::string& view, world::World& world, RenderedWorlds& rendered) -> render_passes::InstanceStore&;
    /// @brief Lays out this frame's canvases: the shown world's on the views that draw it, and those of each view's own
    ///        world on that view.
    auto buildCanvases(world::World& shown, const std::vector<RenderView>& views) -> const ui::CanvasFrame&;
    /// @brief Whether the worlds the views of 'views' name (RenderView::world) are the engine's, and each is drawn in one
    ///        place only.
    [[nodiscard]] auto validViewWorlds(const std::vector<RenderView>& views) -> bool;
    /// @brief Opens the ImGui frame, runs what the worlds' scripts asked for last frame
    ///        (PlayerStore::runSaveRequests, applyPlayerSettings, runQuitRequests, WorldHost::runSceneRequests and
    ///        runLoadRequests), lets the shell build its UI, apply its edits and reply (m_reply, from the defaults),
    ///        and ends the frame.
    void runShell(float deltaSeconds);
    /// @brief Gives the canvases of the shown world this frame's input (InputRouter::prepareCanvases), if it updates in
    ///        Play mode: the frame feedCanvasInput gave, or else one from the input the scripts read and this frame's
    ///        reply's gameCursor, in the view that shows the game ('views', as updateCameraAspect picks it); either at
    ///        the UI clock's time. Otherwise no canvas takes input this frame.
    void prepareCanvasInput(const std::vector<RenderView>& views);
    /// @brief The world this frame renders: this frame's reply's, or the main world.
    [[nodiscard]] auto shownWorld() -> world::World& { return m_reply.render ? *m_reply.render : world(); }
    /// @brief Updates the worlds the shell asked for, each by its own clock, ticked at 'now'; the others' clocks stand still.
    void updateWorlds(core::FrameClock::Clock::time_point now);
    /// @brief Restarts every clock at 'now', so the time until then (a minimized window) is no part of the next delta.
    void resetClocks(core::FrameClock::Clock::time_point now);
    /// @brief Hands each world whose scripts asked to end the game (Script::quit) to the shell
    ///        (Shell::onQuitRequested), at the safe point.
    /// @return Those worlds, only to compare with: the shell may have destroyed them.
    auto runQuitRequests(FrameContext& frame) -> std::vector<world::World*>;
    /// @brief The frame that began at 'begin' is done: waits for the rest of its interval under the frame limit.
    /// @return How long it waited, in milliseconds.
    auto limitFrame(std::chrono::steady_clock::time_point begin) -> double;
    auto saveScreenshot() -> std::expected<void, EngineError>;

    /// @brief Longest frame time the scene and scripts see.
    static constexpr float MAX_FRAME_DELTA_SEC{ 0.1f };

    // Members are destroyed bottom up. A failed create() leaves the later services empty.
    AppDesc m_desc;
    std::unique_ptr<FrameTimer> m_frameTimer; // AppDesc::frameTimes; null without it
    std::unique_ptr<FrameLimiter> m_frameLimiter;
    std::uint32_t m_frameLimit{ 0 };                       // AppDesc::frameLimit, then setFrameLimit's
    std::optional<platform::WindowMode> m_askedWindowMode; // setWindowMode's, until switchWindowMode
    // Platform first, as the window is what the GPU draws onto and the worlds' systems read its input.
    std::unique_ptr<Platform> m_platform;
    // Gpu: everything below that holds GPU resources (the assets, the worlds' instances, Presentation) goes
    // before it.
    std::unique_ptr<Gpu> m_gpu;
    std::uint32_t m_lastFrameIndex{ 0 }; // The frame slot the last frame drew into
    std::optional<AssetLibrary> m_assets;
    std::unique_ptr<CanvasFrameBuilder> m_canvasFrames; // Each frame's canvases; its draw lists hold assets
    // The input the game reads and who gets it; initialize() makes it right after the platform, whose window and input
    // it points at. The worlds' systems point at it.
    std::unique_ptr<InputRouter> m_input;
    // The worker threads; destroying it waits for the running jobs, so it goes before the services they read (the
    // assets' imports).
    core::JobSystem m_jobs;
    reflect::TypeRegistry m_types;
    // The game state, from start() on, with its player data, and what scripts save player data, apply the player's
    // settings and change the input map through: every world's registry context. createAssets() makes it.
    std::unique_ptr<PlayerStore> m_player;
    core::FrameClock m_clock{ core::FrameClock::clamped(MAX_FRAME_DELTA_SEC) }; // The UI's; each world has its own
    GraphBuild m_graphBuild;                                                    // The game's scene passes; empty for the engine's
    // The worlds, and what their scripts spawn, save, load and change scenes through; createAssets() makes it. Last of
    // these: the worlds' entities hold the assets and their registries point at the input and the game state.
    std::unique_ptr<WorldHost> m_host;
    world::World* m_mainWorld{ nullptr }; // The first of the host's worlds
    // The shell's replies: this frame's, which it fills in onFrame, and the last frame's, which the frame reads before
    // onFrame (the first frame's from Shell::onStartup). destroyWorld keeps either from naming a gone world.
    ShellReply m_reply;
    ShellReply m_lastReply;
    RenderedWorlds m_lastRendered;                 // Last frame's: the worlds whose instances the passes' buffers hold
    render_passes::InstanceStore m_noInstances;    // What a view with a world of its own draws while the reply names none
    render_passes::DebugLines m_debugLines;        // The shown world's debug lines this frame; the frame graph's passes read it
    bool m_waitForPipelines{ false };              // A wait for assets ran: the next prepare waits for its pipelines
    detail::CameraCuts m_cameraCuts;               // Told of each frame's cameras, and of a frame that was drawn
    bool m_quit{ false };                          // quit(): run() ends after this frame
    bool m_started{ false };                       // start() ran
    bool m_shellStarted{ false };                  // The shell's onStartup succeeded, so it gets onShutdown
    std::optional<assets::AssetId> m_startupScene; // The scene file start() loaded
    // Presentation: its frame graph and UI backend live on the device, and ImGui's GLFW backend chains to the
    // input's callbacks on the window, so it goes before Gpu and Platform.
    std::unique_ptr<Presentation> m_presentation;
    std::unique_ptr<Shell> m_shell{ std::make_unique<GameShell>() }; // The destructor ends it first
};
}

namespace aegis
{
// The module's own, for its implementation units
auto makeError(EngineErrorCode code, std::string message) -> EngineError;

/// @brief The layout of helpText: OVERVIEW, USAGE and 'options' in the order given, each description in one column.
auto formatHelp(std::string_view overview, std::string_view usage, std::span<const OptionHelp> options) -> std::string;

/// @brief Where a development run keeps its pipeline cache, `paths::cache()/pipelines`: a run on the project
///        (useDevelopmentProject) and a --pak run (LaunchFlavor::pak) share it. Empty, for none, where paths::cache()
///        is (a Shipping build without AEGIS_CACHE_DIR).
auto developmentPipelineCacheFolder() -> std::filesystem::path;

/// @brief What a launcher gives a shipped game (LaunchFlavor::shipped): the store of the pak 'pak' as
///        AppDesc::assetStore, which ignores the folders it is given, and the pak's project file (its named blob
///        `project.aegis`, the defaults without one) as AppDesc::projectFile.
/// @return EngineErrorCode::AssetsFailed, naming the path, for a pak that cannot be opened; ProjectFailed for a project
///         file that cannot be read or parsed.
auto useCookedPak(AppDesc& desc, const std::filesystem::path& pak) -> std::expected<void, EngineError>;

/// @brief The asset library's folders for 'desc' (AssetLibrary::Sources): the standard ones, or the game's project with
///        its `.aegis` folder (the import cache in AEGIS_CACHE_DIR if it is set, so checkouts can share one), and
///        AppDesc::engineContent if it is set.
auto assetSources(const AppDesc& desc) -> AssetLibrary::Sources;

/// @brief The cook (`<Name>-Cook <pak>`, cookMain, docs/asset-system.md "Import cache and cooking"): opens the project of
///        'desc' on the development store with 'importer', as the editor does, but with no window, device or GPU asset
///        types; registers the engine's and 'game''s types; collects every scene of the project, what they reach, the
///        engine content without its editor/ folder and the project file's cook.include, without the scenes and files its
///        cook.exclude names (cookRoots, cookPak); and writes them, with the project file
///        as the named blob `project.aegis` when the project has one, to the pak 'pak'. The blobs go to
///        `<pak>.blobs.tmp` as they are cooked, and the pak is replaced only when its bytes change (assets::PakWriter).
///        A model's part its sidecar lacks is recorded there (collectCookSet), so it may write into the project's sources.
///        After the pak, written or unchanged, it writes `<pak>.d` (depfileText): the project file, then every folder and
///        file under the project's content and the engine content, which a build cooks again for (aegis_add_game). A failed
///        cook writes none.
/// @return The sidecars it wrote and its warnings, for the caller to log. EngineErrorCode::ProjectFailed for a project
///         file that cannot be read or whose cook.exclude leaves out the game's startup scene, TypesFailed if the types do
///         not register, AssetsFailed listing every asset that failed, or if the pak or its depfile cannot be written; after
///         a failure the message ends with the sidecars it wrote.
auto cookGame(const GameModule& game, AppDesc desc, const assets::Importer* importer, const std::filesystem::path& pak)
    -> std::expected<CookReport, EngineError>;
}
