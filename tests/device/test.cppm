// The aegis-test harness: harness.cpp sets up the device and renders the triangle, checks/*.cpp hold the checks
// it runs, one file per group, checks/scene.cpp runs --scene and --check through the app (aegis::Engine), checks/scene/*.cpp
// hold the scene checks --check names, one per file (:scene_check), checks/gameplay.cpp and checks/movement.cpp and
// checks/shots.cpp run --gameplay, --movement and --shots through the app with the Examples game, and main.cpp parses the
// arguments.
export module aegis.test;

export import :scene_check;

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
// The atrium, its arcades and its courtyard under the sun, in the sample project: what --auto-exposure loads.
inline constexpr std::string_view sponzaSceneFile{ "scenes/sponza.scene" };
// A character walking into five boxes, a spawner, a moving platform, a contact sound and a looping ambient hum, in the
// sample project, played by the Examples game's scripts: what --gameplay runs.
inline constexpr std::string_view gameplaySceneFile{ "scenes/gameplay.scene" };
// A course for a first-person character (a gap, a wall to run along, a beam to slide under, a jump pad, checkpoints and a
// kill zone), in the sample project, played by the Examples game's scripts: what --movement runs.
inline constexpr std::string_view movementSceneFile{ "scenes/movement.scene" };
// The scene file --shots plays: the firing range (docs/effects.md).
inline constexpr std::string_view shotsSceneFile{ "scenes/firing_range.scene" };
// DamagedHelmet under the sky with a canvas showing ui/test.ui and a PressCounter script, in the sample project: what
// --ui plays.
inline constexpr std::string_view uiSceneFile{ "scenes/ui.scene" };
// DamagedHelmet under the sky with a canvas showing ui/controls.ui (settings in a ScrollContainer, a Name LineEdit, a
// Quality OptionButton, an Items ItemList and a Status Label) and a ControlsGallery script, in the sample project: what
// --controls plays.
inline constexpr std::string_view controlsSceneFile{ "scenes/controls.scene" };

// What --list prints instead of a run.
enum class CheckList : std::uint8_t
{
    None,
    Table, // --list: a line per scene check
    CTest, // --list=ctest: their add_test and set_tests_properties calls
};

struct Options
{
    bool headless{ false };
    std::uint32_t frames{ 0 }; // 0: until the window is closed
    bool scene{ false };       // Render the test scene file through the app instead of the triangle (runScene)
    // With --scene: the scene file, relative to the sample project's content
    std::string sceneFile{ testSceneFile };
    // The scene check to run (SceneCheckInfo::name). Sets scene, sceneFile, frames and noOverlay
    std::optional<std::string> check;
    CheckList list{ CheckList::None };
    std::string buildType; // With --list=ctest: CMAKE_BUILD_TYPE, as only Debug builds compare with references
    std::string golden;    // With --list=ctest: the folder of the reference images
    // With --scene: the shell's graph revision (ShellReply::graphRevision), set from onStartup on and stepped once
    // (graphRevisionFrame), must rebuild the frame graph exactly once more
    bool graphRevision{ false };
    bool gpuDriven{ false };         // With --scene: the GPU-driven (mesh shader) geometry path
    bool mutateScene{ false };       // With --scene: change the loaded scene while frames are in flight (see SceneShell::mutateScene)
    bool mirror{ false };            // With --scene: mirror the helmet (a scale of -1 on x), which must not turn it inside out
    bool unlit{ false };             // With --scene: an unlit cube next to a PBR one, whose colour the last frame must show
                                     // unlit (see SceneShell::addUnlitCubes)
    bool blend{ false };             // With --scene: two overlapping half-transparent cubes in front of the helmet, drawn by the
                                     // forward pass alone, back to front (see SceneShell::addBlendedCubes)
    bool blendSwap{ false };         // With --blend: the two cubes swap places, so the one added first is the farther
    bool blendAdditive{ false };     // With --blend: the two cubes add their light to what is behind them (AlphaMode::Additive)
    bool billboards{ false };        // With --scene: three billboards in front of the helmet, a textured one, a glowing one
                                     // and a beam, one of each blend (see SceneShell::addBillboards)
    bool particles{ false };         // With --scene: a smoke and a spark emitter in front of the helmet (see
                                     // SceneShell::addParticleEmitters)
    bool viewModel{ false };         // With --scene: a wall close to the main camera and a cube with a ViewModel that reaches
                                     // through it, which must show whole (see SceneShell::addViewModel)
    bool decals{ false };            // With --scene: a cube left of the helmet with two decals, one over its edge and a turned
                                     // one whose box the camera is in (see SceneShell::addDecals)
    bool emissive{ false };          // With --scene: a cube in front of the helmet whose emissive is far brighter than white, so
                                     // that it blooms (see SceneShell::addEmissiveCube)
    bool doubleSided{ false };       // With --scene: an unlit, double-sided plane with its back to the main camera, whose colour
                                     // the last frame must show (see SceneShell::addBackFacingPlane)
    std::string screenshot;          // Headless: save the last frame here as PNG
    std::string compare;             // Headless: fail unless the last frame matches this PNG (see compareToReference()), a
                                     // reference image by its rule (--reference) or another run's frame within a tolerance (--compare)
    std::optional<int> tolerance;    // The largest per-channel difference (0-255) a pixel may have; none with --reference
    std::string image;               // Compare this PNG with --reference's or --compare's instead of a frame, with no device
                                     // (see compareImage): a game's screenshot against its reference
    bool noOverlay{ false };         // With --scene: leave the stats window out, its per-frame timings change every run
    bool view{ false };              // With --scene: render through a second camera into a view of its own size, which
                                     // --screenshot, --reference and --compare then read (see viewExtent)
    bool views{ false };             // With --scene: render two views of different sizes in one frame, the main camera's and a
                                     // second camera's, and check each against the view rendered alone (see SceneShell::checkViews);
                                     // --screenshot then writes one PNG per view
    bool worlds{ false };            // With --scene: render a second world from the scene file in the middle third of the
                                     // frames (see SceneShell::switchWorlds)
    bool postProcess{ false };       // With --scene: give the main camera a PostProcess (postProcessSettings), and rebuild the
                                     // frame graph halfway (a view for the first half of the frames, none after it)
    bool postProcessVolume{ false }; // With --scene: --post-process's run, its settings on an unbounded PostProcessVolume
                                     // instead of the main camera, beside a box volume of other settings the camera is
                                     // out of (postProcessBoxSettings); sets postProcess too
    bool colorGrading{ false };      // With --post-process: its settings graded (colorGradingSettings): a white balance,
                                     // contrast, saturation and a vignette
    bool fog{ false };               // With --scene: a HeightFog below the main camera, which scatters the sun (fogSettings)
    std::string colorLut;            // With --post-process: the main camera's PostProcess::colorLut, by its path in the
                                     // project's content or else the engine's (neutral_lut.png)
    bool movingCamera{ false };      // With --scene: render through a camera that moves past the helmet, then cuts to a pose facing
                                     // the sky, and check that no history from before the cut shows (see SceneShell::checkCameraCut)
    bool autoExposure{ false };      // Load the Sponza scene (sponzaSceneFile) with auto exposure, hold the camera in an arcade, move it
                                     // into the courtyard and hold it there, and check the frame lands near middle grey at the end of
                                     // each hold (see SceneShell::checkAutoExposure)
    bool noSamples{ false };         // Skip the checks that load the sample project (games/examples/project/ not checked out)
    // With --scene: shade every pixel with every light, the lighting settings' clusteredLights off (disableClusteredLights)
    bool noClusteredLights{ false };
    // With --scene: render without screen-space ambient occlusion, its settings' enabled off (disableAmbientOcclusion)
    bool noAmbientOcclusion{ false };
    // With --scene: render without temporal AA, its settings' enabled off (disableTemporalAa): no jitter, so the
    // ambient occlusion's noise holds still
    bool noTemporalAa{ false };
    // With --scene: the lighting settings' viewMode, by its save name (setViewMode), such as "Normal": the image shows that
    // channel of the G-buffer alone
    std::optional<std::string> viewMode;
    // With --scene: the scene's assets load in the background; the world is reset while their jobs run, which drops them,
    // and the scene loads again, twice; every slot publishes (see SceneShell::checkResetDuringLoad)
    bool resetDuringLoad{ false };
    bool spawn{ false };        // With --scene: a script spawns the engine's cube and destroys it again (see SceneShell::checkSpawn)
    bool saveGame{ false };     // With --scene: a script saves the world, the shell changes it and the script loads it back
                                // (see SceneShell::checkSaveGame)
    bool lateReady{ false };    // With --scene: a static renderer whose mesh slot is reserved pending is drawn once the slot
                                // fills, frames later (see SceneShell::checkLateReady)
    bool culling{ false };      // With --scene: a cube added behind the main camera is counted culled in the main view, not
                                // drawn, on either geometry path, and on the GPU-driven one a cube behind a box occluded
                                // (see SceneShell::checkCulling and checkOcclusion; that needs 45 frames)
    bool cascades{ false };     // With --scene: remove the directional light, give it back with one cascade, then raise its
                                // count to three, and check each cascade's shadow map follows (see SceneShell::checkCascades)
    bool shadowAtlas{ false };  // With --scene: turn the spot light's castsShadows off, then the point light's on and off, and
                                // check "ShadowAtlas" is full only while one casts (see SceneShell::checkShadowAtlas)
    bool unload{ false };       // With --scene: switch to an empty scene a third of the way in, which must release the scene's
                                // assets, and load the scene again at two thirds (see SceneShell::checkUnload)
    bool materialFile{ false }; // Headless: a scene in a temporary project renders with its material file, and again after the
                                // file changed (see runMaterialFile)
    bool hotReload{ false };    // Headless: a texture of a temporary project changed, deleted and written back while the engine
                                // runs reaches the frame through a rescan and a reload (see runHotReload)
    bool memory{ false };       // Headless: create a frame graph with a resource of each kind on a device of its own, and check
                                // the device's memory stats and the sizes the graph reports (see runMemory)
    bool canvas{ false };       // Headless: draw a fixed draw list through the canvas pass and check its pixels (see runCanvas)
    bool ui{ false };           // Headless: play the UI scene (uiSceneFile), click its canvas and read it back (see runUi)
    bool controls{ false };     // Headless: play the controls scene (controlsSceneFile) through the platform's events alone and
                                // check each control's events (see runControls); --screenshot and --reference take its
                                // last frame, the Quality's list open
    bool flow{ false };         // Headless: change scenes, start one again and quit as a game's scripts do, and play the
                                // Examples game from its menu through its level (see runFlow)
    bool debugLines{ false };   // Headless: draw debug lines over the test scene through a view of its own and read them
                                // back (see runDebugLines); with --gpu-driven, on that path
    bool viewWorlds{ false };   // Headless: render a second world into a view of its own beside the test scene's and compare
                                // each view with itself rendered alone (see runViewWorlds); with --gpu-driven, on that path
    bool gameplay{ false };     // Headless: run the gameplay scene (gameplaySceneFile) for the same simulated time at three frame
                                // times with scripted input, and check that it plays the same, scores on its HUD and pauses
                                // through its pause menu, by a click and by the platform's keys (see runGameplay);
                                // --reference checks the last timed run's last frame, and the frame its pause menu shows in
                                // against the reference beside it named <name>-menu.png; --screenshot saves that one there too
    bool movement{ false };     // Headless: play the movement scene's course (movementSceneFile) from recorded input at three frame
                                // rates, and check that each run passes its checkpoints and ends at the same place, and that a
                                // fall respawns at the checkpoint (see runMovement); --screenshot saves the last run's last frame
    bool shots{ false };        // Headless: fire the weapon of the firing range (shotsSceneFile) and follow the impact and the
                                // tracer each shot leaves (see runShots); with --gpu-driven, on that path. --screenshot and
                                // --reference take its last frame: a tracer, sparks and three marks
    // Headless: show the frame-graph texture of this full name (such as "Main/Depth") through a TextureInspectPass in the
    // main view and read "Main/Inspect" back (see runInspect); with --gpu-driven, on that path. --screenshot saves "Inspect"
    std::string inspect;
    std::uint32_t inspectMip{ 0 };                      // --inspect-mip: the mip shown
    std::uint32_t inspectLayer{ 0 };                    // --inspect-layer: the layer shown
    std::pair<float, float> inspectRange{ 0.0f, 1.0f }; // --inspect-range: the values shown as black and as white
};

// --scene: the target's size. --view: the view's size, unlike the target's, and the one it is resized to halfway.
// --views, --view-worlds: the main view has viewExtent, the second camera's or world's view sideViewExtent.
inline constexpr rhi::Extent2D sceneExtent{ 800, 600 };
inline constexpr rhi::Extent2D viewExtent{ 480, 270 };
inline constexpr rhi::Extent2D resizedViewExtent{ 400, 300 };
inline constexpr rhi::Extent2D sideViewExtent{ 320, 240 };
// --moving-camera: the frame of the camera cut, and how many frames later the converged frame is compared with it.
inline constexpr std::uint32_t cameraCutFrame{ 40 };
inline constexpr std::uint32_t cameraCutSettleFrames{ 20 };
// --graph-revision: the frame whose reply steps the shell's graph revision; the frame graph is rebuilt at the next one.
inline constexpr std::uint32_t graphRevisionFrame{ 10 };
// --auto-exposure: the frames the camera holds in the arcade, moves into the courtyard and holds there (60 per second
// headless): a quarter second each, as Sponza costs 0.3-0.4 s a frame on lavapipe. autoExposureSettings adapts fast
// enough to converge within a hold.
inline constexpr std::uint32_t autoExposureHoldFrames{ 15 };
inline constexpr std::uint32_t autoExposureMoveFrames{ 15 };
// --canvas: the target's size.
inline constexpr rhi::Extent2D canvasExtent{ 480, 320 };
// --debug-lines: the size of the view it reads back.
inline constexpr rhi::Extent2D debugLinesExtent{ 640, 480 };
// --inspect: the target's size, and so the main view's and its "Inspect"'s.
inline constexpr rhi::Extent2D inspectExtent{ 640, 480 };
// --gameplay: the target's size, small since it renders about 1800 frames, and 16:9 as the HUD's 1920x1080 reference
// resolution, large enough that its text and the pause menu's are legible in the reference images.
inline constexpr rhi::Extent2D gameplayExtent{ 640, 360 };
// --movement: the target's size, small since it renders about 3200 frames and reads none of them.
inline constexpr rhi::Extent2D movementExtent{ 320, 180 };
// --shots: the target's size, small since it renders about 450 frames, and large enough that the marks show their shape.
inline constexpr rhi::Extent2D shotsExtent{ 640, 360 };
// --ui: the size of the view it reads back, half the canvas's reference resolution.
inline constexpr rhi::Extent2D uiExtent{ 640, 360 };
// --controls: the size of the view it plays and reads back, 3/4 of the canvas's reference resolution, so the default
// theme's 16-unit text stays legible in the reference image.
inline constexpr rhi::Extent2D controlsExtent{ 960, 540 };
// --flow: the target's size, small since its frames are only checked for validation errors, and 16:9 as the menus' 1920x1080
// reference resolution.
inline constexpr rhi::Extent2D flowExtent{ 320, 180 };

// scene_check.cpp: --list, the scene checks as Options::list says, or an error if two have one name. 'program' is this
// executable, as the tests start it. Creates no device. Returns the exit code.
auto listSceneChecks(const Options& options, std::string_view program) -> int;
// checks/scene.cpp: --scene, the test scene file loaded and run by aegis::Engine (see the Options), and --check, a scene
// check run in it. Returns the exit code.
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
// checks/gameplay.cpp: --gameplay, the gameplay scene at three frame times (see the Options). Returns the exit code.
auto runGameplay(const Options& options) -> int;
// checks/movement.cpp: --movement, the movement scene's course at three frame rates and a fall off its start platform (see
// the Options). Returns the exit code.
auto runMovement(const Options& options) -> int;
// checks/shots.cpp: --shots, the firing range played with the Examples game's Weapon script through the headless engine's
// input. Each press leaves one impact and one tracer; an impact on the moving target moves with it and one on the wall
// stays; its sparks live, then die; and after ten shots and a wait the world has as many entities as before. Returns the
// exit code.
auto runShots(const Options& options) -> int;
// checks/ui.cpp: --ui, the UI scene played with the Examples game's module: a synthetic click on its canvas's Button
// (Engine::feedCanvasInput) that its PressCounter script counts into a Label, its document read back where the layout
// puts its controls, then hidden, hot-reloaded and switched to another document through its field. Returns the exit
// code.
auto runUi(const Options& options) -> int;
// checks/controls.cpp: --controls, the controls scene played with the Examples game's module through the headless
// engine's input alone: wheel steps and Tab scroll its settings, a click, typed characters and the editing keys fill and
// submit its Name field (whose W the scene's ControlsGallery script must not see), PageDown and Enter activate one of
// its 10,000 items, and Space, Down and Enter pick a quality from its dropdown, which the last frame shows open again.
// Returns the exit code.
auto runControls(const Options& options) -> int;
// checks/game_flow.cpp: --flow, a game's flow asked for as its scripts ask (scripting::SceneChanges): a scene change, a
// restart, scenes that are refused or don't load, a created world's own change, and a quit that ends the run; then the
// Examples game's own flow (checkFlowSample). Returns the exit code.
auto runFlow() -> int;
// checks/game_flow_sample.cpp: --flow's second part, scenes/flow_menu.scene and flow_level.scene played with the Examples
// game's module by clicks and keys, in two engines that keep their files in 'saves'. Returns what failed.
auto checkFlowSample(const std::filesystem::path& saves) -> std::vector<std::string>;
// checks/debug_lines.cpp: --debug-lines, the test scene rendered into a view of its own through a camera facing its first
// mesh, with a render_passes::DebugLinePass its shell adds: a line through the mesh drawn whole beside it and dimmed
// behind its front, then a box and a sphere around the mesh and a grid under it, which --screenshot saves. Returns the
// exit code.
auto runDebugLines(const Options& options) -> int;
// checks/view_worlds.cpp: --view-worlds, the test scene in the view "Main" and the animation scene in "Second", a view with a
// world of its own (RenderView::world), through the engine: each renders alone as it does beside the other, and the main
// view's mode, the shown canvases, a third world in "Second" and the second world's end each change one view only.
// --screenshot saves "Main" at the end. Returns the exit code.
auto runViewWorlds(const Options& options) -> int;
// checks/inspect.cpp: --inspect, the test scene through the main camera with a render_passes::TextureInspectPass its shell
// adds for the named texture, whose "Main/Inspect" is read back after 60 frames (Engine::readTexture) and must not be one
// colour; --screenshot saves it. Returns the exit code.
auto runInspect(const Options& options) -> int;

// checks/canvas.cpp: --canvas, a fixed draw list (a rounded box with a border and a shadow, a nine-slice box, text at two
// sizes and a clipped box) drawn through ui::CanvasPass onto a view's "Final", on a device of its own. Needs no sample
// project. Returns the exit code.
auto runCanvas(const Options& options) -> int;

// checks/memory.cpp: --memory, the device's memory stats per heap (Device::memoryStats) before, with and after a frame graph
// holding a resource of each kind, and the sizes its pool reports (ResourcePool::memorySize), on a device of its own. Needs
// no sample project. Returns the exit code.
auto runMemory(const Options& options) -> int;

// checks/offscreen.cpp: --image, the file compared with --reference's or --compare's as a last frame is
// (compareToReference), its diff image next to it. Creates no device. Returns the exit code.
auto compareImage(const Options& options) -> int;
// checks/material_file.cpp: --material-file, a scene that names a material file rendered four times by fresh engines: the
// file, the file changed, an edited copy applied to the loaded material, and an unlit, additive file. Needs no sample
// project. Returns the exit code.
auto runMaterialFile(const Options& options) -> int;
// checks/hot_reload.cpp: --hot-reload, a texture of a temporary project rewritten, deleted and written back while one engine
// renders it, each change rescanned and reloaded (AssetLibrary::reload). Needs no sample project. Returns the exit code.
auto runHotReload(const Options& options) -> int;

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

        cmd->begin(true);
        record(*cmd);
        cmd->end();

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
    std::vector<FrameTimer> m_frameTimers;
    std::uint32_t m_timedFrames{ 0 };
    std::uint32_t m_frameTimeErrors{ 0 };
    double m_frameTimeTotalMs{ 0.0 };

    std::pair<std::uint32_t, std::uint32_t> m_windowedExtent; // Before stepMode's switch to fullscreen
    std::pair<int, int> m_windowedPlace;
    bool m_modeVerified{ false };                                     // stepMode saw the window back at both
    rhi::PresentMode m_askedPresentMode{ rhi::PresentMode::Mailbox }; // The renderer's default, then stepPresentMode's
    bool m_presentModesVerified{ false };                             // stepPresentMode saw all three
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
// checks/scene/helpers.cpp: 'root' and its descendants.
auto subtree(world::Registry& registry, world::Entity root) -> std::vector<world::Entity>;
// checks/scene/helpers.cpp: an instance of the model 'model', or of the model file 'path' in the sample project, as a root
// entity, with its entities at once: the model is loaded first, so its scene loads at once instead of in the background
// (serialize::PendingInstance), and a check can edit them in the frame it adds it.
auto instantiateLoaded(AssetLibrary& library, world::World& world, assets::AssetId model) -> std::expected<world::Entity, AssetLibraryError>;
auto instantiateModel(AssetLibrary& library, world::World& world, std::string_view path) -> std::expected<world::Entity, std::string>;
// checks/scene/helpers.cpp: gives the main camera, unless it has a PostProcess, one that is darker than the sky needs, with
// bloom from the brightest colors alone, so the bloom of a glow shows (verifyGlow).
auto addSpriteSettings(world::World& world) -> void;
// The color of the unlit things the checks add. Pure channels survive tone mapping and gamma exactly where they are 0, so
// any light on them shows as red.
inline constexpr math::Float3 unlitColor{ 0.0f, 1.0f, 1.0f };
// checks/scene/helpers.cpp: the main camera's PostProcess turns bloom off and tone maps with Reinhard at exposure 1, so
// unlitColor reaches the last frame as unlitPixels expects.
auto showUnlitColor(world::World& world) -> std::expected<void, std::string>;
// checks/scene/helpers.cpp: how many of 'pixels' (RGBA8) show unlitColor as it is: Reinhard maps 1 to 0.5, which gamma 2.2
// or an sRGB target encodes as about 186 to 188, and 0 stays exactly 0 in red.
auto unlitPixels(std::span<const std::byte> pixels) -> std::size_t;
// checks/scene/helpers.cpp: the bloom around 'what', an orange square (--billboards) or the front of a cube over the
// helmet's visor, is a glow, not a flat veil: over the dark visor above it, red is much brighter right at its edge than a
// few percent of the frame's height further up. Measured on the dev GPU: about 65 apart for the square, and 9 while bloom
// kept only its smallest mip; 43 for the cube, and no brighter at the edge with an emissiveStrength of 1 or an "Emissive"
// target of 8 bits.
auto verifyGlow(std::span<const std::byte> pixels, rhi::Extent2D extent, std::string_view what) -> std::expected<void, std::string>;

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
