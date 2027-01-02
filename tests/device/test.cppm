// The aegis-test harness: harness.cpp sets up the device and renders the triangle, checks/*.cpp hold the checks
// it runs, one file per group, checks/scene.cpp runs --scene and --check through the app (aegis::Engine), checks/scene/*.cpp
// hold the scene checks --check names, one per file (:scene_check), checks/gameplay.cpp, checks/movement.cpp,
// checks/shots.cpp, checks/targets.cpp and checks/locomotion.cpp run --gameplay, --movement, --shots, --targets and
// --locomotion through the app with the Examples game, and main.cpp parses the arguments.
export module aegis.test;

export import :scene_check;
export import :scene_helpers;

import std;
import aegis.assets;
import aegis.engine;
import aegis.math;
import aegis.platform;
import aegis.render_graph;
import aegis.render_passes;
import aegis.renderer;
import aegis.rhi;
import aegis.world;

using SpirvBuffer = std::vector<std::uint32_t>;

// Exit code and error text for a run the device can't do (CTest SKIP_RETURN_CODE in tests/CMakeLists.txt).
export constexpr int skipExitCode{ 77 };
// The seconds CTest gives a scene check's run (TIMEOUT in tests/CMakeLists.txt).
export constexpr int deviceTestTimeout{ 300 };
export constexpr std::string_view skipMeshShaders{ "Skipped: --gpu-driven needs mesh shaders, which this device lacks" };

auto loadSPIRV(const std::filesystem::path& path) -> std::expected<SpirvBuffer, std::string>;

export namespace aegis::test
{
// A character walking into five boxes, a spawner, a moving platform, a contact sound and a looping ambient hum, in the
// sample project, played by the Examples game's scripts: what --gameplay runs.
inline constexpr std::string_view gameplaySceneFile{ "scenes/gameplay.scene" };
// A course for a first-person character (a gap, a wall to run along, a beam to slide under, a jump pad, checkpoints and a
// kill zone), in the sample project, played by the Examples game's scripts: what --movement runs.
inline constexpr std::string_view movementSceneFile{ "scenes/movement.scene" };
// The scene file --shots plays: the firing range (docs/effects.md).
inline constexpr std::string_view shotsSceneFile{ "scenes/firing_range.scene" };
// The scene file --targets plays: two targets in front of a weapon that fires along a fixed camera (games/README.md).
inline constexpr std::string_view targetsSceneFile{ "scenes/target_range.scene" };
// The scene file --locomotion plays: a Fox whose animation follows what it does (docs/animation.md).
inline constexpr std::string_view locomotionSceneFile{ "scenes/locomotion.scene" };
// DamagedHelmet under the sky with a canvas showing ui/test.ui and a PressCounter script, in the sample project: what
// --ui plays.
inline constexpr std::string_view uiSceneFile{ "scenes/ui.scene" };
// DamagedHelmet under the sky with a canvas showing ui/controls.ui (settings in a ScrollContainer, a Name LineEdit, a
// Quality OptionButton, an Items ItemList and a Status Label) and a ControlsGallery script, in the sample project: what
// --controls plays.
inline constexpr std::string_view controlsSceneFile{ "scenes/controls.scene" };

// The options of a run. main.cpp says which run takes which, and reads them.
struct Options
{
    std::string program; // This executable, as the tests start it
    bool headless{ false };
    std::uint32_t frames{ 0 }; // 0: until the window is closed
    bool noSamples{ false };   // Leave out the checks that load the sample project (games/examples/project/ not checked out)
    bool gpuDriven{ false };   // The GPU-driven (mesh shader) geometry path

    std::string screenshot;       // Headless: save the last frame here as PNG
    std::string compare;          // Headless: fail unless the last frame matches this PNG (see compareToReference()), a
                                  // reference image by its rule (--reference) or another run's frame within a tolerance (--compare)
    std::optional<int> tolerance; // The largest per-channel difference (0-255) a pixel may have; none with --reference

    std::string sceneFile{ testSceneFile }; // The scene file, relative to the sample project's content
    std::string check;                      // --check: the scene check to run (SceneCheckInfo::name), which sets sceneFile, frames and noOverlay
    bool noOverlay{ false };                // Leave the stats window out, its per-frame timings change every run
    // Shade every pixel with every light, the lighting settings' clusteredLights off (disableClusteredLights)
    bool noClusteredLights{ false };
    // Render without screen-space ambient occlusion, its settings' enabled off (disableAmbientOcclusion)
    bool noAmbientOcclusion{ false };
    // Render without temporal AA, its settings' enabled off (disableTemporalAa): no jitter, so the ambient occlusion's noise
    // holds still
    bool noTemporalAa{ false };
    // The lighting settings' viewMode, by its save name (setViewMode), such as "Normal": the image shows that channel of the
    // G-buffer alone. Empty: the lit scene
    std::string viewMode;

    std::string inspect;                                // --inspect: the full name of a frame-graph texture, such as "Main/Depth"
    std::uint32_t inspectMip{ 0 };                      // The mip shown
    std::uint32_t inspectLayer{ 0 };                    // The layer shown
    std::pair<float, float> inspectRange{ 0.0f, 1.0f }; // The values shown as black and as white

    std::string image;     // --image: the PNG compared
    std::string buildType; // --list=ctest: CMAKE_BUILD_TYPE, as only Debug builds compare with references
    std::string golden;    // --list=ctest: the folder of the reference images
};

// The target's size in --scene's run and the scene checks'. A view's size, unlike the target's, and the size of a second view
// (a second camera's, a second world's).
inline constexpr rhi::Extent2D sceneExtent{ 800, 600 };
inline constexpr rhi::Extent2D viewExtent{ 480, 270 };
inline constexpr rhi::Extent2D sideViewExtent{ 320, 240 };
// --canvas: the target's size.
inline constexpr rhi::Extent2D canvasExtent{ 480, 320 };
// --debug-lines: the size of the view it reads back.
inline constexpr rhi::Extent2D debugLinesExtent{ 640, 480 };
// --ground-grid: the size of the view it reads back.
inline constexpr rhi::Extent2D groundGridExtent{ 640, 480 };
// --inspect: the target's size, and so the main view's and its "Inspect"'s.
inline constexpr rhi::Extent2D inspectExtent{ 640, 480 };
// --gameplay: the target's size, small since it renders about 1800 frames, and 16:9 as the HUD's 1920x1080 reference
// resolution, large enough that its text and the pause menu's are legible in the reference images.
inline constexpr rhi::Extent2D gameplayExtent{ 640, 360 };
// --movement: the target's size, small since it renders about 3200 frames and reads none of them.
inline constexpr rhi::Extent2D movementExtent{ 320, 180 };
// --shots: the target's size, small since it renders about 450 frames, and large enough that the marks show their shape.
inline constexpr rhi::Extent2D shotsExtent{ 640, 360 };
// --targets: the target's size in the runs whose frames are read, and in the others, which render about 1200 frames.
inline constexpr rhi::Extent2D targetsExtent{ 640, 360 };
inline constexpr rhi::Extent2D targetsSmallExtent{ 320, 180 };
// --locomotion: the target's size, small since it renders about 2100 frames and reads none of them, and its size in the run
// whose picture --screenshot saves.
inline constexpr rhi::Extent2D locomotionExtent{ 320, 180 };
inline constexpr rhi::Extent2D locomotionPictureExtent{ 960, 540 };
// --ui: the size of the view it reads back, half the canvas's reference resolution.
inline constexpr rhi::Extent2D uiExtent{ 640, 360 };
// --controls: the size of the view it plays and reads back, 3/4 of the canvas's reference resolution, so the default
// theme's 16-unit text stays legible in the reference image.
inline constexpr rhi::Extent2D controlsExtent{ 960, 540 };
// --flow: the target's size, small since its frames are only checked for validation errors, and 16:9 as the menus' 1920x1080
// reference resolution.
inline constexpr rhi::Extent2D flowExtent{ 320, 180 };

// The runs, each of which returns the exit code.

// harness.cpp: without an option that picks another, the triangle and the device checks (Harness).
auto runHarness(const Options& options) -> int;
// scene_check.cpp: --list, a line per scene check. Creates no device.
auto listSceneChecks(const Options& options) -> int;
// scene_check.cpp: --list=ctest, the scene checks' add_test and set_tests_properties calls. Creates no device.
auto listSceneCheckTests(const Options& options) -> int;
// checks/scene.cpp: --scene, the scene file loaded and run by aegis::Engine, and --check, a scene check run in it.
auto runScene(const Options& options) -> int;
// checks/scene.cpp: turns temporal AA off for every view of the engine's graphs, through the first pass's settings as the
// renderer panel sets them (the engine's RenderSettings, which outlive the graph's rebuilds). For checks that compare a
// frame right after a change (a rebuilt graph, a reloaded texture) with exact colours, which TAA blends with history.
auto disableTemporalAa(render_graph::FrameGraph& graph) -> std::expected<void, std::string>;
// checks/scene.cpp: turns clustered light culling off for every view of the engine's graphs, through the first lighting
// pass's settings as the renderer panel sets them (the engine's RenderSettings), so every pixel loops over every light.
auto disableClusteredLights(render_graph::FrameGraph& graph) -> std::expected<void, std::string>;
// checks/scene.cpp: turns screen-space ambient occlusion off for every view of the engine's graphs, through the first
// ambient occlusion pass's settings as the renderer panel sets them (the engine's RenderSettings), so the lighting uses
// the material's ambient occlusion alone.
auto disableAmbientOcclusion(render_graph::FrameGraph& graph) -> std::expected<void, std::string>;
// checks/scene.cpp: sets the lighting view mode of every view of the engine's graphs to the one saved as 'mode'
// (reflect::EnumNames<render_passes::LightingViewMode>), through the first lighting pass's settings as the editor's
// view-mode menu sets them (the engine's RenderSettings).
auto setViewMode(render_graph::FrameGraph& graph, std::string_view mode) -> std::expected<void, std::string>;
// checks/gameplay.cpp: --gameplay, the gameplay scene (gameplaySceneFile) run for the same simulated time at three frame
// times with scripted input: it plays the same, scores on its HUD and pauses through its pause menu, by a click and by the
// platform's keys. --reference checks the last timed run's last frame, and the frame its pause menu shows in against the
// reference beside it named <name>-menu.png; --screenshot saves that one there too.
auto runGameplay(const Options& options) -> int;
// checks/movement.cpp: --movement, the movement scene's course (movementSceneFile) played from recorded input at three frame
// rates: each run passes its checkpoints and ends at the same place, and a fall off the start platform respawns at the
// checkpoint. The input is timed for the scene's layout and speeds. --screenshot saves the last run's last frame.
auto runMovement(const Options& options) -> int;
// checks/shots.cpp: --shots, the firing range played with the Examples game's Weapon script through the headless engine's
// input. Each press leaves one impact and one tracer; an impact on the moving target moves with it and one on the wall
// stays; its sparks live, then die; and after ten shots and a wait the world has as many entities as before. --screenshot
// and --reference take the last frame: a tracer, sparks and three marks.
auto runShots(const Options& options) -> int;
// checks/targets.cpp: --targets, the target range played with the Examples game's Weapon and Target scripts from scripted
// input at three frame rates, once more with two save games, and once without the target in the line of fire. A hit makes
// that target flash and not its neighbour; the last one takes it down, which leaves nothing of it or its shadow in the frame;
// and it comes back the same number of fixed steps later in every run and then swings the same. --screenshot saves the
// frame after the first hit.
auto runTargets(const Options& options) -> int;
// checks/locomotion.cpp: --locomotion, the locomotion scene played with the Examples game's Runner script from scripted input
// at three frame rates: the Fox stands, walks, runs and stops with its blend following its speed, and each footstep marker
// its script reads plays one sound and bursts the dust at its foot. A fourth run without the look around shows that the
// look moves the neck and the head alone. --screenshot saves a frame shortly after a step in
// the middle of the look.
auto runLocomotion(const Options& options) -> int;
// checks/ui.cpp: --ui, the UI scene played with the Examples game's module: a synthetic click on its canvas's Button
// (Engine::feedCanvasInput) that its PressCounter script counts into a Label, its document read back where the layout
// puts its controls, then hidden, hot-reloaded and switched to another document through its field.
auto runUi(const Options& options) -> int;
// checks/controls.cpp: --controls, the controls scene played with the Examples game's module through the headless
// engine's input alone: wheel steps and Tab scroll its settings, a click, typed characters and the editing keys fill and
// submit its Name field (whose W the scene's ControlsGallery script must not see), PageDown and Enter activate one of
// its 10,000 items, and Space, Down and Enter pick a quality from its dropdown, which the last frame shows open again.
auto runControls(const Options& options) -> int;
// checks/game_flow.cpp: --flow, a game's flow asked for as its scripts ask (scripting::SceneChanges): a scene change, a
// restart, scenes that are refused or don't load, a created world's own change, and a quit that ends the run; then the
// Examples game's own flow (checkFlowSample).
auto runFlow(const Options& options) -> int;
// checks/game_flow_sample.cpp: --flow's second part, scenes/flow_menu.scene and flow_level.scene played with the Examples
// game's module by clicks and keys, in two engines that keep their files in 'saves'. Returns what failed.
auto checkFlowSample(const std::filesystem::path& saves) -> std::vector<std::string>;
// checks/debug_lines.cpp: --debug-lines, the test scene rendered into a view of its own through a camera facing its first
// mesh, with a render_passes::DebugLinePass its shell adds: a line through the mesh drawn whole beside it and dimmed
// behind its front, then a box and a sphere around the mesh and a grid under it, which --screenshot saves.
auto runDebugLines(const Options& options) -> int;
// checks/ground_grid.cpp: --ground-grid, the ground far from the origin in a view of its own, with a
// render_passes::GroundGridPass its shell adds: from 10 m up the grid shows 30 to 60 m ahead, and doesn't change as the
// camera passes that height. --screenshot saves the view.
auto runGroundGrid(const Options& options) -> int;
// checks/view_worlds.cpp: --view-worlds, the test scene in the view "Main" and the animation scene in "Second", a view with a
// world of its own (RenderView::world), through the engine: each renders alone as it does beside the other, and the main
// view's mode, the shown canvases, a third world in "Second" and the second world's end each change one view only.
// A sound at the shown world's main camera is heard from there, wherever the other worlds' cameras are.
// --screenshot saves "Main" at the end.
auto runViewWorlds(const Options& options) -> int;
// checks/inspect.cpp: --inspect, the test scene through the main camera with a render_passes::TextureInspectPass its shell
// adds for the named texture, whose "Main/Inspect" is read back after 60 frames (Engine::readTexture) and must not be one
// colour; --screenshot saves it.
auto runInspect(const Options& options) -> int;

// checks/canvas.cpp: --canvas, a fixed draw list (a rounded box with a border and a shadow, a nine-slice box, text at two
// sizes and a clipped box) drawn through ui::CanvasPass onto a view's "Final", on a device of its own. Needs no sample
// project.
auto runCanvas(const Options& options) -> int;

// checks/memory.cpp: --memory, the device's memory stats per heap (Device::memoryStats) before, with and after a frame graph
// holding a resource of each kind, and the sizes its pool reports (ResourcePool::memorySize), on a device of its own. Needs
// no sample project.
auto runMemory(const Options& options) -> int;

// checks/offscreen.cpp: --image, the file compared with --reference's or --compare's as a last frame is
// (compareToReference), its diff image next to it: a game's screenshot against its reference. Creates no device.
auto compareImage(const Options& options) -> int;
// checks/material_file.cpp: --material-file, a scene that names a material file rendered four times by fresh engines: the
// file, the file changed, an edited copy applied to the loaded material, and an unlit, additive file. Needs no sample
// project.
auto runMaterialFile(const Options& options) -> int;
// checks/hot_reload.cpp: --hot-reload, a texture of a temporary project rewritten, deleted and written back while one engine
// renders it, each change rescanned and reloaded (AssetLibrary::reload). Needs no sample project.
auto runHotReload(const Options& options) -> int;
// checks/editor/run.cpp: --editor, the editor's shell played by the scripts of checks/editor/scripts.cpp, which click, drag
// and type as a user does and check the world, the undo history and the saved file after it. --screenshot saves each
// script's last frame, as <name>-<script>.png. Needs no sample project; a build without ImGui's test hooks (Release,
// Shipping) skips it.
auto runEditor(const Options& options) -> int;

// The triangle and the device checks, on a device of its own: they test the RHI under the engine, not its startup.
class Harness
{
public:
    // harness.cpp
    static auto create(const Options& options) -> std::expected<Harness, std::string>;
    auto run() -> int;
    auto drawFrame(const renderer::Renderer::FrameInfo& frameInfo) -> void;
    auto depthDesc() const -> rhi::Texture::Desc;

    // checks/uploads.cpp
    auto verifyUploads() -> std::expected<void, std::string>;
    auto verifyMipGeneration() -> std::expected<void, std::string>;

    // checks/rhi.cpp
    auto verifySamplers() -> std::expected<void, std::string>;
    auto verifyBufferDeviceAddress() -> std::expected<void, std::string>;
    auto verifyComputeRoundTrip() -> std::expected<void, std::string>;
    auto verifySwizzledViews() -> std::expected<void, std::string>;
    auto verifyPendingPipeline() -> std::expected<void, std::string>;
    auto verifyValidationLog() -> std::expected<void, std::string>;

    // checks/input.cpp
    auto verifyInput() -> std::expected<void, std::string>;

    // checks/window.cpp
    auto verifyWindow() -> std::expected<void, std::string>;
    auto verifyOpensFullscreen() -> std::expected<void, std::string>;

    // checks/assets.cpp
    auto verifyAssets() -> std::expected<void, std::string>;
    auto verifyAssetLibrary() -> std::expected<void, std::string>;

    // checks/ibl.cpp
    auto verifyIbl() -> std::expected<void, std::string>;
    auto verifyIblBake(render_passes::Ibl& ibl, const assets::Environment& expected) -> std::expected<void, std::string>;
    auto verifyIblDirections(render_passes::Ibl& ibl) -> std::expected<void, std::string>;
    auto readRgba16f(rhi::ImageHandle image, std::uint32_t size, std::uint32_t layers, std::uint32_t mip = 0)
        -> std::expected<std::vector<float>, std::string>;
    static auto halfToFloat(std::uint16_t half) -> float;

    // checks/graph.cpp
    auto verifyGraphTextures() -> std::expected<void, std::string>;
    auto verifyGraphLayers() -> std::expected<void, std::string>;
    auto verifyGraphHistory() -> std::expected<void, std::string>;
    auto verifyGraphReadback() -> std::expected<void, std::string>;
    auto verifyGraphRebuild(bool gpuDriven) -> std::expected<void, std::string>;
    auto verifyPipelineSharing(bool gpuDriven) -> std::expected<void, std::string>;

    // checks/motion_vectors.cpp
    auto verifyMotionVectors(bool gpuDriven) -> std::expected<void, std::string>;
    auto verifySkyReprojection() -> std::expected<void, std::string>;

    // checks/skinning.cpp
    auto verifySkinning(bool gpuDriven) -> std::expected<void, std::string>;
    auto verifySkeletonWithoutSkinWeights(bool gpuDriven) -> std::expected<void, std::string>;

    // checks/meshlets.cpp
    auto verifyScaledMeshlets(bool gpuDriven) -> std::expected<void, std::string>;

    // checks/lighting.cpp
    auto verifyHighlights() -> std::expected<void, std::string>;

    // checks/depth_pyramid.cpp
    auto verifyDepthPyramid() -> std::expected<void, std::string>;

private:
    // One pool per frame in flight, so a frame's timestamps are read only after the GPU finished it.
    struct FrameTimer
    {
        rhi::QueryPool pool;
        bool pending{ false };
    };

    Harness() = default;

    // harness.cpp
    auto recordFrameTime(FrameTimer& timer) -> void;
    auto reportFrameTimes() const -> int;
    auto flushAndWait() -> std::expected<void, std::string>;

    // Records 'record' into a one-shot command buffer, submits it, and waits for completion.
    auto submitAndWait(std::string_view name, auto&& record) -> std::expected<void, std::string>
    {
        auto pool = m_device->createCommandPool({
            .name = name,
            .queueFamily = m_device->graphicsQueue().family(),
        });
        if (!pool)
            return std::unexpected{ std::format("{}: failed to create command pool", name) };

        auto cmd = m_device->createCommandBuffer({ .name = name, .pool = *pool });
        if (!cmd)
            return std::unexpected{ std::format("{}: failed to create command buffer", name) };

        if (!cmd->begin(true))
            return std::unexpected{ std::format("{}: failed to begin the command buffer", name) };
        record(*cmd);
        if (!cmd->end())
            return std::unexpected{ std::format("{}: failed to end the command buffer", name) };

        auto timeline = m_device->graphicsQueue().submit(*cmd);
        if (!timeline)
            return std::unexpected{ std::format("{}: failed to submit", name) };
        if (!m_device->graphicsQueue().wait(*timeline))
            return std::unexpected{ std::format("{}: failed to wait for the submit", name) };
        return {};
    }

    // checks/window.cpp
    auto switchesMode() const -> bool; // Whether run() switches the window to fullscreen and back
    auto stepMode(std::uint32_t frame) -> std::expected<void, std::string>;
    auto stepPresentMode(std::uint32_t frame) -> std::expected<void, std::string>;
    auto resizesWindow() const -> bool; // Whether run() resizes the window and back
    auto stepResize(std::uint32_t frame) -> std::expected<void, std::string>;
    auto verifySwapchainViewsFreed() -> std::expected<void, std::string>; // Destroys the renderer

    // checks/uploads.cpp
    auto verifyBufferUpload() -> std::expected<void, std::string>;
    auto verifyOverflowUpload() -> std::expected<void, std::string>;
    auto verifyImageUpload() -> std::expected<void, std::string>;
    auto verifyCubemapUpload() -> std::expected<void, std::string>;
    auto verifySinglePixelUploads() -> std::expected<void, std::string>;
    auto verifyTextureRoundTrip(std::string_view name, rhi::ImageType type, rhi::Extent3D extent,
        rhi::Format format, std::uint32_t mipLevels, std::uint32_t arrayLayers, auto&& fillFor)
        -> std::expected<void, std::string>;

    // checks/offscreen.cpp
    auto readTarget() -> std::expected<std::vector<std::byte>, std::string>;
    auto verifyOffscreenFrame() -> std::expected<void, std::string>;

    Options m_options;
    std::unique_ptr<platform::Window> m_window; // null when headless
    std::unique_ptr<platform::Input> m_input;   // null when headless
    std::unique_ptr<rhi::Context> m_context;
    std::unique_ptr<rhi::Device> m_device;
    std::unique_ptr<renderer::Renderer> m_renderer;

    std::optional<rhi::Pipeline> m_pipeline;
    std::optional<rhi::Pipeline> m_overlayPipeline;
    rhi::Texture m_depthTexture;
    std::vector<rhi::ImageViewHandle> m_drawnTargets; // The distinct targets drawn to since the last resize
    std::vector<FrameTimer> m_frameTimers;
    std::uint32_t m_timedFrames{ 0 };
    std::uint32_t m_frameTimeErrors{ 0 };
    double m_frameTimeTotalMs{ 0.0 };

    std::pair<std::uint32_t, std::uint32_t> m_windowedExtent; // Before stepMode's switch to fullscreen
    std::pair<int, int> m_windowedPlace;
    bool m_modeVerified{ false };                                     // stepMode saw the window back at both
    rhi::PresentMode m_askedPresentMode{ rhi::PresentMode::Mailbox }; // The renderer's default, then stepPresentMode's
    bool m_presentModesVerified{ false };                             // stepPresentMode saw all three

    std::pair<int, int> m_sizeBeforeResize;                                 // Before stepResize, in screen coordinates
    std::pair<std::uint32_t, std::uint32_t> m_extentBeforeResize;           // The same size in pixels
    std::uint32_t m_resizedAt{ 0 };                                         // The frame of stepResize's last resize
    std::optional<std::pair<std::uint32_t, std::uint32_t>> m_resizedExtent; // What it resized to, once it goes back
    bool m_resizeVerified{ false };                                         // stepResize saw the new size and the first one again
};
}

namespace aegis::test
{
// harness.cpp: Engine::create with what a game's launcher gives it (useDevelopmentProject): the development store, the
// project file of desc.project (the sample project's for an empty one), its saved folder as desc.saveFolder and the
// pipeline cache folder of paths::cache() as desc.pipelineCacheFolder, each if empty, in every build type. Every check
// turns the cache off (AppDesc::pipelineCache), so that folder goes unused.
auto createTestEngine(AppDesc desc) -> std::expected<std::unique_ptr<Engine>, EngineError>;
// harness.cpp: the first entity of this name, or a null Entity
auto findByName(world::Registry& registry, std::string_view name) -> world::Entity;

// An input event at a time of the simulation, in seconds: a check applies it before the first frame whose start has the
// world's fixed steps at or past it. Not the frame clock's: a run whose frame time doesn't add up to the step exactly in
// floats runs a step a frame late, which would let that step see the event early. At a multiple of 1/6 s a frame begins
// at 30, 60 and 144 frames per second, so runs at those rates apply the event before the same step.
struct TimedInput
{
    double seconds;
    platform::InputEvent event;
};
// An event is due once the steps reach its time within this: a sum of steps is not exact.
inline constexpr double timelineEpsilon{ 1e-4 };

// A scene of the sample project to play headless with the Examples game, for a number of frames
struct ScenePlay
{
    std::string_view scene;
    rhi::Extent2D extent;
    int rate{ 60 }; // The world's clock is fixed at 1/rate s
    std::uint32_t frames{ 0 };
    std::filesystem::path screenshot; // Where the last frame goes; none when empty
    std::filesystem::path saveFolder; // Of the save games and player data; the sample project's when empty
    bool playerSettings{ false };     // As the runtime: the player's settings apply and their bindings are kept (EngineStart)
    bool gpuDriven{ true };           // The geometry path (AppDesc::gpuDriven)
};
// The sounds the engine started over a run, and the ones that still play after it
struct SoundCounts
{
    std::uint64_t started{ 0 };
    std::uint64_t playing{ 0 };
};
// checks/gameplay.cpp: plays the scene with the shell 'makeShell' makes for the engine. What fails goes to 'errors'.
auto playExamplesScene(const ScenePlay& play, const std::function<std::unique_ptr<Shell>(Engine&)>& makeShell, std::vector<std::string>& errors)
    -> SoundCounts;
// loaders.cpp: the default assets (assets::DefaultAssets) from the engine content's material templates, for a check
// that draws without an engine. The error says which step failed ("Engine content", "Material templates" or "Default
// assets") and why.
auto createDefaultAssets(rhi::Device& device) -> std::expected<assets::DefaultAssets, std::string>;
// loaders.cpp: loads by path, decoded here (the runtime libraries have no decoder). A model file with its embedded and
// external images (Loader::Desc::externalTexture's default reads an external image from the model's folder, with the
// usage its materials imply; one that cannot be read is logged and left out); an image file as an RGBA8 texture with
// a full mip chain (sRGB for color data); a Radiance .hdr as the equirectangular texture of an environment, and as the
// environment (Ibl::cubeFromEquirectangular).
auto loadModel(const assets::Loader::Desc& desc, const std::filesystem::path& path) -> std::expected<assets::Model, assets::Error>;
auto loadTextureFile(rhi::Device& device, const std::filesystem::path& path, bool srgb)
    -> std::expected<std::shared_ptr<assets::Texture>, assets::Error>;
auto loadEquirectangular(rhi::Device& device, const std::filesystem::path& hdr)
    -> std::expected<std::shared_ptr<assets::Texture>, std::string>;
auto loadEnvironment(rhi::Device& device, render_passes::Ibl& ibl, const std::filesystem::path& hdr)
    -> std::expected<std::shared_ptr<assets::Environment>, std::string>;
// checks/offscreen.cpp: --reference and --compare. 'pixels' is the last frame, RGBA8; 'softwareDevice' whether a software
// driver drew it (rhi::Device::isSoftware), which --reference then doesn't compare.
auto compareToReference(const Options& options, std::span<const std::byte> pixels, rhi::Extent2D extent, bool softwareDevice) -> std::expected<void, std::string>;
// checks/gameplay.cpp: the saved frame 'file', which must have the size 'extent', against --reference's or
// --compare's PNG (compareToReference).
auto compareFrame(const Options& options, const std::filesystem::path& file, rhi::Extent2D extent, bool softwareDevice) -> std::expected<void, std::string>;
// checks/offscreen.cpp: writes 'pixels' (RGBA8) as a PNG, for --screenshot.
auto savePng(const std::string& path, std::span<const std::byte> pixels, rhi::Extent2D extent) -> std::expected<void, std::string>;
}
