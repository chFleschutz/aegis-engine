// A scene check (aegis-test --check <name>): one file in checks/scene/ that defines a SceneCheck and registers it with
// what CTest needs to run it. The scene shell (checks/scene.cpp) calls its hooks, scene_check.cpp lists the checks.
export module aegis.test:scene_check;

import std;
import aegis.engine;
import aegis.render_graph;
import aegis.render_passes;
import aegis.rhi;
import aegis.world;

export namespace aegis::test
{
// DamagedHelmet under the Kloppenheim sky, a camera and three lights, in the sample project: what --scene loads, and a
// check that names no other scene.
inline constexpr std::string_view testSceneFile{ "scenes/tests/aegis_test.scene" };

// The geometry paths a check runs on: the CPU-driven one, and with --gpu-driven the GPU-driven (mesh shader) one.
enum class CheckPaths : std::uint8_t
{
    Both,
    CpuDriven,
    GpuDriven,
};

struct SceneCheckInfo
{
    std::string_view name;              // --check's, unique; the test is aegis-test-<name>, on the GPU-driven path aegis-test-<name>-gpu-driven
    std::string_view summary;           // What it checks, in one line, for --list
    std::uint32_t frames{ 30 };         // How many it renders, and the fewest --frames may ask for
    std::uint32_t framesGpuDriven{ 0 }; // On the GPU-driven path, where that needs another count; 0: 'frames'
    std::string_view reference{};       // The image in tests/device/golden/ its last frame must match; empty: none
    std::string_view sameFrameAs{};     // The check whose last frame, on the same path, its own must match but for rounding
    CheckPaths paths{ CheckPaths::Both };
    std::vector<std::string_view> labels{};          // CTest labels beside those every device test has, such as "long"
    std::vector<std::string_view> labelsGpuDriven{}; // More of them, for the run on the GPU-driven path alone
    std::string_view scene{ testSceneFile };         // The scene file, relative to the sample project's content
    bool loadsInBackground{ false };                 // The scene's assets still load in the first frames, instead of before them

    [[nodiscard]] auto runsOn(bool gpuDriven) const -> bool { return paths != (gpuDriven ? CheckPaths::CpuDriven : CheckPaths::GpuDriven); }
    [[nodiscard]] auto framesOn(bool gpuDriven) const -> std::uint32_t { return gpuDriven && framesGpuDriven != 0 ? framesGpuDriven : frames; }
};

// One run of a check.
struct SceneRun
{
    std::uint32_t frames{ 0 }; // How many the run renders
    bool gpuDriven{ false };
    std::string_view scene;       // The scene file
    std::size_t slotsBefore{ 0 }; // The asset library's slots before the scene loaded
};

// What a check does in its run, by the points the scene shell calls it at, in the order below. Override the ones it
// needs. An error fails the run, which goes on. 'frame' counts the frames from 0.
class SceneCheck
{
public:
    SceneCheck() = default;
    SceneCheck(const SceneCheck&) = delete;
    SceneCheck(SceneCheck&&) = delete;
    virtual ~SceneCheck() = default;

    auto operator=(const SceneCheck&) -> SceneCheck& = delete;
    auto operator=(SceneCheck&&) -> SceneCheck& = delete;

    // Shell::onStartup, once the scene has loaded: registers scripts, fills the reply the first frame reads.
    virtual auto onStartup(Engine& engine, ShellReply& first) -> std::expected<void, std::string> { return {}; }
    // Shell::buildGraph, before 'frame': declares passes for a main view. The first build comes after onStartup.
    virtual auto buildGraph(render_graph::GraphBuilder& graph, const render_passes::DefaultPassesDesc& desc,
        const render_passes::ViewContext& view, std::uint32_t frame) -> std::expected<void, std::string> { return {}; }
    // In the first frame, before beforeUpdate: edits the scene as its file left it. No system has run yet, so nothing has
    // a global transform.
    virtual auto setUp(world::World& world, AssetLibrary& assets) -> std::expected<void, std::string> { return {}; }
    // In each frame at the safe point, before and after the shell asks for the main world's update (FrameContext::update).
    // The world updates after both, so both see it as the last frame left it. afterUpdate can change what the shell
    // asked for: 'context.reply.updates' cleared stops the world for this frame.
    virtual auto beforeUpdate(FrameContext& context, std::uint32_t frame) -> std::expected<void, std::string> { return {}; }
    virtual auto afterUpdate(FrameContext& context, std::uint32_t frame) -> std::expected<void, std::string> { return {}; }
    // The views to render (ShellReply::renderViews); none: the main camera onto the target. Asked for frame 0 after
    // onStartup, then for the next frame after each afterUpdate: 'frame' renders into views of these names and sizes. A
    // camera counts a frame earlier, in the frame that asks.
    [[nodiscard]] virtual auto views(std::uint32_t frame) const -> std::vector<RenderView> { return {}; }
    // Shell::onShutdown, before the engine goes: lets go of what the check holds of it (assets, materials), as the check
    // outlives it.
    virtual void onShutdown() {}
    // Once the engine is gone, whatever failed: checks what the run counted.
    virtual auto afterRun() -> std::expected<void, std::string> { return {}; }
    // Headless, when nothing failed: the last frame (RGBA8), called once per view where it rendered several.
    virtual auto verify(std::span<const std::byte> pixels, rhi::Extent2D extent) -> std::expected<void, std::string> { return {}; }

    // runScene's, before the first hook.
    void startRun(const SceneRun& run) { m_run = run; }

protected:
    [[nodiscard]] auto run() const -> const SceneRun& { return m_run; }
    [[nodiscard]] auto isLastFrame(std::uint32_t frame) const -> bool { return frame + 1 == m_run.frames; }

private:
    SceneRun m_run;
};

struct RegisteredSceneCheck
{
    SceneCheckInfo info;
    std::unique_ptr<SceneCheck> (*create)();
};

// scene_check.cpp: the registered checks, by name. Complete once main runs.
auto sceneChecks() -> const std::vector<RegisteredSceneCheck>&;
// scene_check.cpp: the check of this name, or null.
auto findSceneCheck(std::string_view name) -> const RegisteredSceneCheck*;
// scene_check.cpp: RegisterSceneCheck's.
auto registerSceneCheck(RegisteredSceneCheck check) -> void;

// Registers 'Check' before main runs: one const object at namespace scope in the check's file. The file is a source of
// aegis-test, so nothing else has to name it.
template<std::derived_from<SceneCheck> Check>
struct RegisterSceneCheck
{
    explicit RegisterSceneCheck(SceneCheckInfo info)
    {
        registerSceneCheck({ .info = std::move(info), .create = []() -> std::unique_ptr<SceneCheck> { return std::make_unique<Check>(); } });
    }
};
}
