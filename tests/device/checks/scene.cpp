module;

#include <imgui.h>
#include <stb/stb_image.h>

module aegis.test;

import std;
import aegis.assets;
import aegis.engine;
import aegis.math;
import aegis.particles;
import aegis.paths;
import aegis.render_bridge;
import aegis.render_graph;
import aegis.render_passes;
import aegis.rhi;
import aegis.scripting;
import aegis.serialize;
import aegis.world;

#ifdef AEGIS_TEST_EXAMPLES
// The Examples game's module (AEGIS_GAME_MODULE in games/examples/game.cpp), declared as checks/gameplay.cpp does: every
// scene the check loads is one of the samples, the Examples game's project, so it may use the game's scripts.
extern "C++"
{
namespace aegis::launch
{
auto gameModule() -> ::aegis::GameModule;
}
}
#endif

namespace aegis::test
{
namespace
{
// What the shell found, read once the engine (and the shell with it) is gone.
struct SceneResult
{
    std::vector<std::string> errors;
    rhi::Extent2D view{ viewExtent }; // --view: the view's size in the last frame
    std::uint32_t viewShown{ 0 };     // --view: frames whose UI showed the view (Presentation::uiTexture)
    std::size_t slotsBefore{ 0 };     // --unload, --reset-during-load: the asset library's slots before the scene loaded
    // --graph-revision: for each Shell::buildGraph call, the frame it ran before
    std::vector<std::uint32_t> graphBuilds;
};

// --unload: an ID no asset has, loaded as a material, which fails and gets the fallback material.
constexpr assets::AssetId missingMaterial{ 0x7e5a1c3b9d2f4068 };

// --views: the views, by name; the main one renders through the main camera.
constexpr std::string_view mainView{ "Main" };
constexpr std::string_view sideView{ "Side" };

// The static entities of 'registry' a geometry pass draws: those with a mesh and a material.
auto drawableStatic(world::Registry& registry) -> std::uint32_t
{
    std::uint32_t count{ 0 };
    for (auto&& [entity, renderer] : registry.view<MeshRenderer>().each())
    {
        if (renderer.mesh && renderer.material && !registry.has<DynamicTag>(world::Entity{ entity }))
            ++count;
    }
    return count;
}

// The static instances the instance pass wrote in the last frame; none on the CPU-driven path, which has no such pass.
auto writtenStatic(const render_graph::FrameGraph& frameGraph) -> std::optional<std::uint32_t>
{
    for (const auto* pass : frameGraph.passes())
    {
        if (const auto* instances = dynamic_cast<const render_passes::InstanceUpdatePass*>(pass))
            return instances->staticCount();
    }
    return std::nullopt;
}

// Whether the G-buffer pass of 'frameGraph' holds the G-buffer pipeline of 'variant': GpuDrivenGeometryPass on the
// GPU-driven path, GeometryPass's StaticMeshRenderSystem (counter-clockwise front faces) on the CPU-driven one.
auto hasGeometryPipeline(const render_graph::FrameGraph& frameGraph, const assets::MaterialVariant& variant) -> bool
{
    using render_passes::GeometryPath;
    using render_passes::Technique;
    for (const auto* pass : frameGraph.passes())
    {
        // A shadow view's geometry pass draws depth only. A main view's two passes prepare the same pipelines; the
        // first creates the G-buffer.
        const auto* gpuDriven = dynamic_cast<const render_passes::GpuDrivenGeometryPass*>(pass);
        if (gpuDriven && gpuDriven->technique() == Technique::GBuffer && gpuDriven->phase() != render_passes::OcclusionPhase::Second)
            return gpuDriven->pipelines().contains({ .technique = Technique::GBuffer, .variant = variant, .path = GeometryPath::GpuDriven });
        const auto* geometry = dynamic_cast<const render_passes::GeometryPass*>(pass);
        if (geometry && geometry->technique() == Technique::GBuffer)
        {
            for (const auto& system : geometry->renderSystems())
            {
                if (const auto* meshes = dynamic_cast<const render_passes::StaticMeshRenderSystem*>(system.get()))
                    return meshes->pipelines().contains({ .technique = Technique::GBuffer, .variant = variant, .path = GeometryPath::CpuDriven });
            }
        }
    }
    return false;
}

// Whether the forward pass of 'frameGraph' holds the forward pipelines of 'variant', for both front faces (mirrored
// instances draw with the clockwise one): ForwardPass's StaticMeshRenderSystem, on both geometry paths.
auto hasForwardPipeline(const render_graph::FrameGraph& frameGraph, const assets::MaterialVariant& variant) -> bool
{
    using render_passes::GeometryPath;
    using render_passes::Technique;
    for (const auto* pass : frameGraph.passes())
    {
        const auto* forward = dynamic_cast<const render_passes::ForwardPass*>(pass);
        if (!forward)
            continue;
        for (const auto& system : forward->renderSystems())
        {
            const auto* meshes = dynamic_cast<const render_passes::StaticMeshRenderSystem*>(system.get());
            if (!meshes || meshes->technique() != Technique::Forward)
                continue;
            return std::ranges::all_of(std::array{ rhi::FrontFace::CounterClockwise, rhi::FrontFace::Clockwise }, [&](rhi::FrontFace frontFace) {
                return meshes->pipelines().contains({ .technique = Technique::Forward, .variant = variant, .path = GeometryPath::CpuDriven, .frontFace = frontFace });
            });
        }
    }
    return false;
}

// --culling: every view's draw counts on either geometry path (render_passes::viewDrawCounts), checked to list each view
// of the plan in its order: the default graph gives every view a geometry pass. The main view's come first.
auto planViewCounts(const FrameContext& frame) -> std::expected<std::vector<render_passes::ViewDrawCounts>, std::string>
{
    const auto& plan = frame.presentation.viewPlan();
    auto views = render_passes::viewDrawCounts(frame.frameGraph, plan);
    const auto names = views | std::views::transform(&render_passes::ViewDrawCounts::view) | std::ranges::to<std::vector>();
    const auto planned = plan.views() | std::views::transform(&render_passes::ViewPlan::View::name) | std::ranges::to<std::vector>();
    if (names != planned)
        return std::unexpected{ std::format("the views counted are {}, the plan's {}", names, planned) };
    return views;
}

// --culling: each view's counts as "<view> <drawn>/<culled>/<occluded>", or "<view> none" for one without a camera.
auto describeCounts(std::span<const render_passes::ViewDrawCounts> views) -> std::string
{
    std::string text;
    for (const auto& [view, counts] : views)
    {
        if (!text.empty())
            text += ", ";
        text += counts ? std::format("{} {}/{}/{}", view, counts->drawn, counts->culled, counts->occluded) : std::format("{} none", view);
    }
    return text;
}

// --culling: whether 'frameGraph' culls a view in two phases (the GPU-driven path's main views), so it counts occlusion.
auto cullsOcclusion(const render_graph::FrameGraph& frameGraph) -> bool
{
    return std::ranges::any_of(frameGraph.passes(), [](const render_graph::RenderPass* pass) {
        const auto* culling = dynamic_cast<const render_passes::CullingPass*>(pass);
        return culling && culling->phase() == render_passes::OcclusionPhase::Second;
    });
}

// The counts as "<drawn> drawn, <culled> culled, <occluded> occluded".
auto describe(const render_passes::DrawCounts& counts) -> std::string
{
    return std::format("{} drawn, {} culled, {} occluded", counts.drawn, counts.culled, counts.occluded);
}

// 'root' and its descendants.
auto subtree(world::Registry& registry, world::Entity root) -> std::vector<world::Entity>
{
    std::vector<world::Entity> entities{ root };
    for (std::size_t i = 0; i < entities.size(); ++i)
    {
        for (auto child = registry.get<Children>(entities[i]).first; child;
            child = registry.get<Siblings>(child).next)
            entities.push_back(child);
    }
    return entities;
}

// --spawn: what CubeSpawner announces.
struct CubeSpawned
{
    world::Entity holder;
};

// --spawn: spawns the engine's cube as its entity's child in its first update and announces it; destroys it when the
// shell asks.
struct CubeSpawner : scripting::Script
{
    world::Entity holder;
    bool destroyNow{ false };

    void onUpdate(scripting::ScriptContext& context, float) override
    {
        if (!holder)
        {
            holder = context.spawn(assets::engine::cube, context.entity(), Transform{ .location = { 0.9f, 0.0f, 0.0f }, .scale = math::Float3{ 0.3f } });
            context.emit(CubeSpawned{ holder });
        }
        if (destroyNow)
        {
            context.destroy(holder);
            destroyNow = false;
        }
    }
};

// --save-game: what SaveGameAsker asks for in its next update, once, and the SaveGameFinished events it read. Kept
// outside the script, which the load replaces.
enum class SaveGameAsk : std::uint8_t
{
    None,
    Save,
    Load,
};
SaveGameAsk g_saveGameAsk{ SaveGameAsk::None };
std::string g_saveGameSlot;
std::vector<scripting::SaveGameFinished> g_saveGameFinished;

// --save-game: saves or loads the slot g_saveGameSlot when the shell asks, and records the answers.
struct SaveGameAsker : scripting::Script
{
    void onUpdate(scripting::ScriptContext& context, float) override
    {
        for (const auto& finished : context.events<scripting::SaveGameFinished>())
            g_saveGameFinished.push_back(finished);
        switch (std::exchange(g_saveGameAsk, SaveGameAsk::None))
        {
        case SaveGameAsk::Save:
            context.saveGame(g_saveGameSlot);
            break;
        case SaveGameAsk::Load:
            context.loadGame(g_saveGameSlot);
            break;
        case SaveGameAsk::None:
            break;
        }
    }
};

// The frames whose pass timings verifyTimings averages: the last ones read back.
constexpr std::size_t timingAverageFrames{ 100 };

// --unlit: the unlit cube's colour. Pure channels survive tone mapping and gamma exactly where they are 0, so any
// light on the cube shows as red (verifyUnlit).
constexpr math::Float3 unlitColor{ 0.0f, 1.0f, 1.0f };

// --post-process: settings far enough from the defaults that a frame rendered with the defaults fails the reference.
const PostProcess postProcessSettings{
    .toneMapping = ToneMapping::Reinhard,
    .exposure = 1.8f,
    .bloomIntensity = 0.5f,
    .bloomThreshold = 0.5f,
};

// --billboards, --particles, --decals, --emissive: darker than the sky needs, with bloom from the brightest colors alone, so the glow's bloom shows.
const PostProcess spriteSettings{
    .exposure = 0.3f,
    .bloomIntensity = 2.0f,
    .bloomThreshold = 2.0f,
    .bloomSoftThreshold = 0.0f,
};

// --color-grading: --post-process's settings graded warmer, slightly magenta, flatter in color and darker at the corners.
const PostProcess colorGradingSettings = [] {
    auto settings = postProcessSettings;
    settings.temperature = 4000.0f;
    settings.tint = 0.15f;
    settings.contrast = 1.2f;
    settings.saturation = 0.6f;
    settings.vignetteIntensity = 0.85f;
    return settings;
}();

// --view-model: how far the wall and the middle of the cube that reaches through it are from the main camera, in meters:
// at the default depth scale even the cube's near end, about 0.45 m away, is drawn beyond the camera's near plane of 0.1.
constexpr float viewModelWallDistance{ 0.7f };

// --fog: thick enough at the helmet, 3 m away, to tint it, opaque towards the horizon and thinning above it, with a
// glow towards the sun (fogSunYaw, fogSunPitch).
constexpr HeightFog fogSettings{
    .color = { 0.25f, 0.35f, 0.5f },
    .density = 0.06f,
    .heightFalloff = 0.5f,
    .sunIntensity = 3.0f,
};

// --fog: the fog's height, half a meter below the main camera (at Z 0 in the test scene).
constexpr float fogHeight{ -0.5f };

// --fog: where the sun is, so its glow is in the frame: low, right of the helmet. Radians the directional light's
// forward axis (towards the sun) turns from the camera's (+Y) to the right, and up.
constexpr float fogSunYaw{ math::radians(25.0f) };
constexpr float fogSunPitch{ math::radians(8.0f) };

// --post-process-volume: the box volume's settings, which the frame must not show: the camera is out of its blend
// distance (postProcessBoxOffset).
const PostProcess postProcessBoxSettings{
    .bloomIntensity = 2.0f,
};

// --post-process-volume: where the box volume (1 m on each side, blending in over the default 1 m) sits from the main
// camera: 2.5 m from its face, beyond the blend distance.
constexpr math::Float3 postProcessBoxOffset{ 0.0f, 0.0f, 3.0f };

// --auto-exposure: the main camera's settings. Reinhard, unlike ACES, inverts exactly (exposedLuminance), and without
// bloom the frame holds only what the meter read. It adapts at 15 per second, not the defaults' 3 and 1, so a quarter
// second's hold (autoExposureHoldFrames) leaves e^-3.75 of what the move left: the courtyard ends within 0.02 EV of
// middle grey, where the default speed up leaves it about 0.9 EV off.
const PostProcess autoExposureSettings{
    .toneMapping = ToneMapping::Reinhard,
    .exposureMode = ExposureMode::Auto,
    .adaptationSpeedUp = 15.0f,
    .adaptationSpeedDown = 15.0f,
    .bloomIntensity = 0.0f,
};

// --auto-exposure: the sun's intensity, for a courtyard much brighter than its arcades (the scene file's is 1).
constexpr float autoExposureSunIntensity{ 16.0f };

// --auto-exposure: the EV (log2) of the luminance the frame 'pixels' (RGBA8, gamma encoded with 'gamma', Reinhard tone
// mapped) had after exposure, averaged in log2 like the meter, leaving out the darkest and the brightest
// render_passes::exposureHistogramTrim of the pixels. Converged auto exposure puts it at middle grey.
auto exposedLuminance(std::span<const std::byte> pixels, float gamma) -> float
{
    std::vector<float> evs;
    evs.reserve(pixels.size() / 4);
    for (std::size_t i = 0; i + 3 < pixels.size(); i += 4)
    {
        math::Float3 linear;
        for (std::size_t channel = 0; channel < 3; ++channel)
        {
            // Undo the gamma, then Reinhard (y = x / (1 + x)); a saturated channel counts as just below white.
            const float encoded = std::min(static_cast<float>(std::to_integer<int>(pixels[i + channel])), 254.5f) / 255.0f;
            const float mapped = std::pow(encoded, gamma);
            linear[channel] = mapped / (1.0f - mapped);
        }
        const float luminance = math::dot(linear, math::Float3{ 0.2126f, 0.7152f, 0.0722f });
        evs.push_back(std::log2(std::max(luminance, 1e-6f)));
    }
    std::ranges::sort(evs);
    const auto trimmed = static_cast<std::ptrdiff_t>(static_cast<float>(evs.size()) * render_passes::exposureHistogramTrim);
    const std::span kept{ evs.begin() + trimmed, evs.end() - trimmed };
    return std::accumulate(kept.begin(), kept.end(), 0.0f) / static_cast<float>(kept.size());
}

// --views: the pixels of 'pixels' (RGBA8) that show --unlit's cube colour unlit (see verifyUnlit).
auto unlitPixels(std::span<const std::byte> pixels) -> std::size_t
{
    std::size_t count{ 0 };
    for (std::size_t i = 0; i + 3 < pixels.size(); i += 4)
    {
        const auto red = std::to_integer<int>(pixels[i]);
        const auto green = std::to_integer<int>(pixels[i + 1]);
        const auto blue = std::to_integer<int>(pixels[i + 2]);
        if (red == 0 && green >= 184 && green <= 190 && blue >= 184 && blue <= 190)
            ++count;
    }
    return count;
}

// The test's side of the app: edits the loaded scene at the safe point (--mirror, --mutate-scene, --post-process), renders it
// through a second camera into a view of its own (--view) or next to the main camera's (--views), renders a second world for a while (--worlds), draws the
// stats window, steps its graph revision (--graph-revision) and checks the frame graph's timings. Failures go to the SceneResult; the run carries on.
class SceneShell final : public Shell
{
public:
    SceneShell(const Options& options, SceneResult& result) :
        m_options{ options },
        m_result{ result }
    {
    }

    auto onStartup(Engine& engine, ShellReply& first) -> std::expected<void, EngineError> override
    {
        m_engine = &engine;
        first.renderViews = currentViews(); // The graph follows the view from the first frame on
        // --graph-revision: not 0 from the start, so the first frame rebuilds unless the graph was built for this one
        if (m_options.graphRevision)
            m_graphRevision = 1;
        first.graphRevision = m_graphRevision;
        if (m_options.spawn)
        {
            if (auto registered = scripting::registerScript<CubeSpawner>(engine.types(), "CubeSpawner"); !registered)
                m_result.errors.push_back(std::format("Registering CubeSpawner failed: {}", reflect::describe(registered.error())));
        }
        if (m_options.saveGame)
        {
            if (auto registered = scripting::registerScript<SaveGameAsker>(engine.types(), "SaveGameAsker"); !registered)
                m_result.errors.push_back(std::format("Registering SaveGameAsker failed: {}", reflect::describe(registered.error())));
            // A slot of its own, so runs at the same time don't share a file
            g_saveGameSlot = std::format("aegis-test-{:016x}", std::random_device{}() * 0x100000001ull);
        }
        return {};
    }

    void onFrame(FrameContext& frame) override
    {
        auto& registry = frame.world.registry();
        if (m_frame == 0)
            setUp(frame.world, frame.assets);
        if (m_options.unload)
        {
            if (auto checked = checkUnload(); !checked)
                m_result.errors.push_back(std::format("Asset unload check failed: {}", checked.error()));
        }
        if (m_options.resetDuringLoad)
        {
            if (auto checked = checkResetDuringLoad(); !checked)
                m_result.errors.push_back(std::format("Reset during load check failed: {}", checked.error()));
        }
        // --views compares a view rendered alone, right after a graph rebuild, with it rendered together: without
        // temporal AA, as a rebuilt view starts its history and jitter over.
        if (m_options.views && m_frame == 0)
        {
            if (auto disabled = test::disableTemporalAa(frame.frameGraph); !disabled)
                m_result.errors.push_back(std::format("Disabling temporal AA failed: {}", disabled.error()));
        }
        if (m_options.noClusteredLights && m_frame == 0)
        {
            if (auto disabled = test::disableClusteredLights(frame.frameGraph); !disabled)
                m_result.errors.push_back(std::format("Disabling clustered lights failed: {}", disabled.error()));
        }
        if (m_options.noTemporalAa && m_frame == 0)
        {
            if (auto disabled = test::disableTemporalAa(frame.frameGraph); !disabled)
                m_result.errors.push_back(std::format("Disabling temporal AA failed: {}", disabled.error()));
        }
        if (m_options.viewMode && m_frame == 0)
        {
            if (auto set = test::setViewMode(frame.frameGraph, *m_options.viewMode); !set)
                m_result.errors.push_back(std::format("Setting the view mode failed: {}", set.error()));
        }
        if (m_options.noAmbientOcclusion && m_frame == 0)
        {
            if (auto disabled = test::disableAmbientOcclusion(frame.frameGraph); !disabled)
                m_result.errors.push_back(std::format("Disabling ambient occlusion failed: {}", disabled.error()));
        }
        if (m_options.autoExposure)
        {
            m_movingCamera = autoExposureCamera();
            if (auto checked = checkAutoExposure(); !checked)
                m_result.errors.push_back(std::format("Auto exposure check failed: {}", checked.error()));
        }
        if (m_options.movingCamera)
        {
            m_movingCamera = movingCamera();
            if (auto checked = checkCameraCut(); !checked)
                m_result.errors.push_back(std::format("Camera cut check failed: {}", checked.error()));
        }
        if (m_options.unlit && m_frame == 1)
        {
            if (auto added = addUnlitCubes(frame); !added)
                m_result.errors.push_back(std::format("Adding the unlit cubes failed: {}", added.error()));
        }
        if (m_options.doubleSided && m_frame == 1)
        {
            if (auto added = addBackFacingPlane(frame); !added)
                m_result.errors.push_back(std::format("Adding the double-sided plane failed: {}", added.error()));
        }
        if (m_options.blend && m_frame == 1)
        {
            if (auto added = addBlendedCubes(frame); !added)
                m_result.errors.push_back(std::format("Adding the blended cubes failed: {}", added.error()));
        }
        if (m_options.blend && m_options.frames != 0 && m_frame + 1 == m_options.frames)
        {
            if (auto verified = verifyBlended(frame); !verified)
                m_result.errors.push_back(std::format("Blended material check failed: {}", verified.error()));
        }
        if (m_options.billboards && m_options.frames != 0 && m_frame + 1 == m_options.frames)
        {
            if (auto verified = verifyBillboards(frame.frameGraph); !verified)
                m_result.errors.push_back(std::format("Billboard check failed: {}", verified.error()));
        }
        if (m_options.particles && m_options.frames != 0 && m_frame + 1 == m_options.frames)
        {
            if (auto verified = verifyParticles(frame.frameGraph); !verified)
                m_result.errors.push_back(std::format("Particle check failed: {}", verified.error()));
        }
        if (m_options.viewModel && m_frame == 1)
        {
            if (auto added = addViewModel(frame); !added)
                m_result.errors.push_back(std::format("Adding the view model failed: {}", added.error()));
        }
        if (m_options.viewModel && m_options.frames != 0 && m_frame + 1 == m_options.frames)
        {
            if (auto verified = verifyViewModel(frame); !verified)
                m_result.errors.push_back(std::format("View model check failed: {}", verified.error()));
        }
        if (m_options.decals && m_frame == 1)
        {
            if (auto added = addDecals(frame); !added)
                m_result.errors.push_back(std::format("Adding the decals failed: {}", added.error()));
        }
        if (m_options.decals && m_options.frames != 0 && m_frame + 1 == m_options.frames)
        {
            if (auto verified = verifyDecals(frame.frameGraph); !verified)
                m_result.errors.push_back(std::format("Decal check failed: {}", verified.error()));
        }
        if (m_options.emissive && m_frame == 1)
        {
            if (auto added = addEmissiveCube(frame); !added)
                m_result.errors.push_back(std::format("Adding the emissive cube failed: {}", added.error()));
        }
        if (m_options.views && m_frame == 1)
        {
            if (auto added = addSideCube(frame); !added)
                m_result.errors.push_back(std::format("Adding the side view's cube failed: {}", added.error()));
        }
        if (m_options.culling)
        {
            if (auto checked = checkCulling(frame); !checked)
                m_result.errors.push_back(std::format("Culling check failed: {}", checked.error()));
            if (auto checked = checkOcclusion(frame); !checked)
                m_result.errors.push_back(std::format("Occlusion culling check failed: {}", checked.error()));
        }
        // --views compares frames rendered apart: the world stands still once it is set up.
        if (!m_options.views || m_frame < viewsFreezeFrame)
            frame.update(frame.world, world::UpdateMode::Play);
        if (m_options.cascades)
        {
            if (auto checked = checkCascades(frame); !checked)
                m_result.errors.push_back(std::format("Cascades check failed: {}", checked.error()));
        }
        if (m_options.shadowAtlas)
        {
            if (auto checked = checkShadowAtlas(frame); !checked)
                m_result.errors.push_back(std::format("Shadow atlas check failed: {}", checked.error()));
        }
        if (m_options.lateReady)
        {
            if (auto checked = checkLateReady(frame); !checked)
                m_result.errors.push_back(std::format("Late-ready check failed: {}", checked.error()));
        }
        if (m_options.spawn)
        {
            if (auto checked = checkSpawn(frame); !checked)
                m_result.errors.push_back(std::format("Spawn check failed: {}", checked.error()));
        }
        if (m_options.saveGame)
        {
            if (auto checked = checkSaveGame(frame); !checked)
                m_result.errors.push_back(std::format("Save game check failed: {}", checked.error()));
        }
        if (m_options.views)
        {
            registry.get<CameraMatrices>(m_viewCamera).aspect = static_cast<float>(sideViewExtent.x) / static_cast<float>(sideViewExtent.y);
            if (auto checked = checkViews(); !checked)
                m_result.errors.push_back(std::format("Views check failed: {}", checked.error()));
        }

        if (m_options.mutateScene)
        {
            if (auto mutated = mutateScene(frame); !mutated)
                m_result.errors.push_back(std::format("Scene change failed: {}", mutated.error()));
        }
        if (m_options.worlds)
        {
            if (auto switched = switchWorlds(frame); !switched)
                m_result.errors.push_back(std::format("World switch failed: {}", switched.error()));
        }

        if (m_options.view)
        {
            // Headless runs resize the view halfway, so the graph's resolution-dependent textures and the views
            // passes derive from them are recreated under validation.
            if (m_options.frames != 0 && m_frame == m_options.frames / 2)
                m_result.view = resizedViewExtent;
            const auto extent = m_result.view;
            registry.get<CameraMatrices>(m_viewCamera).aspect = static_cast<float>(extent.x) / static_cast<float>(extent.y);
        }

        buildUi(frame.frameGraph);
        if (m_options.view)
        {
            showView(frame);
            checkLinearImages(frame);
        }
        collectTimings(frame.frameGraph);
        if (m_options.frames != 0 && m_frame + 1 == m_options.frames)
            verifyTimings(frame.frameGraph);
        // --graph-revision: the same revision every frame, stepped once, rebuilds the frame graph once.
        if (m_options.graphRevision && m_frame == graphRevisionFrame)
            ++m_graphRevision;
        ++m_frame;
        frame.reply.renderViews = currentViews();
        frame.reply.graphRevision = m_graphRevision;
    }

    // Declares nothing: counts the builds (--graph-revision), once per main view.
    void buildGraph(render_graph::GraphBuilder& /*graph*/, const render_passes::DefaultPassesDesc& /*desc*/, const render_passes::ViewContext& /*view*/) override
    {
        m_result.graphBuilds.push_back(m_frame);
    }

private:
    // The views of the next frame's graph, from m_frame, m_viewsShown, m_movingCamera and viewCamera(). The view's
    // camera replaces the main one once the update has given it its matrices (from the second frame).
    [[nodiscard]] auto currentViews() const -> std::vector<RenderView>
    {
        // --post-process: through the main camera into a view, then onto the target, so the frame graph is rebuilt
        // halfway and the last frame shows whether the settings survived it.
        if (m_options.postProcess)
        {
            if (m_options.frames != 0 && m_frame < m_options.frames / 2)
                return { RenderView{ .extent = sceneExtent } };
            return {};
        }
        if (m_options.movingCamera || m_options.autoExposure)
            return { RenderView{ .name = std::string{ mainView }, .camera = m_movingCamera, .extent = sceneExtent } };
        if (m_options.views)
        {
            // Both views, or one of them alone while checkViews renders it apart.
            std::vector<RenderView> views;
            if (m_viewsShown != ViewsShown::Side)
                views.push_back({ .name = std::string{ mainView }, .extent = viewExtent });
            if (m_viewsShown != ViewsShown::Main)
                views.push_back({ .name = std::string{ sideView }, .camera = viewCamera(), .extent = sideViewExtent });
            return views;
        }
        if (!m_options.view)
            return {};
        return { RenderView{ .camera = viewCamera(), .extent = m_result.view } };
    }

    // The first frame: the edits the options ask for on the scene as the file left it.
    void setUp(world::World& world, AssetLibrary& library)
    {
        m_world = &world;
        auto& registry = world.registry();
        for (auto&& [entity, name] : registry.view<Name>().each())
        {
            if (name.name == "DamagedHelmet")
                m_helmet = world::Entity{ entity };
        }
        // Another scene file (--scene-file) has no helmet, and no option that edits it runs with one.
        if (!m_helmet && m_options.sceneFile == testSceneFile)
            m_result.errors.push_back(std::format("{} has no entity named DamagedHelmet", m_options.sceneFile));
        else if (m_options.mirror)
        {
            // A scale of -1 on x must not turn the helmet inside out.
            registry.get<Transform>(m_helmet).scale.x = -1.0f;
            registry.markStaticDirty(m_helmet);
        }

        if (m_options.postProcess || m_options.autoExposure)
        {
            if (const auto camera = world.mainCamera(); !camera)
                m_result.errors.push_back(std::format("{} has no main camera", m_options.sceneFile));
            else if (m_options.postProcessVolume)
            {
                // The settings everywhere from a volume instead of the camera, and a box of a higher priority the
                // camera is out of: the frame matches --post-process's
                const auto everywhere = registry.create("Post Process Volume");
                registry.add<PostProcessVolume>(everywhere, PostProcessVolume{ .unbounded = true });
                registry.add<PostProcess>(everywhere, m_options.colorGrading ? colorGradingSettings : postProcessSettings);
                const auto box = registry.create("Post Process Box", registry.get<Transform>(camera).location + postProcessBoxOffset);
                registry.add<PostProcessVolume>(box, PostProcessVolume{ .priority = 1.0f });
                registry.add<PostProcess>(box, postProcessBoxSettings);
                registry.markStaticDirty(box); // Once the world has begun, a new static entity needs it for its global transform
            }
            else
            {
                auto& settings = registry.add<PostProcess>(camera, m_options.autoExposure   ? autoExposureSettings
                                                                   : m_options.colorGrading ? colorGradingSettings
                                                                                            : postProcessSettings);
                if (!m_options.colorLut.empty())
                {
                    // By its path in the project's content, else in the engine's
                    const auto& store = library.store();
                    auto id = store.find(assets::AssetStore::projectRoot, m_options.colorLut);
                    if (!id)
                        id = store.find(assets::AssetStore::engineRoot, m_options.colorLut);
                    if (!id)
                        m_result.errors.push_back(std::format("--color-lut: no asset at {} in the project's or the engine's content", m_options.colorLut));
                    else
                        settings.colorLut = library.load<assets::Texture>(*id);
                }
            }
        }
        if (m_options.fog)
        {
            const auto fog = registry.create("Height Fog", math::Float3{ 0.0f, 0.0f, fogHeight });
            registry.add<HeightFog>(fog, fogSettings);
            registry.markStaticDirty(fog); // Once the world has begun, a new static entity needs it for its global transform
            if (const auto sun = world.directionalLight(); sun && registry.has<DirectionalLight>(sun))
            {
                registry.get<Transform>(sun).rotation = math::Quat::fromAxisAngle(math::world::up<float>, -fogSunYaw) *
                                                        math::Quat::fromAxisAngle(math::world::right<float>, fogSunPitch);
                registry.markStaticDirty(sun);
            }
            else
                m_result.errors.push_back(std::format("{} has no directional light", m_options.sceneFile));
        }
        if (m_options.billboards)
        {
            if (auto added = addBillboards(registry, library); !added)
                m_result.errors.push_back(std::format("Adding the billboards failed: {}", added.error()));
            if (const auto camera = world.mainCamera(); camera && !registry.has<PostProcess>(camera))
                registry.add<PostProcess>(camera, spriteSettings);
        }
        if (m_options.decals || m_options.emissive)
        {
            if (const auto camera = world.mainCamera(); camera && !registry.has<PostProcess>(camera))
                registry.add<PostProcess>(camera, spriteSettings);
        }
        if (m_options.particles)
        {
            if (auto added = addParticleEmitters(registry, library); !added)
                m_result.errors.push_back(std::format("Adding the particle emitters failed: {}", added.error()));
            if (const auto camera = world.mainCamera(); camera && !registry.has<PostProcess>(camera))
                registry.add<PostProcess>(camera, spriteSettings);
        }
        if (m_options.autoExposure)
        {
            // A midday sun: the courtyard several stops brighter than the arcades it doesn't reach, so no one fixed
            // exposure puts both near middle grey.
            if (const auto sun = world.directionalLight(); sun && registry.has<DirectionalLight>(sun))
            {
                registry.get<DirectionalLight>(sun).intensity = autoExposureSunIntensity;
                // Nearly overhead, so it reaches the courtyard's floor; its forward axis points towards it.
                registry.get<Transform>(sun).rotation = math::Quat::fromAxisAngle(math::world::right<float>, math::radians(88.0f));
                registry.markStaticDirty(sun);
            }
            else
                m_result.errors.push_back(std::format("{} has no directional light", m_options.sceneFile));
        }

        if (m_options.view || m_options.views)
        {
            // Ahead and to the right of the main camera, turned towards the helmet; CameraSystem keeps its matrices.
            m_viewCamera = registry.create("View Camera", math::Float3{ 2.2f, -2.2f, 0.3f }, math::Quat::fromEuler(math::radians(math::Float3{ 0.0f, 0.0f, 45.0f })));
            registry.add<Camera>(m_viewCamera);
            registry.markStaticDirty(m_viewCamera); // Once the world has begun, a new static entity needs it for its global transform
        }
    }

    // --views: the views checkViews renders, together or one alone.
    enum class ViewsShown
    {
        Both,
        Main,
        Side,
    };

    // --moving-camera: this frame's camera. Until cameraCutFrame it looks at the helmet from in front while moving
    // sideways past it, so the history must follow the motion; from then on it stands still behind the scene facing
    // away from it, at the sky alone, and its first frame there is a cut.
    [[nodiscard]] auto movingCamera() const -> RenderView::Camera
    {
        const auto aspect = static_cast<float>(sceneExtent.x) / static_cast<float>(sceneExtent.y);
        const auto projection = math::perspective(math::radians(60.0f), aspect, 0.1f, 1000.0f);
        const bool cut = m_frame >= cameraCutFrame;
        const math::Float3 position = cut ? math::Float3{ 0.0f, -6.0f, 0.5f }
                                          : math::Float3{ -0.6f + 0.03f * static_cast<float>(m_frame), -3.0f, 0.0f };
        const auto forward = cut ? -math::world::forward<float> : math::world::forward<float>;
        return RenderView::Camera{
            .view = math::viewMatrix(position, forward),
            .projection = projection,
            .position = position,
            .cut = m_frame == cameraCutFrame,
        };
    }

    // --moving-camera, at the safe point: the view's image of the frame of the cut (read the frame after it) must match
    // the one cameraCutSettleFrames later, once the history converged. The sky alone has no edges to accumulate, so
    // only history kept from the helmet before the cut can tell them apart.
    auto checkCameraCut() -> std::expected<void, std::string>
    {
        constexpr int tolerance{ 2 };            // Per channel, of 255: the fp16 history rounds a little differently
        constexpr double maxDiffering{ 0.0001 }; // The share of pixels allowed past it: kept history shows in ~0.1%
        if (m_frame != cameraCutFrame + 1 && m_frame != cameraCutFrame + cameraCutSettleFrames + 1)
            return {};
        auto pixels = m_engine->readView(mainView);
        if (!pixels)
            return std::unexpected{ std::format("reading the view back failed: {}", describe(pixels.error())) };
        if (m_frame == cameraCutFrame + 1)
        {
            m_afterCut = std::move(*pixels);
            return {};
        }
        if (pixels->size() != m_afterCut.size())
            return std::unexpected{ std::format("the settled frame has {} bytes, the frame after the cut {}", pixels->size(), m_afterCut.size()) };
        std::size_t differing{ 0 };
        int largest{ 0 };
        for (std::size_t i = 0; i < pixels->size(); i += 4)
        {
            int difference{ 0 };
            for (std::size_t channel = 0; channel < 3; ++channel)
                difference = std::max(difference, std::abs(std::to_integer<int>((*pixels)[i + channel]) - std::to_integer<int>(m_afterCut[i + channel])));
            largest = std::max(largest, difference);
            differing += difference > tolerance ? 1 : 0;
        }
        const auto total = pixels->size() / 4;
        if (static_cast<double>(differing) > maxDiffering * static_cast<double>(total))
            return std::unexpected{ std::format("the frame after the cut differs from the one {} frames later in {} of {} pixels by more than {} (up to {}): history from before the cut",
                cameraCutSettleFrames, differing, total, tolerance, largest) };
        std::println("Camera cut verified: the frame after the cut matches the one {} frames later ({} of {} pixels differ by more than {}, up to {})",
            cameraCutSettleFrames, differing, total, tolerance, largest);
        return {};
    }

    // --auto-exposure: this frame's camera. It holds in the arcade along +y, looking down it in the shade of its vaults,
    // for autoExposureHoldFrames, moves (no cut) into the middle of the courtyard over autoExposureMoveFrames, turning
    // down to its sunlit floor, and holds there. Rendered without auto exposure, the arcade averages about -3.7 EV and
    // the courtyard -1.2 EV: 2.5 EV apart, so no one exposure puts both within the check's half stop of middle grey.
    [[nodiscard]] auto autoExposureCamera() const -> RenderView::Camera
    {
        const math::Float3 arcade{ -8.0f, 4.8f, 1.6f };
        const math::Float3 arcadeForward{ 1.0f, 0.0f, -0.05f };
        const math::Float3 courtyard{ 0.0f, 0.0f, 1.7f };
        const math::Float3 courtyardForward{ 1.0f, 0.0f, -0.8f };
        const auto since = static_cast<float>(m_frame) - static_cast<float>(autoExposureHoldFrames);
        const float moved = std::clamp(since / static_cast<float>(autoExposureMoveFrames), 0.0f, 1.0f);
        const auto position = arcade + (courtyard - arcade) * moved;
        const auto forward = arcadeForward + (courtyardForward - arcadeForward) * moved;
        const auto aspect = static_cast<float>(sceneExtent.x) / static_cast<float>(sceneExtent.y);
        return RenderView::Camera{
            .view = math::viewMatrix(position, forward),
            .projection = math::perspective(math::radians(60.0f), aspect, 0.1f, 1000.0f),
            .position = position,
        };
    }

    // --auto-exposure, at the safe point: the view's image of the last frame of the arcade's hold (read the frame after
    // it) and of the run's last but one frame, at least autoExposureHoldFrames into the courtyard's hold, must average
    // within half a stop of middle grey (exposedLuminance) once auto exposure has had the hold to adapt.
    auto checkAutoExposure() -> std::expected<void, std::string>
    {
        constexpr float tolerance{ 0.5f }; // EV
        const bool arcadeHeld = m_frame == autoExposureHoldFrames;
        const bool courtyardHeld = m_frame + 1 == m_options.frames;
        if (!arcadeHeld && !courtyardHeld)
            return {};
        auto pixels = m_engine->readView(mainView);
        if (!pixels)
            return std::unexpected{ std::format("reading the view back failed: {}", describe(pixels.error())) };
        const auto* where = arcadeHeld ? "arcade" : "courtyard";
        const float grey = std::log2(render_passes::middleGrey);
        const float ev = exposedLuminance(*pixels, autoExposureSettings.gamma);
        if (std::abs(ev - grey) > tolerance)
            return std::unexpected{ std::format("the {} averages {:.2f} EV, {:+.2f} EV from middle grey ({:.2f} EV), more than {} EV off", where, ev, ev - grey, grey, tolerance) };
        std::println("Auto exposure verified in the {}: the frame averages {:.2f} EV, {:+.2f} EV from middle grey", where, ev, ev - grey);
        return {};
    }

    // --views: the frame from which the world no longer updates, so each view renders the same scene together and alone.
    static constexpr std::uint32_t viewsFreezeFrame{ 10 };

    // --view, --views: the second camera, once the update has given it its matrices (from the second frame).
    [[nodiscard]] auto viewCamera() const -> std::optional<RenderView::Camera>
    {
        if (m_frame <= 1)
            return std::nullopt;
        auto& registry = m_world->registry(); // Registry::get has no const overload
        const auto& view = registry.get<CameraMatrices>(m_viewCamera);
        return RenderView::Camera{
            .view = view.view,
            .projection = view.projection,
            .position = registry.get<GlobalTransform>(m_viewCamera).location(),
        };
    }

    // --views, in the second frame: an unlit cube just ahead of the second camera, outside the main camera's frustum,
    // so culling must keep it in the side view and drop it from the main one. The main camera's PostProcess is
    // --unlit's, so its colour reaches the image as unlitPixels expects.
    auto addSideCube(FrameContext& frame) -> std::expected<void, std::string>
    {
        auto& registry = frame.world.registry();
        const auto& camera = registry.get<GlobalTransform>(m_viewCamera);
        auto unlitCreated = frame.assets.createMaterial(frame.assets.templates().unlit);
        if (!unlitCreated)
            return std::unexpected{ describe(unlitCreated.error()) };
        auto& unlit = *unlitCreated;
        if (auto set = unlit->setParameter("color", unlitColor); !set)
            return std::unexpected{ assets::describe(set.error()) };
        auto cube = instantiateLoaded(frame.world, assets::engine::cube);
        if (!cube)
            return std::unexpected{ describe(cube.error()) };
        auto& transform = registry.get<Transform>(*cube);
        transform.location = camera.location() + camera.forward() * 0.5f;
        transform.rotation = camera.rotation();
        transform.scale = math::Float3{ 0.1f };
        for (const auto entity : subtree(registry, *cube))
        {
            if (registry.has<MeshRenderer>(entity))
                registry.get<MeshRenderer>(entity).material = unlit;
            registry.markStaticDirty(entity);
        }

        return showUnlitColor(frame.world);
    }

    // --views, at the safe point. Frame 40 reads both views rendered together in the frame before (the world stood
    // still since viewsFreezeFrame): the side cube shows in the side view only. Then each view renders alone (the frame
    // graph rebuilt for it), and its image, read the frame after, must equal the one rendered together, pixel for
    // pixel. From frame 45 on both render again, for the screenshots. The three rebuilds create no pipeline and compute
    // no BRDF LUT: by frame 46 the engine's pipeline library holds what it held at frame 40.
    auto checkViews() -> std::expected<void, std::string>
    {
        constexpr std::uint32_t togetherFrame{ 40 };
        constexpr std::uint32_t rebuiltFrame{ togetherFrame + 6 };
        if (m_frame == togetherFrame || m_frame == rebuiltFrame)
        {
            const auto& pipelines = m_engine->pipelines();
            const auto& lut = pipelines.computedBrdfLut();
            if (!lut)
                return std::unexpected{ "the lighting passes took no BRDF LUT from the engine's pipeline library" };
            if (m_frame == togetherFrame)
                m_pipelinesTogether = { pipelines.size(), lut };
            else if (m_pipelinesTogether.count != pipelines.size() || m_pipelinesTogether.brdfLut != lut)
                return std::unexpected{ std::format("rebuilding the graph for the views changed the pipeline library: {} pipelines, {} before{}",
                    pipelines.size(), m_pipelinesTogether.count, m_pipelinesTogether.brdfLut != lut ? ", and a new BRDF LUT" : "") };
            else
                std::println("Views verified: three graph rebuilds created none of the {} pipelines and no BRDF LUT", pipelines.size());
        }
        const auto read = [&](std::string_view view) -> std::expected<std::vector<std::byte>, std::string> {
            auto pixels = m_engine->readView(view);
            if (!pixels)
                return std::unexpected{ std::format("reading the view '{}' back failed: {}", view, describe(pixels.error())) };
            return std::move(*pixels);
        };
        const auto alone = [&](std::string_view view, ViewsShown next) -> std::expected<void, std::string> {
            m_viewsShown = next;
            const auto pixels = read(view);
            if (!pixels)
                return std::unexpected{ pixels.error() };
            const auto& together = m_together.find(view)->second;
            if (pixels->size() != together.size())
                return std::unexpected{ std::format("the view '{}' alone has {} bytes, together {}", view, pixels->size(), together.size()) };
            std::size_t differing{ 0 };
            for (std::size_t i = 0; i < pixels->size(); i += 4)
                differing += std::memcmp(pixels->data() + i, together.data() + i, 4) != 0 ? 1 : 0;
            if (differing > 0)
                return std::unexpected{ std::format("the view '{}' rendered alone differs from it rendered with the other in {} pixels", view, differing) };
            std::println("Views verified: '{}' rendered alone matches it rendered with the other", view);
            return {};
        };

        if (m_frame == togetherFrame)
        {
            for (const auto view : { mainView, sideView })
            {
                auto pixels = read(view);
                if (!pixels)
                    return std::unexpected{ pixels.error() };
                m_together.insert_or_assign(std::string{ view }, std::move(*pixels));
            }
            constexpr std::size_t minimum{ 100 };
            const auto inMain = unlitPixels(m_together.find(mainView)->second);
            const auto inSide = unlitPixels(m_together.find(sideView)->second);
            if (inMain != 0 || inSide < minimum)
                return std::unexpected{ std::format("the side cube shows in {} pixels of the main view and {} of the side view; it belongs in at least {} of the side view only", inMain, inSide, minimum) };
            std::println("Views verified: the side cube is drawn in {} pixels of the side view and culled from the main view", inSide);
            m_viewsShown = ViewsShown::Main;
        }
        else if (m_frame == togetherFrame + 2)
            return alone(mainView, ViewsShown::Side);
        else if (m_frame == togetherFrame + 4)
            return alone(sideView, ViewsShown::Both);
        return {};
    }

    // The alpha mode of --blend's cubes.
    auto blendedAlphaMode() const -> assets::AlphaMode
    {
        return m_options.blendAdditive ? assets::AlphaMode::Additive : assets::AlphaMode::Blend;
    }

    // --blend, in the second frame (the camera has its global transform): two cubes of half-transparent, blended PBR
    // materials between the camera and the helmet, an orange one and a blue one, added in that order. The blue one sits
    // behind the orange one (--blend-swap: in front of it), covering part of it, so the last frame shows the far cube
    // through the near one and the helmet through both, composed correctly only if the far cube draws first.
    // --blend-additive: the cubes add their light instead, so the helmet and each other brighten in any order.
    auto addBlendedCubes(FrameContext& frame) -> std::expected<void, std::string>
    {
        auto& registry = frame.world.registry();
        std::optional<GlobalTransform> camera;
        for (auto&& [entity, cameraComponent, transform] : registry.view<Camera, GlobalTransform>().each())
            camera = transform;
        if (!camera)
            return std::unexpected{ "the scene has no camera" };

        const math::Float3 nearer = camera->location() + camera->forward() * 1.1f + camera->right() * 0.12f;
        const math::Float3 farther = camera->location() + camera->forward() * 1.5f + camera->right() * 0.38f + camera->up() * 0.16f;
        const std::array<std::pair<math::Float3, math::Float3>, 2> cubes{ {
            { math::Float3{ 1.0f, 0.25f, 0.1f }, m_options.blendSwap ? farther : nearer },
            { math::Float3{ 0.1f, 0.35f, 1.0f }, m_options.blendSwap ? nearer : farther },
        } };
        for (const auto& [albedo, location] : cubes)
        {
            const auto created = frame.assets.createMaterial();
            if (!created)
                return std::unexpected{ describe(created.error()) };
            const auto& material = *created;
            const std::array<std::pair<std::string_view, assets::MaterialValue>, 3> parameters{ {
                { "albedo", albedo },
                { "roughness", 0.6f },
                { "alpha", 0.5f },
            } };
            for (const auto& [name, value] : parameters)
            {
                if (auto set = material->setParameter(std::string{ name }, value); !set)
                    return std::unexpected{ assets::describe(set.error()) };
            }
            material->setAlphaMode(blendedAlphaMode());

            auto cube = instantiateLoaded(frame.world, assets::engine::cube);
            if (!cube)
                return std::unexpected{ describe(cube.error()) };
            auto& transform = registry.get<Transform>(*cube);
            transform.location = location;
            // Turned so that three faces, each lit differently, face the camera.
            transform.rotation = math::Quat::fromEuler(math::Float3{ math::radians(30.0f), 0.0f, math::radians(40.0f) });
            transform.scale = math::Float3{ 0.25f };
            for (const auto entity : subtree(registry, *cube))
            {
                if (registry.has<MeshRenderer>(entity))
                    registry.get<MeshRenderer>(entity).material = material;
                registry.markStaticDirty(entity);
            }
            if (!m_blended)
                m_blended = material.shared();
        }
        return {};
    }

    // --blend, in the last frame: the forward pass holds the pipeline of the blended cube's variant, and the G-buffer pass
    // (whose batches the shadow views' depth passes draw too) does not.
    auto verifyBlended(const FrameContext& frame) const -> std::expected<void, std::string>
    {
        if (!m_blended)
            return std::unexpected{ "no blended cube was added" };
        const auto variant = m_blended->variant();
        if (variant.alphaMode != blendedAlphaMode())
            return std::unexpected{ "the cube's material does not blend as it was set to" };
        if (!frame.instances(frame.world).batchId(variant))
            return std::unexpected{ "no draw batch holds the blended cube" };
        if (!hasForwardPipeline(frame.frameGraph, variant))
            return std::unexpected{ "the forward pass has no pipeline for the blended cube" };
        if (hasGeometryPipeline(frame.frameGraph, variant))
            return std::unexpected{ "the G-buffer pass has a pipeline for the blended cube" };
        std::println("Blended material verified: drawn by the forward pass, not into the G-buffer");
        return {};
    }

    // --billboards: one billboard of each blend between the main camera (at Y -3, looking along +Y) and the helmet. On the
    // left a green icon, cut out by its texture's alpha; over the helmet's dark visor an orange square bright enough to
    // bloom; below them a blue beam, half covering, whose entity's forward axis runs from the lower left, near the camera,
    // to the right, up and away.
    static auto addBillboards(world::Registry& registry, AssetLibrary& library) -> std::expected<void, std::string>
    {
        constexpr std::string_view iconPath{ "ui/goal_icon.png" };
        const auto icon = library.store().find(assets::AssetStore::projectRoot, iconPath);
        if (!icon)
            return std::unexpected{ std::format("no asset at {} in the project's content", iconPath) };

        const auto add = [&](std::string_view name, const Transform& transform, Billboard billboard) {
            const auto entity = registry.create(std::string{ name }, transform.location, transform.rotation, transform.scale);
            registry.add<Billboard>(entity, std::move(billboard));
            registry.markStaticDirty(entity); // Once the world has begun, a new static entity needs it for its global transform
        };
        add("Icon", { .location = { -0.75f, -1.4f, 0.4f } },
            {
                .texture = library.load<assets::Texture>(*icon),
                .color = { 0.1f, 1.0f, 0.2f, 0.9f },
                .size = { 0.6f, 0.6f },
            });
        add("Glow", { .location = { 0.0f, -1.4f, 0.22f } },
            {
                .color = { 1.0f, 0.25f, 0.02f, 1.0f },
                .intensity = 6.0f,
                .size = { 0.2f, 0.2f },
                .blend = SpriteBlend::Additive,
            });
        const auto turned = math::Quat::fromAxisAngle(math::world::up<float>, math::radians(-65.0f)) *
                            math::Quat::fromAxisAngle(math::world::right<float>, math::radians(20.0f));
        add("Beam", { .location = { 0.0f, -1.5f, -0.45f }, .rotation = turned, .scale = { 1.0f, 1.5f, 1.0f } },
            {
                .color = { 0.05f, 0.3f, 1.0f, 0.5f },
                .size = { 0.06f, 1.0f },
                .facing = BillboardFacing::Axis,
                .blend = SpriteBlend::Premultiplied,
            });
        return {};
    }

    // The sprites the forward pass drew in the frame before.
    static auto drawnSprites(const render_graph::FrameGraph& frameGraph) -> std::expected<std::span<const render_passes::SpriteData>, std::string>
    {
        for (const auto* pass : frameGraph.passes())
        {
            const auto* forward = dynamic_cast<const render_passes::ForwardPass*>(pass);
            if (!forward)
                continue;
            for (const auto& system : forward->renderSystems())
            {
                if (const auto* sprites = dynamic_cast<const render_passes::SpriteRenderSystem*>(system.get()))
                    return sprites->sprites();
            }
        }
        return std::unexpected{ "no forward pass draws sprites" };
    }

    // --billboards, in the last frame: the forward pass drew all three, the icon with its texture.
    static auto verifyBillboards(const render_graph::FrameGraph& frameGraph) -> std::expected<void, std::string>
    {
        const auto drawn = drawnSprites(frameGraph);
        if (!drawn)
            return std::unexpected{ drawn.error() };
        const auto textured = std::ranges::count_if(*drawn, [](const auto& sprite) { return sprite.textured != 0; });
        if (drawn->size() != 3 || textured != 1)
            return std::unexpected{ std::format("{} sprites are drawn, {} of them textured, not 3 and 1", drawn->size(), textured) };
        std::println("Billboards verified: 3 sprites drawn by the forward pass, 1 textured");
        return {};
    }

    // --particles: between the main camera (at Y -3, looking along +Y) and the helmet, two emitters pointing up. On the left
    // smoke, which grows and fades as it rises, each puff a quarter of a ring-shaped icon: a 2x2 flipbook; on the right
    // sparks, stretched along their flight, a burst and a stream that gravity turns around.
    static auto addParticleEmitters(world::Registry& registry, AssetLibrary& library) -> std::expected<void, std::string>
    {
        constexpr std::string_view texturePath{ "ui/goal_icon.png" };
        const auto texture = library.store().find(assets::AssetStore::projectRoot, texturePath);
        if (!texture)
            return std::unexpected{ std::format("no asset at {} in the project's content", texturePath) };

        const auto up = math::Quat::fromAxisAngle(math::world::right<float>, math::radians(90.0f));
        const auto add = [&](std::string_view name, const math::Float3& location, particles::ParticleEmitter emitter) {
            const auto entity = registry.create(std::string{ name }, location, up);
            registry.add<particles::ParticleEmitter>(entity, std::move(emitter));
            registry.markStaticDirty(entity); // Once the world has begun, a new static entity needs it for its global transform
        };
        add("Smoke", { -0.8f, -1.2f, -0.6f },
            {
                .rate = 24.0f,
                .lifetime = 0.9f,
                .lifetimeVariation = 0.1f,
                .speed = 1.2f,
                .speedVariation = 0.2f,
                .radius = 0.05f,
                .texture = library.load<assets::Texture>(*texture), // Ready at once, so the smoke starts in the first frame
                .startColor = { 0.02f, 0.02f, 0.02f, 1.0f },
                .endColor = { 0.1f, 0.1f, 0.1f, 0.0f },
                .startSize = 0.12f,
                .endSize = 0.6f,
                .flipbookColumns = 2,
                .flipbookRows = 2,
                .seed = 1,
            });
        add("Sparks", { 0.8f, -1.2f, -0.5f },
            {
                .rate = 60.0f,
                .burst = 40,
                .lifetime = 1.2f,
                .lifetimeVariation = 0.1f,
                .speed = 3.5f,
                .speedVariation = 0.3f,
                .coneAngle = math::radians(12.0f),
                .acceleration = { 0.0f, 0.0f, -7.0f },
                .blend = SpriteBlend::Additive,
                .startColor = { 1.0f, 0.6f, 0.15f, 1.0f },
                .endColor = { 1.0f, 0.1f, 0.02f, 0.5f },
                .intensity = 8.0f,
                .startSize = 0.015f,
                .endSize = 0.01f,
                .stretch = 0.03f,
                .seed = 2,
            });
        return {};
    }

    // --particles, in the last frame: the forward pass drew particles of both emitters, the smoke's with its texture.
    static auto verifyParticles(const render_graph::FrameGraph& frameGraph) -> std::expected<void, std::string>
    {
        const auto drawn = drawnSprites(frameGraph);
        if (!drawn)
            return std::unexpected{ drawn.error() };
        const auto smoke = std::ranges::count_if(*drawn, [](const auto& sprite) { return sprite.textured != 0; });
        const auto sparks = std::ssize(*drawn) - smoke;
        if (smoke < 10 || sparks < 40)
            return std::unexpected{ std::format("{} smoke and {} spark sprites are drawn, not at least 10 and 40", smoke, sparks) };
        std::println("Particles verified: {} smoke and {} spark sprites drawn by the forward pass", smoke, sparks);
        return {};
    }

    // --view-model, in the second frame: a grey wall viewModelWallDistance ahead of the main camera, and below the camera
    // in the hierarchy an orange cube with a ViewModel, turned, that reaches through the wall. Drawn where it is, the
    // wall would cut it. Both are static, as the camera is.
    auto addViewModel(FrameContext& frame) -> std::expected<void, std::string>
    {
        auto& registry = frame.world.registry();
        const auto camera = frame.world.mainCamera();
        if (!camera)
            return std::unexpected{ "the scene has no main camera" };

        const auto add = [&](const Transform& transform, const math::Float3& albedo) -> std::expected<world::Entity, std::string> {
            const auto material = frame.assets.createMaterial();
            if (!material)
                return std::unexpected{ describe(material.error()) };
            if (auto set = (*material)->setParameter("albedo", albedo); !set)
                return std::unexpected{ assets::describe(set.error()) };
            if (auto set = (*material)->setParameter("roughness", 0.6f); !set)
                return std::unexpected{ assets::describe(set.error()) };
            const auto cube = instantiateLoaded(frame.world, assets::engine::cube);
            if (!cube)
                return std::unexpected{ describe(cube.error()) };
            if (auto attached = registry.setParent(*cube, camera); !attached)
                return std::unexpected{ std::string{ world::describe(attached.error()) } };
            registry.get<Transform>(*cube) = transform;
            for (const auto entity : subtree(registry, *cube))
            {
                if (registry.has<MeshRenderer>(entity))
                    registry.get<MeshRenderer>(entity).material = *material;
                registry.markStaticDirty(entity);
            }
            return *cube;
        };

        // The camera's forward is +Y, its up +Z
        const auto wall = add({ .location = { 0.1f, viewModelWallDistance, 0.0f }, .scale = { 0.6f, 0.02f, 0.5f } }, math::Float3{ 0.4f });
        if (!wall)
            return std::unexpected{ wall.error() };
        const auto turned = math::Quat::fromEuler(math::Float3{ math::radians(20.0f), 0.0f, math::radians(30.0f) });
        const auto held = add({ .location = { 0.1f, viewModelWallDistance, -0.06f }, .rotation = turned, .scale = { 0.1f, 0.45f, 0.1f } },
            math::Float3{ 1.0f, 0.25f, 0.02f });
        if (!held)
            return std::unexpected{ held.error() };
        registry.add<ViewModel>(*held);
        m_viewModel = *held;
        return {};
    }

    // --decals, in the second frame (the camera has its global transform): a grey cube left of the helmet, turned so that
    // its front and its left face show, with two decals. A painting is centered on the edge between the two faces and
    // projected straight onto the front one: it must end at the edge, the left face showing none of it although the box
    // reaches along it. The other, a metal plate with a normal map of studs, is turned about its projection, from behind
    // the camera through it onto the front face, so the camera is in its box. The painting covers it where they overlap.
    auto addDecals(FrameContext& frame) -> std::expected<void, std::string>
    {
        auto& registry = frame.world.registry();
        const auto camera = frame.world.mainCamera();
        if (!camera)
            return std::unexpected{ "the scene has no main camera" };

        struct Parameter
        {
            std::string_view name;
            assets::MaterialValue value;
        };
        const auto materialOf = [&](std::span<const Parameter> parameters) -> std::expected<assets::AssetRef<assets::Material>, std::string> {
            const auto material = frame.assets.createMaterial();
            if (!material)
                return std::unexpected{ describe(material.error()) };
            for (const auto& [name, value] : parameters)
            {
                if (auto set = (*material)->setParameter(std::string{ name }, value); !set)
                    return std::unexpected{ assets::describe(set.error()) };
            }
            return *material;
        };
        const auto textureAt = [&](std::string_view path) -> std::expected<std::shared_ptr<assets::Texture>, std::string> {
            const auto id = frame.assets.store().find(assets::AssetStore::projectRoot, path);
            if (!id)
                return std::unexpected{ std::format("no asset at {} in the project's content", path) };
            auto texture = frame.assets.load<assets::Texture>(*id).shared();
            if (!texture)
                return std::unexpected{ std::format("{} did not load", path) };
            return texture;
        };
        const auto painting = textureAt("materials/textures/painting.png");
        if (!painting)
            return std::unexpected{ painting.error() };
        const auto studs = textureAt("models/normal_tangent_mirror_test/NormalTangentMirrorTest_Normal.png");
        if (!studs)
            return std::unexpected{ studs.error() };

        const auto grey = materialOf(std::array{ Parameter{ "albedo", math::Float3{ 0.25f } }, Parameter{ "roughness", 0.8f } });
        const auto paint = materialOf(std::array{ Parameter{ "albedoMap", *painting }, Parameter{ "roughness", 0.8f } });
        const auto plate = materialOf(std::array{
            Parameter{ "albedo", math::Float3{ 0.9f, 0.6f, 0.25f } },
            Parameter{ "metallic", 1.0f },
            Parameter{ "roughness", 0.35f },
            Parameter{ "normalMap", *studs },
        });
        for (const auto* material : { &grey, &paint, &plate })
        {
            if (!*material)
                return std::unexpected{ material->error() };
        }

        constexpr float size{ 0.6f };
        const math::Float3 location{ -0.68f, -1.3f, 0.0f };
        const auto turned = math::Quat::fromAxisAngle(math::world::up<float>, math::radians(50.0f)); // The front in the point light
        const auto cube = instantiateLoaded(frame.world, assets::engine::cube);
        if (!cube)
            return std::unexpected{ describe(cube.error()) };
        auto& transform = registry.get<Transform>(*cube);
        transform.location = location;
        transform.rotation = turned;
        transform.scale = math::Float3{ size };
        for (const auto entity : subtree(registry, *cube))
        {
            if (registry.has<MeshRenderer>(entity))
                registry.get<MeshRenderer>(entity).material = *grey;
            registry.markStaticDirty(entity);
        }

        const auto add = [&](std::string_view name, const Transform& placed, Decal decal) {
            const auto entity = registry.create(std::string{ name }, placed.location, placed.rotation, placed.scale);
            registry.add<Decal>(entity, std::move(decal));
            registry.markStaticDirty(entity); // Once the world has begun, a new static entity needs it for its global transform
        };
        // A point of the front face, from its middle in the cube's size
        const auto onFront = [&](float right, float up) { return location + turned * (math::Float3{ right, -0.5f, up } * size); };
        add("Painting", { .location = onFront(-0.5f, 0.15f), .rotation = turned, .scale = { 0.36f, 0.4f, 0.36f } },
            { .material = *paint, .order = 1 });

        const auto eye = registry.get<GlobalTransform>(camera).location();
        const auto target = onFront(0.1f, -0.1f);
        const auto along = math::normalize(target - eye);
        const auto aimed = math::Quat::fromAxisAngle(math::world::up<float>, std::atan2(-along.x, along.y)) *
                           math::Quat::fromAxisAngle(math::world::right<float>, std::asin(along.z)) *
                           math::Quat::fromAxisAngle(math::world::forward<float>, math::radians(25.0f));
        add("Plate", { .location = eye + along * 1.0f, .rotation = aimed, .scale = { 0.4f, 3.0f, 0.4f } }, { .material = *plate });
        return {};
    }

    // --decals, in the last frame: the decal pass drew both.
    static auto verifyDecals(const render_graph::FrameGraph& frameGraph) -> std::expected<void, std::string>
    {
        for (const auto* pass : frameGraph.passes())
        {
            if (const auto* decals = dynamic_cast<const render_passes::DecalPass*>(pass))
            {
                if (decals->drawnCount() != 2)
                    return std::unexpected{ std::format("{} decals are drawn, not 2", decals->drawnCount()) };
                std::println("Decals verified: 2 drawn by the decal pass");
                return {};
            }
        }
        return std::unexpected{ "no pass draws decals" };
    }

    // --emissive, in the second frame: an opaque cube over the helmet's dark visor whose emissive is 8 times its color, so
    // it reaches the bloom only through a G-buffer that holds more than 1: at a strength of 1 it stays at spriteSettings'
    // threshold. Its front face is where --billboards has its orange square (verifyGlow).
    auto addEmissiveCube(FrameContext& frame) -> std::expected<void, std::string>
    {
        const auto material = frame.assets.createMaterial();
        if (!material)
            return std::unexpected{ describe(material.error()) };
        const std::array<std::pair<std::string_view, assets::MaterialValue>, 3> parameters{ {
            { assets::pbr::albedo, math::Float3{ 0.0f } },
            { assets::pbr::emissive, math::Float3{ 1.0f, 0.1f, 0.01f } },
            { assets::pbr::emissiveStrength, 8.0f },
        } };
        for (const auto& [name, value] : parameters)
        {
            if (auto set = (*material)->setParameter(std::string{ name }, value); !set)
                return std::unexpected{ assets::describe(set.error()) };
        }

        const auto cube = instantiateLoaded(frame.world, assets::engine::cube);
        if (!cube)
            return std::unexpected{ describe(cube.error()) };
        auto& registry = frame.world.registry();
        auto& transform = registry.get<Transform>(*cube);
        transform.location = { 0.0f, -1.3f, 0.22f };
        transform.scale = math::Float3{ 0.2f };
        for (const auto entity : subtree(registry, *cube))
        {
            if (registry.has<MeshRenderer>(entity))
                registry.get<MeshRenderer>(entity).material = *material;
            registry.markStaticDirty(entity);
        }
        return {};
    }

    // --view-model, in the last frame: the cube's instance is a dynamic one, drawn nearer to the camera than the wall.
    auto verifyViewModel(const FrameContext& frame) const -> std::expected<void, std::string>
    {
        if (!m_viewModel)
            return std::unexpected{ "no view model was added" };
        auto& registry = frame.world.registry();
        const auto& store = frame.instances(frame.world);
        const auto camera = registry.get<GlobalTransform>(frame.world.mainCamera());
        std::size_t checked{ 0 };
        for (const auto entity : subtree(registry, m_viewModel))
        {
            if (!registry.has<RenderInstance>(entity))
                continue;
            const auto id = registry.get<RenderInstance>(entity).id;
            if (!id)
                return std::unexpected{ "the cube has no instance" };
            if (!store.isDynamic(*id))
                return std::unexpected{ "the cube's instance is static, so it would not follow the camera" };
            const math::Float3 drawn{ store.get(*id).model.column(3) };
            const float distance = math::dot(drawn - camera.location(), camera.forward());
            const float expected = ViewModel{}.depthScale * viewModelWallDistance;
            if (std::abs(distance - expected) > 1e-4f)
                return std::unexpected{ std::format("the cube is drawn {} m from the camera, not {} m", distance, expected) };
            ++checked;
        }
        if (checked == 0)
            return std::unexpected{ "the cube has no mesh renderer" };
        std::println("View model verified: drawn as a dynamic instance at {} times its distance, in front of the wall", ViewModel{}.depthScale);
        return {};
    }

    // --unlit, in the second frame (the camera has its global transform): an unlit cube to the right of a PBR one, side
    // by side in front of the main camera, both instances of the engine's cube. The main camera's PostProcess turns
    // bloom off and tone maps with Reinhard at exposure 1, so the unlit cube's colour reaches the last frame as verifyUnlit expects.
    auto addUnlitCubes(FrameContext& frame) -> std::expected<void, std::string>
    {
        auto& registry = frame.world.registry();
        std::optional<GlobalTransform> camera;
        for (auto&& [entity, cameraComponent, transform] : registry.view<Camera, GlobalTransform>().each())
            camera = transform;
        if (!camera)
            return std::unexpected{ "the scene has no camera" };

        auto unlitCreated = frame.assets.createMaterial(frame.assets.templates().unlit);
        if (!unlitCreated)
            return std::unexpected{ describe(unlitCreated.error()) };
        auto& unlit = *unlitCreated;
        if (auto set = unlit->setParameter("color", unlitColor); !set)
            return std::unexpected{ assets::describe(set.error()) };
        const auto pbrCreated = frame.assets.createMaterial();
        if (!pbrCreated)
            return std::unexpected{ describe(pbrCreated.error()) };
        const auto& pbr = *pbrCreated;

        for (const auto& [material, side] : { std::pair{ unlit, 1.0f }, std::pair{ pbr, -1.0f } })
        {
            auto cube = instantiateLoaded(frame.world, assets::engine::cube);
            if (!cube)
                return std::unexpected{ describe(cube.error()) };
            auto& transform = registry.get<Transform>(*cube);
            transform.location = camera->location() + camera->forward() * 1.5f + camera->right() * (0.6f * side);
            transform.rotation = camera->rotation();
            transform.scale = math::Float3{ 0.2f };
            for (const auto entity : subtree(registry, *cube))
            {
                if (registry.has<MeshRenderer>(entity))
                    registry.get<MeshRenderer>(entity).material = material;
                registry.markStaticDirty(entity);
            }
        }

        return showUnlitColor(frame.world);
    }

    // --double-sided, in the second frame (the camera has its global transform): a plane of an unlit, double-sided
    // material in front of the main camera, with its back to it. Its meshlets all face away from the camera, so the
    // GPU-driven path's normal cone test would drop them; drawn, the plane's colour reaches the last frame as
    // verifyBackFaces expects.
    auto addBackFacingPlane(FrameContext& frame) -> std::expected<void, std::string>
    {
        auto& registry = frame.world.registry();
        const auto mainCamera = frame.world.mainCamera();
        if (!mainCamera)
            return std::unexpected{ "the scene has no main camera" };
        const auto camera = registry.get<GlobalTransform>(mainCamera);

        auto created = frame.assets.createMaterial(frame.assets.templates().unlit);
        if (!created)
            return std::unexpected{ describe(created.error()) };
        auto& material = *created;
        if (auto set = material->setParameter("color", unlitColor); !set)
            return std::unexpected{ assets::describe(set.error()) };
        material->setCullMode(rhi::CullMode::None);

        // plane.obj is 10 units square in its xy plane, its front facing +z.
        auto plane = instantiateModel(frame.world, "models/basic/plane.obj");
        if (!plane)
            return std::unexpected{ plane.error() };
        auto& transform = registry.get<Transform>(*plane);
        transform.location = camera.location() + camera.forward() * 1.5f;
        // Turns the plane's front (+z) to the camera's forward (+y), away from the camera.
        transform.rotation = camera.rotation() * math::Quat::fromAxisAngle(math::Float3{ 1.0f, 0.0f, 0.0f }, math::radians(-90.0f));
        transform.scale = math::Float3{ 0.05f };
        for (const auto entity : subtree(registry, *plane))
        {
            if (registry.has<MeshRenderer>(entity))
                registry.get<MeshRenderer>(entity).material = material;
            registry.markStaticDirty(entity);
        }
        return showUnlitColor(frame.world);
    }

    // --unlit, --views, --double-sided: the main camera's PostProcess turns bloom off and tone maps with Reinhard at
    // exposure 1, so an unlit colour reaches the last frame as unlitPixels expects.
    static auto showUnlitColor(world::World& world) -> std::expected<void, std::string>
    {
        const auto mainCamera = world.mainCamera();
        if (!mainCamera)
            return std::unexpected{ "the scene has no main camera" };
        auto& registry = world.registry();
        const PostProcess settings{ .toneMapping = ToneMapping::Reinhard, .exposure = 1.0f, .gamma = 2.2f, .bloomIntensity = 0.0f };
        if (registry.has<PostProcess>(mainCamera))
            registry.get<PostProcess>(mainCamera) = settings;
        else
            registry.add<PostProcess>(mainCamera, settings);
        return {};
    }

    // An instance of the model file 'path' (in the sample project) in the scene, as a root entity, with its entities.
    auto instantiateModel(world::World& world, std::string_view path) -> std::expected<world::Entity, std::string>
    {
        const auto id = m_engine->assets().find(path);
        if (!id)
            return std::unexpected{ std::format("'{}' is not in the sample project", path) };
        auto holder = instantiateLoaded(world, *id);
        if (!holder)
            return std::unexpected{ describe(holder.error()) };
        return *holder;
    }

    // An instance of the model file 'model' as a root entity, with its entities at once: the model is loaded first, so
    // its scene loads at once instead of in the background (serialize::PendingInstance), and the checks can edit them
    // in the frame they add it.
    auto instantiateLoaded(world::World& world, assets::AssetId model) -> std::expected<world::Entity, AssetLibraryError>
    {
        (void)m_engine->assets().loadModel(model);
        return m_engine->assets().instantiateScene(world, model, {});
    }

    // The UI pass's input: one window, so a screenshot shows ImGui drawn over the scene.
    void buildUi(const render_graph::FrameGraph& frameGraph) const
    {
        if (m_options.noOverlay)
            return;
        ImGui::SetNextWindowPos(ImVec2{ 10.0f, 10.0f });
        ImGui::Begin("aegis-test", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
        ImGui::Text("Frame graph: %d passes", static_cast<int>(frameGraph.passes().size()));
        for (const auto& timing : frameGraph.timings())
            ImGui::Text("%-20s %.3f ms", timing.name.c_str(), timing.gpuMs);
        ImGui::End();
    }

    // --view: the view in a window of the UI, as an editor's viewport shows it, across the halfway resize.
    void showView(FrameContext& frame)
    {
        if (frame.views.empty())
            return;
        const auto& view = frame.views.front();
        const auto texture = frame.presentation.uiTexture(frame.frameGraph.pool().texture(view.final).view);
        if (texture == 0)
            return;
        const auto extent = view.extent;
        ImGui::SetNextWindowPos(ImVec2{ static_cast<float>(sceneExtent.x) / 2.0f, 10.0f });
        ImGui::Begin("View", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
        ImGui::Image(ImTextureRef{ texture }, ImVec2{ static_cast<float>(extent.x) / 2.0f, static_cast<float>(extent.y) / 2.0f });
        ImGui::End();
        ++m_result.viewShown;
    }

    // --view: colors drawn with Presentation::drawLinearImage in a row of cells at the bottom right, over ImGui's own
    // rectangles, and in the last frame the cells read back from the frame before.
    void checkLinearImages(FrameContext& frame)
    {
        struct Cell
        {
            std::string_view what;
            std::array<int, 3> expected;
        };
        constexpr std::array cells{
            Cell{ "a linear color, encoded", { 128, 0, 255 } },
            Cell{ "half of it over white, blended once encoded", { 191, 128, 255 } },
            Cell{ "a rectangle the image's clip leaves out", { 40, 60, 80 } },
            Cell{ "a rectangle drawn after the images", { 10, 200, 30 } },
        };
        constexpr float cellSize{ 32.0f };
        constexpr math::Float2 origin{ static_cast<float>(sceneExtent.x) - cellSize * (static_cast<float>(cells.size()) + 1.0f), static_cast<float>(sceneExtent.y) - cellSize * 2.0f };
        const auto corner = [&](std::size_t cell, float down) { return ImVec2{ origin.x + cellSize * static_cast<float>(cell), origin.y + cellSize * down }; };

        if (m_frame == 0)
        {
            auto& device = frame.frameGraph.pool().device();
            const math::Float3 color{ 0.2140411f, 0.0f, 1.0f }; // sRGB 0.5, 0 and 1
            for (auto [texture, alpha] : { std::pair{ &m_opaqueColor, 1.0f }, std::pair{ &m_halfColor, 0.5f } })
            {
                auto created = assets::Texture::solidColor(device, { color.x, color.y, color.z, alpha }, "Linear Color");
                if (!created)
                {
                    m_result.errors.push_back(std::format("Linear image check failed: {}", describe(created.error())));
                    return;
                }
                *texture = std::move(*created);
            }
        }
        if (!m_opaqueColor || !m_halfColor)
            return;

        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{});
        ImGui::SetNextWindowPos(corner(0, 0.0f));
        ImGui::SetNextWindowSize(ImVec2{ cellSize * static_cast<float>(cells.size()), cellSize });
        ImGui::Begin("Linear Images", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs);
        auto& list = *ImGui::GetWindowDrawList();
        const auto drawImage = [&](const assets::Texture& texture, std::size_t first, std::size_t last) {
            const auto min = corner(first, 0.0f);
            const auto max = corner(last, 1.0f);
            if (auto drawn = frame.presentation.drawLinearImage(texture.view(), rhi::Filter::Linear, { min.x, min.y }, { max.x, max.y }); !drawn && m_frame == 0)
                m_result.errors.push_back(std::format("Linear image check failed: {}", describe(drawn.error())));
        };
        list.AddRectFilled(corner(1, 0.0f), corner(2, 1.0f), IM_COL32_WHITE);
        list.AddRectFilled(corner(2, 0.0f), corner(3, 1.0f), IM_COL32(40, 60, 80, 255));
        drawImage(*m_opaqueColor, 0, 1);
        list.PushClipRect(corner(1, 0.0f), corner(2, 1.0f), true);
        drawImage(*m_halfColor, 1, 3);
        list.PopClipRect();
        list.AddRectFilled(corner(3, 0.0f), corner(4, 1.0f), IM_COL32(10, 200, 30, 255));
        ImGui::End();
        ImGui::PopStyleVar();

        if (m_frame == 0 || m_frame + 1 != m_options.frames)
            return;
        const auto pixels = frame.engine.readFrame();
        if (!pixels)
        {
            m_result.errors.push_back(std::format("Linear image check failed: {}", describe(pixels.error())));
            return;
        }
        for (std::size_t cell = 0; cell < cells.size(); ++cell)
        {
            const auto middle = corner(cell, 0.5f);
            const auto offset = (static_cast<std::size_t>(middle.y) * sceneExtent.x + static_cast<std::size_t>(middle.x + cellSize / 2.0f)) * 4;
            std::array<int, 3> read{};
            for (std::size_t channel = 0; channel < read.size(); ++channel)
                read[channel] = std::to_integer<int>((*pixels)[offset + channel]);
            const auto& [what, expected] = cells[cell];
            if (!std::ranges::equal(read, expected, [](int a, int b) { return std::abs(a - b) <= 1; }))
                m_result.errors.push_back(std::format("Linear image check failed: {} is {}, not {}", what, read, expected));
        }
        std::println("Linear images read back: {} cells of the UI", cells.size());
    }

    // The frame graph's timings, once per frame: those of the frame it read back last (framesInFlight frames earlier),
    // none before its first readback. Keeps the last timingAverageFrames of them.
    void collectTimings(const render_graph::FrameGraph& frameGraph)
    {
        const auto timings = frameGraph.timings();
        if (timings.empty())
            return;
        m_timings.emplace_back(timings.begin(), timings.end());
        if (m_timings.size() > timingAverageFrames)
            m_timings.pop_front();
    }

    // The frame graph's own per-pass timestamps: one entry per pass, read back once complete. Prints each pass's times
    // in the last frame read back, and averaged over the frames collectTimings kept that ran a pass of its name.
    void verifyTimings(const render_graph::FrameGraph& frameGraph)
    {
        const auto timings = frameGraph.timings();
        if (timings.size() != frameGraph.passes().size())
            m_result.errors.push_back(std::format("Pass timings failed: {} timings for {} passes", timings.size(), frameGraph.passes().size()));
        std::println("  Pass timings of the last frame read back (average of the last {} read back)", m_timings.size());
        for (const auto& [name, gpuMs, cpuMs] : timings)
        {
            double gpuSum{ 0.0 };
            double cpuSum{ 0.0 };
            std::size_t count{ 0 };
            for (const auto& frame : m_timings)
            {
                const auto pass = std::ranges::find(frame, name, &render_graph::PassTiming::name);
                if (pass == frame.end())
                    continue;
                gpuSum += pass->gpuMs;
                cpuSum += pass->cpuMs;
                ++count;
            }
            const auto samples = static_cast<double>(std::max<std::size_t>(count, 1));
            std::println("  {:<26} GPU {:7.4f} ms ({:7.4f})  CPU {:7.4f} ms ({:7.4f})", name, gpuMs, gpuSum / samples, cpuMs, cpuSum / samples);
        }
    }

    // --spawn: a script spawns the engine's cube and destroys it again while frames are in flight. Called once per
    // frame at the safe point; the world updates after it (FrameContext::update). A script spawns at once, but what it
    // destroys goes at the start of the update after the one that asks. Frame 1 attaches CubeSpawner to a new entity:
    // update 1 spawns the cube as the entity's child and announces it in an event. Frame 2 sees the cube's holder as
    // the spawner's child, holding a drawn mesh, and frame 3 the event naming it. Frame spawnDestroyFrame asks the
    // script to destroy the cube; two frames later it and its children are gone. The frame after the cube came and the
    // one after it went, the instance pass wrote the static instances the scene holds.
    auto checkSpawn(FrameContext& frame) -> std::expected<void, std::string>
    {
        constexpr std::uint32_t attachFrame{ 1 };
        constexpr std::uint32_t spawnedFrame{ attachFrame + 1 };
        constexpr std::uint32_t announcedFrame{ spawnedFrame + 1 };
        constexpr std::uint32_t destroyedFrame{ spawnDestroyFrame + 2 };
        auto& registry = frame.world.registry();
        if (m_frame == attachFrame)
        {
            m_spawnBaseline = drawableStatic(registry);
            // Loaded now, so the script's spawn has the cube's entities at once
            (void)frame.assets.loadModel(assets::engine::cube);
            m_spawner = registry.create("Spawner");
            if (auto attached = scripting::attachScript(registry, frame.types, m_spawner, "CubeSpawner"); !attached)
                return std::unexpected{ std::format("attaching CubeSpawner: {}", reflect::describe(attached.error())) };
        }
        else if (m_frame == spawnedFrame)
        {
            const auto holder = cubeSpawner(registry).holder;
            if (!registry.valid(holder))
                return std::unexpected{ "the spawned cube's holder does not exist after the update that spawned it" };
            if (registry.get<Parent>(holder).entity != m_spawner)
                return std::unexpected{ "the spawned cube is not the spawner's child" };
            const auto drawn = drawableStatic(registry);
            if (drawn <= m_spawnBaseline)
                return std::unexpected{ std::format("spawning the cube left {} drawable static entities, {} before", drawn, m_spawnBaseline) };
            std::println("Spawn verified: the script's cube exists after the update that spawned it, {} -> {} static instances", m_spawnBaseline, drawn);
        }
        else if (m_frame == spawnDestroyFrame)
            cubeSpawner(registry).destroyNow = true;
        else if (m_frame == destroyedFrame)
        {
            if (registry.valid(cubeSpawner(registry).holder))
                return std::unexpected{ "the spawned cube's holder survives the update after its destroy" };
            if (const auto drawn = drawableStatic(registry); drawn != m_spawnBaseline)
                return std::unexpected{ std::format("destroying the cube left {} drawable static entities, {} before the spawn", drawn, m_spawnBaseline) };
            std::println("Spawn verified: the script destroyed its cube with its children");
        }
        else if (m_frame == announcedFrame || m_frame == destroyedFrame + 1)
        {
            if (m_frame == announcedFrame)
            {
                const auto events = registry.events().read<CubeSpawned>();
                if (events.size() != 1 || events[0].holder != cubeSpawner(registry).holder)
                    return std::unexpected{ std::format("{} CubeSpawned events readable, expected the one naming the holder", events.size()) };
            }
            const auto expected = drawableStatic(registry);
            if (const auto written = writtenStatic(frame.frameGraph); written && *written != expected)
                return std::unexpected{ std::format("{} static instances written, the scene has {}", *written, expected) };
        }
        return {};
    }

    // --late-ready, before the update: frame 1 adds a static entity whose MeshRenderer names a reserved mesh slot, still
    // pending, and a scene mesh's material. Frame lateFillFrame checks that it was skipped meanwhile and fills the slot
    // with a scene mesh, as a load that finishes later would; the engine resyncs the static set before this frame's
    // update (AssetLibrary::takeReadied), so the next frame finds it in the instance store.
    auto checkLateReady(FrameContext& frame) -> std::expected<void, std::string>
    {
        constexpr std::uint32_t addFrame{ 1 };
        constexpr std::uint32_t lateFillFrame{ 5 };
        constexpr assets::AssetId lateMesh{ 0x4c41544552454459 };
        auto& registry = frame.world.registry();
        const auto staticCount = frame.instances(frame.world).staticInstanceCount();
        if (m_frame == addFrame)
        {
            for (auto&& [entity, renderer] : registry.view<MeshRenderer>().each())
            {
                if (renderer.mesh && renderer.material)
                    m_lateSource = renderer;
            }
            if (!m_lateSource.mesh)
                return std::unexpected{ "the scene has no drawn mesh renderer" };
            m_lateBaseline = staticCount;
            const auto entity = registry.create("Late Mesh", math::Float3{ 0.0f, 0.0f, -50.0f });
            registry.add<MeshRenderer>(entity, MeshRenderer{ .mesh = frame.assets.reserve<assets::StaticMesh>(lateMesh), .material = m_lateSource.material });
        }
        else if (m_frame == lateFillFrame)
        {
            if (staticCount != m_lateBaseline)
                return std::unexpected{ std::format("{} static instances with the mesh pending, {} before", staticCount, m_lateBaseline) };
            (void)frame.assets.fill<assets::StaticMesh>(lateMesh, m_lateSource.mesh.shared());
        }
        else if (m_frame == lateFillFrame + 1)
        {
            if (staticCount != m_lateBaseline + 1)
                return std::unexpected{ std::format("{} static instances the frame after the mesh filled, expected {}", staticCount, m_lateBaseline + 1) };
            std::println("Late-ready verified: a pending static mesh is drawn the frame its slot fills, {} -> {} static instances", m_lateBaseline, staticCount);
        }
        return {};
    }

    // --culling, before the update: frame addFrame adds the engine's cube 5 m behind the main camera, as a static
    // entity; frame storeFrame finds it in the instance store. From then on the main view's counts (planViewCounts)
    // must follow it: the first counts that differ from those before the cube must count its instances culled and draw
    // what was drawn before. Waiting covers the GPU-driven path, whose counts lag by the frames in flight; the CPU-driven
    // path's are the last frame's. The comparison holds whichever batches the scene has.
    auto checkCulling(FrameContext& frame) -> std::expected<void, std::string>
    {
        constexpr std::uint32_t addFrame{ 5 };
        constexpr std::uint32_t storeFrame{ addFrame + 4 };
        constexpr std::uint32_t deadline{ storeFrame + 10 };
        if (m_frame < addFrame || m_frame > deadline || m_cullingVerified || (m_frame > addFrame && m_frame < storeFrame))
            return {};
        const auto views = planViewCounts(frame);
        if (!views)
            return std::unexpected{ views.error() };
        const auto& counts = views->front().counts;
        if (!counts)
            return std::unexpected{ std::format("the main view has no counts in frame {}, although it has a camera", m_frame) };
        auto& registry = frame.world.registry();
        const auto staticCount = frame.instances(frame.world).staticInstanceCount();
        if (m_frame == addFrame)
        {
            const auto camera = frame.world.mainCamera();
            if (!camera)
                return std::unexpected{ std::format("{} has no main camera", m_options.sceneFile) };
            m_cullingBefore = *counts;
            m_cullingStaticBefore = staticCount;
            const auto& view = registry.get<GlobalTransform>(camera);
            auto cube = instantiateLoaded(frame.world, assets::engine::cube);
            if (!cube)
                return std::unexpected{ describe(cube.error()) };
            registry.get<Transform>(*cube).location = view.location() - view.forward() * 5.0f;
            m_cullingAdded = 0;
            for (const auto entity : subtree(registry, *cube))
            {
                if (registry.has<MeshRenderer>(entity))
                    ++m_cullingAdded;
                registry.markStaticDirty(entity);
            }
            if (m_cullingAdded == 0)
                return std::unexpected{ "the engine's cube has no mesh renderer" };
            return {};
        }

        if (m_frame == storeFrame && staticCount != m_cullingStaticBefore + m_cullingAdded)
            return std::unexpected{ std::format("{} static instances with the cube, expected {} + {}", staticCount, m_cullingStaticBefore, m_cullingAdded) };
        if (counts->drawn == m_cullingBefore.drawn && counts->culled == m_cullingBefore.culled && counts->occluded == m_cullingBefore.occluded)
        {
            if (m_frame == deadline)
            {
                return std::unexpected{ std::format("the main view still counts {} drawn and {} culled {} frames after the cube was added",
                    counts->drawn, counts->culled, deadline - addFrame) };
            }
            return {};
        }
        m_cullingVerified = true;
        if (counts->culled != m_cullingBefore.culled + m_cullingAdded || counts->drawn != m_cullingBefore.drawn || counts->occluded != m_cullingBefore.occluded)
        {
            return std::unexpected{ std::format("the main view counts {} with the cube behind the camera, {} before: expected {} more culled and the rest the same",
                describe(*counts), describe(m_cullingBefore), m_cullingAdded) };
        }
        // Every instance of a batch the G-buffer pass draws counts once; a blended one (--blend's) in neither count.
        std::uint32_t geometryInstances{ 0 };
        std::uint32_t blendedInstances{ 0 };
        for (const auto& batch : frame.instances(frame.world).batches())
        {
            if (render_passes::drawsInGBuffer(batch))
                geometryInstances += batch.instanceCount;
            else if (render_passes::drawsForward(batch))
                blendedInstances += batch.instanceCount;
        }
        if (counts->drawn + counts->culled + counts->occluded != geometryInstances)
        {
            return std::unexpected{ std::format("the main view counts {}, but the batches its G-buffer pass draws hold {} instances ({} blended ones count in none)",
                describe(*counts), geometryInstances, blendedInstances) };
        }
        std::println("Culling verified: a cube behind the main camera is culled from the main view, {} drawn, {} -> {} culled ({} blended instances in neither), counted by frame {}, {} after it was added. Per view, drawn/culled/occluded: {}",
            counts->drawn, m_cullingBefore.culled, counts->culled, blendedInstances, m_frame, m_frame - addFrame, describeCounts(*views));
        return {};
    }

    // --culling on the GPU-driven path, before the update, once checkCulling is done: frame occluderFrame adds a large
    // opaque box (the engine's cube, scaled) 6 m in front of the main camera, and frame hiddenFrame, once the counts have
    // settled with it, a second cube 20 m in front, behind the box. Two-phase occlusion culling must then count the
    // second cube's instances occluded and leave the rest of the main view's counts as they were with the box alone.
    // The counts lag by the frames in flight, and the cube may first be drawn by phase 1 from a stale "VisibleLastFrame"
    // entry, so the check waits for the counts it expects until the deadline.
    auto checkOcclusion(FrameContext& frame) -> std::expected<void, std::string>
    {
        constexpr std::uint32_t occluderFrame{ 20 };
        constexpr std::uint32_t hiddenFrame{ occluderFrame + 8 };
        constexpr std::uint32_t deadline{ hiddenFrame + 16 };
        if (m_occlusionVerified || !cullsOcclusion(frame.frameGraph))
            return {};
        if (m_options.frames != 0 && m_frame + 1 == m_options.frames && m_frame < deadline)
            return std::unexpected{ std::format("it needs {} frames, the run has {}", deadline + 1, m_options.frames) };
        if (m_frame < occluderFrame || m_frame > deadline)
            return {};
        if (!m_cullingVerified)
            return std::unexpected{ "the cube behind the camera was not counted culled first" };
        if (m_frame != occluderFrame && m_frame < hiddenFrame)
            return {};

        auto& registry = frame.world.registry();
        const auto camera = frame.world.mainCamera();
        if (!camera)
            return std::unexpected{ std::format("{} has no main camera", m_options.sceneFile) };
        const auto& view = registry.get<GlobalTransform>(camera);
        // The engine's cube, 1 m across, at 'distance' in front of the main camera, scaled by 'scale', as a static entity.
        const auto addCube = [&](float distance, float scale) -> std::expected<std::uint32_t, std::string> {
            auto cube = frame.assets.instantiateScene(frame.world, assets::engine::cube, {});
            if (!cube)
                return std::unexpected{ describe(cube.error()) };
            auto& transform = registry.get<Transform>(*cube);
            transform.location = view.location() + view.forward() * distance;
            transform.scale = math::Float3{ scale };
            std::uint32_t renderers{ 0 };
            for (const auto entity : subtree(registry, *cube))
            {
                if (registry.has<MeshRenderer>(entity))
                    ++renderers;
                registry.markStaticDirty(entity);
            }
            if (renderers == 0)
                return std::unexpected{ "the engine's cube has no mesh renderer" };
            return renderers;
        };

        if (m_frame == occluderFrame)
        {
            // 4 m across, from 4 m to 8 m: it covers the middle of the view, the second cube's footprint in the depth
            // pyramid included.
            if (auto added = addCube(6.0f, 4.0f); !added)
                return std::unexpected{ added.error() };
            return {};
        }

        const auto views = planViewCounts(frame);
        if (!views)
            return std::unexpected{ views.error() };
        const auto& counts = views->front().counts;
        if (!counts)
            return std::unexpected{ std::format("the main view has no counts in frame {}, although it has a camera", m_frame) };
        if (m_frame == hiddenFrame)
        {
            m_occluderCounts = *counts;
            auto added = addCube(20.0f, 1.0f);
            if (!added)
                return std::unexpected{ added.error() };
            m_hiddenAdded = *added;
            return {};
        }

        const bool expected = counts->occluded == m_occluderCounts.occluded + m_hiddenAdded && counts->drawn == m_occluderCounts.drawn &&
                              counts->culled == m_occluderCounts.culled;
        if (!expected)
        {
            if (m_frame == deadline)
            {
                return std::unexpected{ std::format("the main view counts {} {} frames after a cube was added behind the box, {} with the box alone: expected {} more occluded and the rest the same",
                    describe(*counts), deadline - hiddenFrame, describe(m_occluderCounts), m_hiddenAdded) };
            }
            return {};
        }
        m_occlusionVerified = true;
        std::println("Occlusion culling verified: a cube behind a box in front of the main camera is counted occluded, {} with the box alone -> {}, by frame {}, {} after it was added",
            describe(m_occluderCounts), describe(*counts), m_frame, m_frame - hiddenFrame);
        return {};
    }

    // --cascades: the extent and layers of the main view's "DirectionalShadowMap".
    [[nodiscard]] static auto shadowMapSize(render_graph::FrameGraph& graph) -> std::expected<render_passes::ShadowMapSize, std::string>
    {
        const auto name = render_graph::scopedName(render_passes::names::mainView, render_passes::names::directionalShadowMap);
        const auto map = graph.declarations().find(name);
        if (!map)
            return std::unexpected{ std::format("the frame graph has no \"{}\"", name) };
        const auto& pool = graph.pool();
        return render_passes::ShadowMapSize{ .extent = pool.extent(*map), .layers = pool.device().get(pool.texture(*map).image).arrayLayers() };
    }

    // --cascades: the main view's shadow map follows the directional light, each frame after an edit: the scene's light,
    // no light (one 1x1 layer), the light back with one cascade, then with three. The graph and its passes stay the same.
    auto checkCascades(FrameContext& frame) -> std::expected<void, std::string>
    {
        constexpr std::uint32_t removeFrame{ 1 }; // Frame 0 rendered the scene's light
        constexpr std::uint32_t oneFrame{ 2 };
        constexpr std::uint32_t threeFrame{ 3 };
        constexpr std::uint32_t lastFrame{ 4 };
        if (m_frame < removeFrame || m_frame > lastFrame)
            return {};

        auto& registry = frame.world.registry();
        const auto describeSize = [](const render_passes::ShadowMapSize& size) {
            return std::format("{}x{} with {} layers", size.extent.x, size.extent.y, size.layers);
        };
        // What the last frame rendered with: a layer at shadowMapExtent for each of 'full' cascades, or one 1x1 layer.
        const auto check = [&](std::uint32_t full) -> std::expected<void, std::string> {
            const auto size = shadowMapSize(frame.frameGraph);
            if (!size)
                return std::unexpected{ size.error() };
            const auto expected = full == 0 ? render_passes::ShadowMapSize{ .extent = { 1, 1 }, .layers = 1 }
                                            : render_passes::ShadowMapSize{ .extent = render_passes::shadowMapExtent, .layers = full };
            if (*size != expected)
                return std::unexpected{ std::format("frame {}: the shadow map is {}, expected {}", m_frame, describeSize(*size), describeSize(expected)) };
            if (&frame.frameGraph != m_cascadeGraph || frame.frameGraph.passes() != m_cascadePasses)
                return std::unexpected{ std::format("frame {}: the frame graph or its passes were recreated", m_frame) };
            return {};
        };

        if (m_frame == removeFrame)
        {
            m_sun = frame.world.directionalLight();
            if (!m_sun || !registry.has<DirectionalLight>(m_sun))
                return std::unexpected{ std::format("{} has no directional light", m_options.sceneFile) };
            m_cascadeGraph = &frame.frameGraph;
            m_cascadePasses = frame.frameGraph.passes();
            m_cascadeLight = registry.get<DirectionalLight>(m_sun);
            if (auto checked = check(std::clamp(m_cascadeLight.shadowCascades, 1u, render_passes::maxShadowCascades)); !checked)
                return checked;
            registry.remove<DirectionalLight>(m_sun);
        }
        else if (m_frame == oneFrame)
        {
            if (auto checked = check(0); !checked)
                return checked;
            auto light = m_cascadeLight;
            light.shadowCascades = 1;
            registry.add<DirectionalLight>(m_sun, light);
        }
        else if (m_frame == threeFrame)
        {
            if (auto checked = check(1); !checked)
                return checked;
            registry.get<DirectionalLight>(m_sun).shadowCascades = 3;
        }
        else if (m_frame == lastFrame)
        {
            if (auto checked = check(3); !checked)
                return checked;
            std::println("Cascades verified: the shadow map's layers follow the light ({} cascades, none, 1, 3) in the same frame graph", m_cascadeLight.shadowCascades);
        }
        return {};
    }

    // --shadow-atlas: "ShadowAtlas" follows the spot and point lights' castsShadows, each frame after an edit: the test
    // scene's casting spot light (full), its shadow off (1x1), the point light's on (full), off (1x1), the spot light's
    // on again (full). The graph and its passes stay the same, and every frame renders validation-clean.
    auto checkShadowAtlas(FrameContext& frame) -> std::expected<void, std::string>
    {
        constexpr std::uint32_t spotOffFrame{ 1 }; // Frame 0 rendered the scene's lights
        constexpr std::uint32_t pointOnFrame{ 2 };
        constexpr std::uint32_t pointOffFrame{ 3 };
        constexpr std::uint32_t spotOnFrame{ 4 };
        constexpr std::uint32_t lastFrame{ 5 };
        if (m_frame < spotOffFrame || m_frame > lastFrame)
            return {};

        auto& registry = frame.world.registry();
        // What the last frame rendered with: shadowAtlasExtent while a light casts, else 1x1.
        const auto check = [&](bool used) -> std::expected<void, std::string> {
            const auto atlas = frame.frameGraph.declarations().find(render_passes::names::shadowAtlas);
            if (!atlas)
                return std::unexpected{ std::format("the frame graph has no \"{}\"", render_passes::names::shadowAtlas) };
            const auto extent = frame.frameGraph.pool().extent(*atlas);
            const auto expected = used ? render_passes::shadowAtlasExtent : rhi::Extent2D{ 1, 1 };
            if (extent != expected)
                return std::unexpected{ std::format("frame {}: the atlas is {}x{}, expected {}x{}", m_frame, extent.x, extent.y, expected.x, expected.y) };
            if (&frame.frameGraph != m_atlasGraph || frame.frameGraph.passes() != m_atlasPasses)
                return std::unexpected{ std::format("frame {}: the frame graph or its passes were recreated", m_frame) };
            return {};
        };

        if (m_frame == spotOffFrame)
        {
            for (auto&& [entity, light] : registry.view<SpotLight>().each())
            {
                if (light.castsShadows)
                    m_atlasSpot = world::Entity{ entity };
            }
            for (auto&& [entity, light] : registry.view<PointLight>().each())
            {
                if (!light.castsShadows)
                    m_atlasPoint = world::Entity{ entity };
            }
            if (!m_atlasSpot || !m_atlasPoint)
                return std::unexpected{ std::format("{} needs a spot light that casts shadows and a point light that doesn't", m_options.sceneFile) };
            m_atlasGraph = &frame.frameGraph;
            m_atlasPasses = frame.frameGraph.passes();
            if (auto checked = check(true); !checked)
                return checked;
            registry.get<SpotLight>(m_atlasSpot).castsShadows = false;
        }
        else if (m_frame == pointOnFrame)
        {
            if (auto checked = check(false); !checked)
                return checked;
            registry.get<PointLight>(m_atlasPoint).castsShadows = true;
        }
        else if (m_frame == pointOffFrame)
        {
            if (auto checked = check(true); !checked)
                return checked;
            registry.get<PointLight>(m_atlasPoint).castsShadows = false;
        }
        else if (m_frame == spotOnFrame)
        {
            if (auto checked = check(false); !checked)
                return checked;
            registry.get<SpotLight>(m_atlasSpot).castsShadows = true;
        }
        else if (m_frame == lastFrame)
        {
            if (auto checked = check(true); !checked)
                return checked;
            std::println("Shadow atlas verified: \"{}\" follows the casting lights (spot, none, point, none, spot) in the same frame graph", render_passes::names::shadowAtlas);
        }
        return {};
    }

    // --save-game: a script saves the world to a save slot, the shell destroys one root entity and moves another, and
    // the script loads the slot back. Called once per frame at the safe point, after the engine ran the loads scripts
    // asked for. Frame saveAskFrame attaches SaveGameAsker to a new entity, which asks for the save in update
    // saveAskFrame; it runs at the start of the next update. The frame after, the file exists: the shell records the
    // entities, destroys one, moves another and has the script ask for the load, which the next frame's safe point
    // runs, before this. That frame finds both entities as they were saved and the entity count as it was; the
    // frame after, the restored script has read the load's SaveGameFinished. Then a missing slot and a bad slot name
    // fail and leave the world as it is, and the slot's file is deleted.
    auto checkSaveGame(FrameContext& frame) -> std::expected<void, std::string>
    {
        constexpr std::uint32_t saveAskFrame{ 5 };
        constexpr std::uint32_t changeFrame{ saveAskFrame + 2 };
        constexpr std::uint32_t restoredFrame{ changeFrame + 1 };
        constexpr std::uint32_t answeredFrame{ restoredFrame + 1 };
        auto& registry = frame.world.registry();
        const auto file = paths::saved(paths::project()) / std::format("{}.save", g_saveGameSlot);

        if (m_frame == saveAskFrame)
        {
            const auto asker = registry.create("SaveGameAsker");
            if (auto attached = scripting::attachScript(registry, frame.types, asker, "SaveGameAsker"); !attached)
                return std::unexpected{ std::format("attaching SaveGameAsker: {}", reflect::describe(attached.error())) };
            g_saveGameAsk = SaveGameAsk::Save;
        }
        else if (m_frame == changeFrame)
        {
            if (!std::filesystem::exists(file))
                return std::unexpected{ std::format("the save did not write '{}'", file.string()) };
            // A root entity to destroy and another to move: neither the main camera nor one with scripts
            std::vector<world::Entity> roots;
            for (const auto handle : registry.view<StableId, Transform>())
            {
                const world::Entity entity{ handle };
                const bool root = !registry.has<Parent>(entity) || !registry.get<Parent>(entity).entity;
                if (root && entity != frame.world.mainCamera() && !registry.has<scripting::Scripts>(entity))
                    roots.push_back(entity);
            }
            if (roots.size() < 2)
                return std::unexpected{ std::format("the test scene has {} root entities without scripts, two are needed", roots.size()) };
            std::ranges::sort(roots, {}, [&registry](world::Entity entity) { return registry.get<StableId>(entity).value; });
            m_saveCount = registry.entityCount();
            m_saveDestroyed = registry.get<StableId>(roots[0]);
            m_saveMoved = registry.get<StableId>(roots[1]);
            m_saveLocation = registry.get<Transform>(roots[1]).location;
            registry.destroy(roots[0]);
            registry.get<Transform>(roots[1]).location.x += 5.0f;
            registry.markStaticDirty(roots[1]);
            g_saveGameAsk = SaveGameAsk::Load;
        }
        else if (m_frame == restoredFrame)
        {
            if (!registry.find(m_saveDestroyed))
                return std::unexpected{ std::format("the destroyed entity {:016x} is not back after the load", m_saveDestroyed.value) };
            const auto moved = registry.find(m_saveMoved);
            if (!moved)
                return std::unexpected{ std::format("the moved entity {:016x} is gone after the load", m_saveMoved.value) };
            const auto location = registry.get<Transform>(moved).location;
            if (math::length(location - m_saveLocation) > 1e-5f)
                return std::unexpected{ std::format("the moved entity is at ({}, {}, {}) after the load, saved at ({}, {}, {})", location.x, location.y,
                    location.z, m_saveLocation.x, m_saveLocation.y, m_saveLocation.z) };
            if (registry.entityCount() != m_saveCount)
                return std::unexpected{ std::format("{} entities after the load, {} when it was saved", registry.entityCount(), m_saveCount) };
        }
        else if (m_frame == answeredFrame)
        {
            const auto answered = [](bool load) {
                return std::ranges::any_of(g_saveGameFinished, [load](const scripting::SaveGameFinished& finished) {
                    return finished.load == load && finished.ok && finished.slot == g_saveGameSlot;
                });
            };
            if (!answered(false) || !answered(true) || g_saveGameFinished.size() != 2)
                return std::unexpected{ std::format("the script read {} SaveGameFinished events, expected the save's and the load's, both ok", g_saveGameFinished.size()) };

            const auto count = registry.entityCount();
            if (frame.engine.loadGame(frame.world, "aegis-test-missing-slot"))
                return std::unexpected{ "loading a missing slot succeeded" };
            if (frame.engine.loadGame(frame.world, "../outside") || frame.engine.saveGame(frame.world, "../outside"))
                return std::unexpected{ "a bad slot name was accepted" };
            if (registry.entityCount() != count || !registry.find(m_saveMoved))
                return std::unexpected{ "a failed load changed the world" };

            std::error_code error;
            std::filesystem::remove(file, error);
            if (error)
                return std::unexpected{ std::format("cannot delete '{}': {}", file.string(), error.message()) };
            std::println("Save game verified: a script saved the world and loaded it back, with the destroyed and the moved entity as they were saved");
        }
        return {};
    }

    [[nodiscard]] auto cubeSpawner(world::Registry& registry) const -> CubeSpawner&
    {
        return *dynamic_cast<CubeSpawner*>(registry.get<scripting::Scripts>(m_spawner).entries[0].script.get());
    }

    // --spawn: the frame that asks CubeSpawner to destroy its cube.
    static constexpr std::uint32_t spawnDestroyFrame{ 20 };

    // --mutate-scene: changes the scene the way an editor or gameplay code would, while frames are in
    // flight, and checks that the GPU-driven path follows. Called once per frame at the safe point.
    // Frame 30 loads a second model, 60 destroys the first one, 90 edits the second one's materials and
    // 120 sets them to cull nothing, adding a dynamic copy of one of its parts in the same frame. The frame
    // after each of the first two, the instance pass must have written as many static instances as the scene
    // holds; after the third, every instance of those materials, static and dynamic, must be in their new
    // variant's batch, with a pipeline for it. 130 moves the copy and makes it static in one go, and 140 makes
    // it dynamic again and moves it back: the frame after each, its instance must be in the set it joined, where
    // its Transform puts it. The last frame (--screenshot) shows the second model, in red, and the copy at the
    // model's origin.
    auto mutateScene(FrameContext& frame) -> std::expected<void, std::string>
    {
        constexpr std::uint32_t loadFrame{ 30 };
        constexpr std::uint32_t destroyFrame{ 60 };
        constexpr std::uint32_t editFrame{ 90 };
        constexpr std::uint32_t cullFrame{ 120 };
        constexpr std::uint32_t staticFrame{ 130 };
        constexpr std::uint32_t dynamicFrame{ 140 };
        auto& registry = frame.world.registry();

        // The frame after a change: the instances written for it match the scene.
        const auto verifyWritten = [&](std::string_view what, bool grew) -> std::expected<void, std::string> {
            const auto expected = drawableStatic(registry);
            if (grew ? expected <= m_staticDrawn : expected >= m_staticDrawn)
                return std::unexpected{ std::format("{} did not change the scene's static instances ({} before, {} after)", what, m_staticDrawn, expected) };
            if (const auto written = writtenStatic(frame.frameGraph); written && *written != expected)
                return std::unexpected{ std::format("after {}: {} static instances written, the scene has {}", what, *written, expected) };
            std::println("Scene change verified: {} -> {} static instances after {}", m_staticDrawn, expected, what);
            m_staticDrawn = expected;
            return {};
        };

        if (m_frame == loadFrame)
        {
            m_staticDrawn = drawableStatic(registry);
            auto model = instantiateModel(frame.world, "models/sci_fi_helmet/SciFiHelmet.gltf");
            if (!model)
                return std::unexpected{ std::format("Loading the second model: {}", model.error()) };
            m_addedModel = *model;
            registry.get<Transform>(m_addedModel).location = math::Float3{ 0.9f, 0.0f, 0.0f };
            registry.markStaticDirty(m_addedModel);
        }
        else if (m_frame == loadFrame + 1)
        {
            return verifyWritten("loading a model", true);
        }
        else if (m_frame == destroyFrame)
        {
            registry.destroy(m_helmet);
        }
        else if (m_frame == destroyFrame + 1)
        {
            return verifyWritten("destroying a model", false);
        }
        else if (m_frame == editFrame)
        {
            std::uint32_t edited{ 0 };
            for (auto&& [entity, renderer] : registry.view<MeshRenderer>().each())
            {
                if (renderer.material && renderer.material->setParameter("albedo", math::Float3{ 1.0f, 0.1f, 0.1f }))
                    ++edited;
            }
            if (edited == 0)
                return std::unexpected{ "no material to edit" };
        }
        else if (m_frame == cullFrame)
        {
            m_culled.clear();
            std::optional<MeshRenderer> part;
            for (auto&& [entity, renderer] : registry.view<MeshRenderer>().each())
            {
                if (!renderer.mesh || !renderer.material || std::ranges::contains(m_culled, renderer.material.shared()))
                    continue;
                renderer.material->setCullMode(rhi::CullMode::None);
                m_culled.push_back(renderer.material.shared());
                part = renderer;
            }
            if (!part)
                return std::unexpected{ "no material to set to cull nothing" };
            // A new instance of a material whose variant changed is added in the new batch at once; the static
            // instances of that material must follow it there.
            m_copy = registry.create("Culled Copy", math::Float3{ 0.9f, 0.0f, 0.0f });
            registry.add<MeshRenderer>(m_copy, *part);
            registry.add<DynamicTag>(m_copy);
        }
        else if (m_frame == cullFrame + 1)
        {
            return verifyCulled(frame);
        }
        else if (m_frame == staticFrame)
        {
            // Moved in the frame it turns static: it must still show up where it went, not where it was.
            registry.get<Transform>(m_copy).location = math::Float3{ 0.9f, 0.5f, 0.0f };
            registry.remove<DynamicTag>(m_copy);
        }
        else if (m_frame == dynamicFrame)
        {
            registry.add<DynamicTag>(m_copy);
            registry.get<Transform>(m_copy).location = math::Float3{ 0.9f, 0.0f, 0.0f };
        }
        else if (m_frame == staticFrame + 1 || m_frame == dynamicFrame + 1)
        {
            return verifyCopyDrawn(frame, m_frame == dynamicFrame + 1);
        }
        return {};
    }

    // The frame after the copy's DynamicTag came or went: its instance is in the set it joined, drawn where its
    // Transform puts it.
    auto verifyCopyDrawn(FrameContext& frame, bool dynamic) -> std::expected<void, std::string>
    {
        const auto& registry = frame.world.registry();
        const auto* name = dynamic ? "dynamic" : "static";
        if (!registry.valid(m_copy) || !registry.has<RenderInstance>(m_copy))
            return std::unexpected{ std::format("the copy made {} has no render instance", name) };
        const auto& id = registry.get<RenderInstance>(m_copy).id;
        const auto& instances = frame.instances(frame.world);
        if (!id || !instances.contains(*id))
            return std::unexpected{ std::format("the copy made {} is not drawn", name) };
        if (instances.isDynamic(*id) != dynamic)
            return std::unexpected{ std::format("the copy made {} is drawn as {}", name, instances.isDynamic(*id) ? "dynamic" : "static") };
        const auto expected = render_passes::detail::toModelRows(registry.get<Transform>(m_copy).matrix());
        if (!render_passes::detail::sameModel(instances.get(*id).model, expected))
        {
            const auto& model = instances.get(*id).model;
            return std::unexpected{ std::format("the copy made {} is drawn at ({}, {}, {}), its Transform puts it at ({}, {}, {})", name,
                model[0, 3], model[1, 3], model[2, 3], expected[0, 3], expected[1, 3], expected[2, 3]) };
        }
        std::println("DynamicTag change verified: the copy made {} is drawn as {}, where its Transform puts it", name, name);
        return {};
    }

    // The frame after the materials were set to cull nothing: every instance of each is in the batch of its new
    // variant, and the geometry pass created that variant's pipeline.
    auto verifyCulled(const FrameContext& frame) const -> std::expected<void, std::string>
    {
        std::array<std::uint32_t, 2> moved{}; // Static, dynamic
        const auto& instances = frame.instances(frame.world);
        for (const auto& material : m_culled)
        {
            const auto variant = material->variant();
            const auto batch = instances.batchId(variant);
            if (!batch)
                return std::unexpected{ "a material set to cull nothing has no batch for its variant" };
            for (const bool dynamic : { false, true })
            {
                for (const auto& instance : dynamic ? instances.dynamicInstances() : instances.staticInstances())
                {
                    if (instance.material != material)
                        continue;
                    if (instance.drawBatch != *batch)
                        return std::unexpected{ std::format("a {} instance of a material set to cull nothing is in batch {}, its variant's is {}", dynamic ? "dynamic" : "static", instance.drawBatch, *batch) };
                    ++moved[dynamic ? 1 : 0];
                }
            }
            if (!hasGeometryPipeline(frame.frameGraph, variant))
                return std::unexpected{ "the geometry pass has no pipeline for a material set to cull nothing" };
        }
        if (moved[0] == 0 || moved[1] == 0)
            return std::unexpected{ std::format("materials set to cull nothing have {} static and {} dynamic instances, expected some of each", moved[0], moved[1]) };
        std::println("Variant change verified: {} material(s) set to cull nothing, {} static and {} dynamic instance(s) in their new batches, drawn with their pipelines",
            m_culled.size(), moved[0], moved[1]);
        return {};
    }

    // --unload: a third of the way in, the main world switches to an empty scene (Engine::newScene), which must release
    // what the scene loaded: the asset library holds as many slots as before the scene loaded. At two thirds the scene
    // loads again under the same IDs, into as many slots as the first time, and at five sixths it loads over itself,
    // keeping the slots of the assets it shares with itself; it renders to the last frame, which the
    // offscreen frame check reads back (and --compare, if given). The frames between render the empty world. Called once per
    // frame at the safe point, before the world's update; without a frame count (a windowed run until closed) nothing
    // switches.
    auto checkUnload() -> std::expected<void, std::string>
    {
        if (m_frame == 0)
        {
            m_loadedSlots = m_engine->assets().slotCount();
            // A material that fails to load: its fallback material and the checker texture it holds must go too
            if (m_engine->assets().loadMaterial(missingMaterial).state() != assets::AssetState::Failed)
                return std::unexpected{ std::format("material {} loaded, expected it to fail", missingMaterial) };
        }
        if (m_options.frames == 0)
            return {};
        if (m_frame == m_options.frames / 3)
        {
            m_engine->newScene();
            m_helmet = {};
            const auto slots = m_engine->assets().slotCount();
            if (slots != m_result.slotsBefore)
                return std::unexpected{ std::format("the library holds {} asset slots after switching to an empty scene, {} before the scene loaded ({} with it)",
                    slots, m_result.slotsBefore, m_loadedSlots) };
            std::println("Asset unload verified: {} asset slots with the scene, back to {} after switching to an empty scene", m_loadedSlots, slots);
        }
        if (m_frame == 2 * m_options.frames / 3)
        {
            const auto scene = m_engine->assets().find(m_options.sceneFile);
            if (!scene)
                return std::unexpected{ std::format("{} is not in the sample project", m_options.sceneFile) };
            if (auto loaded = m_engine->loadScene(*scene); !loaded)
                return std::unexpected{ std::format("loading the scene again: {}", describe(loaded.error())) };
            m_engine->waitForAssets();
            const auto slots = m_engine->assets().slotCount();
            if (slots != m_loadedSlots)
                return std::unexpected{ std::format("the scene loaded again into {} asset slots, the first time into {}", slots, m_loadedSlots) };
            std::println("Asset reload verified: the scene loaded again into {} asset slots", slots);
        }
        if (m_frame == 5 * m_options.frames / 6 && m_frame != 2 * m_options.frames / 3)
        {
            // The scene loads over itself: the assets both scenes use keep their slots instead of loading again. A
            // weak reference leaves the slot to the library's collect.
            std::weak_ptr<const void> meshSlot;
            assets::AssetId meshId;
            for (auto&& [entity, renderer] : m_engine->world().registry().view<MeshRenderer>().each())
            {
                if (renderer.mesh.slot())
                {
                    meshSlot = renderer.mesh.slot();
                    meshId = renderer.mesh.id();
                    break;
                }
            }
            if (meshSlot.expired())
                return std::unexpected{ "the scene has no mesh renderer with a mesh to watch over a reload" };
            const auto scene = m_engine->assets().find(m_options.sceneFile);
            if (!scene)
                return std::unexpected{ std::format("{} is not in the sample project", m_options.sceneFile) };
            if (auto loaded = m_engine->loadScene(*scene); !loaded)
                return std::unexpected{ std::format("loading the scene over itself: {}", describe(loaded.error())) };
            m_helmet = {};
            m_engine->waitForAssets();
            if (m_engine->assets().loadMesh(meshId).slot() != meshSlot.lock())
                return std::unexpected{ std::format("the mesh {} was loaded again into a new slot when the scene loaded over itself", meshId) };
            std::println("Asset sharing verified: the scene loaded over itself kept the slot of mesh {}", meshId);
        }
        return {};
    }

    // --reset-during-load: the scene loaded without waiting, so its requests are in flight at the first frame's safe
    // point, where the main world is reset (Engine::newScene) while their jobs run. Nothing holds their slots any more,
    // so each finished job is dropped, by this frame's update or the wait at the next: its pending slots are erased,
    // and the library holds as many slots as before the scene loaded. That frame loads the scene again without
    // waiting, resets it at once and loads it once more: each request finds its load still running and takes its slot
    // over, starting no new job. Frames render while they publish, until resetWaitFrame waits for them: no slot may
    // stay pending. The helmet's model loads among them: its holder has no entities until the model has published
    // (serialize::PendingInstance), and has them after the wait.
    // Validation (the run's exit code) covers the uploads that finish after a reset. Called once per frame at the safe
    // point, before the engine publishes the finished requests.
    auto checkResetDuringLoad() -> std::expected<void, std::string>
    {
        constexpr std::uint32_t reloadFrame{ 1 };
        constexpr std::uint32_t resetWaitFrame{ 4 };
        auto& assets = m_engine->assets();
        const auto loadAgain = [this, &assets]() -> std::expected<void, std::string> {
            const auto scene = assets.find(m_options.sceneFile);
            if (!scene)
                return std::unexpected{ std::format("{} is not in the sample project", m_options.sceneFile) };
            if (auto loaded = m_engine->loadScene(*scene); !loaded)
                return std::unexpected{ std::format("loading the scene again: {}", describe(loaded.error())) };
            m_helmet = {};
            return {};
        };
        if (m_frame == 0)
        {
            m_resetInFlight = assets.jobsInFlight();
            if (m_resetInFlight == 0)
                return std::unexpected{ "no request was in flight at the first frame: the scene's assets published before the reset" };
            if (auto waiting = checkHelmetWaits(true); !waiting)
                return waiting;
            m_engine->newScene();
            m_helmet = {};
        }
        else if (m_frame == reloadFrame)
        {
            assets.waitForAssets(); // Drops what the update didn't
            if (const auto slots = assets.slotCount(); slots != m_result.slotsBefore || assets.pendingCount() != 0)
                return std::unexpected{ std::format("the dropped requests left {} asset slots ({} pending), {} before the scene loaded",
                    slots, assets.pendingCount(), m_result.slotsBefore) };
            if (auto loaded = loadAgain(); !loaded)
                return loaded;
            m_takeOverInFlight = assets.jobsInFlight();
            if (m_takeOverInFlight == 0)
                return std::unexpected{ "loading the scene again requested nothing" };
            m_engine->newScene();
            if (auto loaded = loadAgain(); !loaded)
                return loaded;
            if (const auto inFlight = assets.jobsInFlight(); inFlight != m_takeOverInFlight)
                return std::unexpected{ std::format("{} requests in flight after a reset and a load, {} before: the running loads were not taken over",
                    inFlight, m_takeOverInFlight) };
            if (auto waiting = checkHelmetWaits(true); !waiting)
                return waiting;
        }
        else if (m_frame == resetWaitFrame)
        {
            m_engine->waitForAssets();
            if (const auto pending = assets.pendingCount(); pending != 0 || assets.jobsInFlight() != 0)
                return std::unexpected{ std::format("{} asset slots still pending and {} requests in flight after waitForAssets", pending, assets.jobsInFlight()) };
            if (auto placed = checkHelmetWaits(false); !placed)
                return placed;
            std::println("Reset during load verified: {} requests dropped by a reset, {} taken over by a load after another; none pending after the wait",
                m_resetInFlight, m_takeOverInFlight);
        }
        return {};
    }

    // --reset-during-load: whether the holder of the helmet's model instance still waits for its model ('waits'): it
    // is marked (serialize::PendingInstance) and has no entities; or it has them.
    auto checkHelmetWaits(bool waits) const -> std::expected<void, std::string>
    {
        auto& registry = m_world->registry();
        world::Entity holder;
        for (auto&& [entity, name] : registry.view<Name>().each())
        {
            if (name.name == "DamagedHelmet")
                holder = world::Entity{ entity };
        }
        if (!holder || !registry.has<serialize::SceneInstance>(holder))
            return std::unexpected{ std::format("{} has no DamagedHelmet holding a scene instance", m_options.sceneFile) };
        const bool marked = registry.has<serialize::PendingInstance>(holder);
        const bool members = static_cast<bool>(registry.get<Children>(holder).first);
        if (waits && (!marked || members))
            return std::unexpected{ "the helmet's instance did not wait for its model: its entities exist before the model published" };
        // Its scene's request is one of the requests in flight that the reset drops or the load takes over
        if (waits && registry.get<serialize::SceneInstance>(holder).scene.state() != assets::AssetState::Pending)
            return std::unexpected{ "the helmet's instance is marked, but its scene is not pending" };
        if (!waits && (marked || !members))
            return std::unexpected{ "the helmet's instance has no entities after waitForAssets" };
        return {};
    }

    // --worlds: a second world from the scene file, with the helmet left out so it draws fewer instances. It updates
    // once, in the first frame (it begins: its transforms and camera matrices are set), and then renders in the middle
    // third of the frames without updating. The main world updates in every frame and renders in the others, the
    // last one among them (--compare checks it against the plain scene's reference). The frame after each switch, the
    // instance pass must have written the static instances of the world it rendered. Called once per frame at the
    // safe point; without a frame count (a windowed run until closed) the second world never renders.
    auto switchWorlds(FrameContext& frame) -> std::expected<void, std::string>
    {
        const auto shownFrom = m_options.frames / 3;
        const auto shownUntil = 2 * m_options.frames / 3;
        if (m_frame == 0)
        {
            const auto scene = m_engine->assets().find(m_options.sceneFile);
            if (!scene || !m_helmet)
                return std::unexpected{ std::format("{} is not in the sample project, or has no helmet", m_options.sceneFile) };
            auto& second = frame.engine.createWorld();
            if (auto created = m_engine->assets().instantiateScene(second, *scene); !created)
            {
                frame.engine.destroyWorld(second);
                return std::unexpected{ std::format("Loading the second world: {}", describe(created.error())) };
            }
            // The scene's entities keep their IDs in every world it is instantiated into.
            auto& registry = second.registry();
            registry.destroy(registry.find(frame.world.registry().get<StableId>(m_helmet)));
            frame.update(second, world::UpdateMode::Play);
            m_second = &second;
        }
        if (!m_second || m_options.frames == 0)
            return {};

        if (m_frame >= shownFrom && m_frame < shownUntil)
            frame.render(*m_second);
        if (m_frame == shownFrom + 1 || m_frame == shownUntil + 1)
        {
            const bool second = m_frame == shownFrom + 1;
            const auto expected = drawableStatic(second ? m_second->registry() : frame.world.registry());
            const auto* name = second ? "second" : "main";
            if (const auto written = writtenStatic(frame.frameGraph); written && *written != expected)
                return std::unexpected{ std::format("{} static instances written, the {} world has {}", *written, name, expected) };
            std::println("World switch verified: the {} world rendered, {} static instances", name, expected);
        }
        if (m_frame + 1 == m_options.frames)
        {
            const auto secondUpdates = m_second->clock().frame();
            const auto mainUpdates = frame.world.clock().frame();
            if (secondUpdates != 1 || mainUpdates != m_frame)
                return std::unexpected{ std::format("in {} frames the second world updated {} times, the main world {}", m_frame, secondUpdates, mainUpdates) };
            std::println("Worlds verified: in {} frames the second world updated once, the main world in each", m_frame);
        }
        return {};
    }

    const Options& m_options;
    SceneResult& m_result;
    Engine* m_engine{ nullptr };
    std::size_t m_loadedSlots{ 0 };      // --unload: the asset library's slots with the scene loaded
    std::size_t m_resetInFlight{ 0 };    // --reset-during-load: the requests in flight at the first reset
    std::size_t m_takeOverInFlight{ 0 }; // --reset-during-load: the loads a reset and a load took over
    world::World* m_world{ nullptr };
    std::uint32_t m_frame{ 0 };                                            // Frames begun so far
    std::uint64_t m_graphRevision{ 0 };                                    // --graph-revision: the reply's graph revision
    world::Entity m_helmet;                                                // The holder of the model instance the scene file holds
    world::Entity m_copy;                                                  // --mutate-scene: the dynamic copy added with cull nothing
    world::Entity m_addedModel;                                            // --mutate-scene: the holder of the model instance loaded later
    world::Entity m_viewCamera;                                            // --view, --views: the camera the view renders through, not the main one
    ViewsShown m_viewsShown{ ViewsShown::Both };                           // --views: the views rendered
    std::map<std::string, std::vector<std::byte>, std::less<>> m_together; // --views: each view's image, rendered with the other
    std::optional<RenderView::Camera> m_movingCamera;                      // --moving-camera, --auto-exposure: this frame's camera
    std::vector<std::byte> m_afterCut;                                     // --moving-camera: the view's image of the cut's frame
    std::uint32_t m_staticDrawn{ 0 };                                      // --mutate-scene: drawable static entities before the last change
    world::Entity m_sun;                                                   // --cascades: the scene's directional light
    DirectionalLight m_cascadeLight;                                       // --cascades: the light as the scene file left it
    const render_graph::FrameGraph* m_cascadeGraph{ nullptr };             // --cascades: the graph of the first check
    std::vector<render_graph::RenderPass*> m_cascadePasses;                // --cascades: its passes
    world::Entity m_atlasSpot;                                             // --shadow-atlas: the scene's casting spot light
    world::Entity m_atlasPoint;                                            // --shadow-atlas: the scene's point light, not casting
    const render_graph::FrameGraph* m_atlasGraph{ nullptr };               // --shadow-atlas: the graph of the first check
    std::vector<render_graph::RenderPass*> m_atlasPasses;                  // --shadow-atlas: its passes
    MeshRenderer m_lateSource;                                             // --late-ready: a drawn renderer of the scene
    std::size_t m_lateBaseline{ 0 };                                       // --late-ready: the static instances before
    render_passes::DrawCounts m_cullingBefore;                             // --culling: the main view's counts before the cube
    std::size_t m_cullingStaticBefore{ 0 };                                // --culling: the static instances before the cube
    std::uint32_t m_cullingAdded{ 0 };                                     // --culling: the cube's mesh renderers
    bool m_cullingVerified{ false };                                       // --culling: the counts followed the cube
    render_passes::DrawCounts m_occluderCounts;                            // --culling: the main view's counts with the box alone
    std::uint32_t m_hiddenAdded{ 0 };                                      // --culling: the hidden cube's mesh renderers
    bool m_occlusionVerified{ false };                                     // --culling: the hidden cube was counted occluded
    world::Entity m_spawner;                                               // --spawn: the entity with CubeSpawner
    std::uint32_t m_spawnBaseline{ 0 };                                    // --spawn: drawable static entities before the spawn
    std::size_t m_saveCount{ 0 };                                          // --save-game: the entities when the world was saved
    StableId m_saveDestroyed;                                              // --save-game: the root entity destroyed after the save
    StableId m_saveMoved;                                                  // --save-game: the root entity moved after the save
    math::Float3 m_saveLocation;                                           // --save-game: its saved location
    std::vector<std::shared_ptr<assets::Material>> m_culled;               // --mutate-scene: the materials set to cull nothing
    std::shared_ptr<assets::Material> m_blended;                           // --blend: the first blended cube's material
    world::Entity m_viewModel;                                             // --view-model: the cube with a ViewModel
    world::World* m_second{ nullptr };                                     // --worlds: the second world, from the same scene file
    std::shared_ptr<assets::Texture> m_opaqueColor;                        // --view: a linear color (checkLinearImages)
    std::shared_ptr<assets::Texture> m_halfColor;                          // --view: the same, half transparent
    std::deque<std::vector<render_graph::PassTiming>> m_timings;           // The last frames' pass timings (collectTimings)
    // --views: the engine's pipeline library while both views render, before the graph is rebuilt for each alone.
    struct
    {
        std::size_t count{ 0 };
        std::shared_ptr<assets::Texture> brdfLut;
    } m_pipelinesTogether;
};

// --unlit: the unlit cube shows its colour, (0, 1, 1), as it is: Reinhard maps 1 to 0.5, which gamma 2.2 or an sRGB
// target encodes as about 186 to 188, and 0 stays exactly 0 in red, which any light on the cube would raise. Its
// pixels must cover a good part of the frame.
auto verifyUnlit(std::span<const std::byte> pixels) -> std::expected<void, std::string>
{
    std::size_t count{ 0 };
    for (std::size_t i = 0; i + 3 < pixels.size(); i += 4)
    {
        const auto red = std::to_integer<int>(pixels[i]);
        const auto green = std::to_integer<int>(pixels[i + 1]);
        const auto blue = std::to_integer<int>(pixels[i + 2]);
        if (red == 0 && green >= 184 && green <= 190 && blue >= 184 && blue <= 190)
            ++count;
    }
    constexpr std::size_t minimum{ 1000 };
    if (count < minimum)
        return std::unexpected{ std::format("{} pixels show the unlit cube's colour unlit, fewer than {}", count, minimum) };
    std::println("Unlit material verified: {} pixels show the unlit cube's colour unlit", count);
    return {};
}

// --double-sided: the plane, seen from behind, shows its colour as --unlit's cube does (see verifyUnlit) over a good
// part of the frame: its back faces were drawn, on the GPU-driven path too.
auto verifyBackFaces(std::span<const std::byte> pixels) -> std::expected<void, std::string>
{
    const auto count = unlitPixels(pixels);
    constexpr std::size_t minimum{ 10000 };
    if (count < minimum)
        return std::unexpected{ std::format("{} pixels show the double-sided plane's back, fewer than {}", count, minimum) };
    std::println("Double-sided material verified: {} pixels show the plane's back", count);
    return {};
}

// --billboards, --emissive: the bloom around 'what', the orange square or the front of the emissive cube, is a glow, not a
// flat veil: over the dark visor above it, red is much brighter right at its edge than a few percent of the frame's height
// further up. Measured on the dev GPU: about 65 apart for the square, and 9 while bloom kept only its smallest mip; 43 for
// the cube, and no brighter at the edge with an emissiveStrength of 1 or an "Emissive" target of 8 bits.
auto verifyGlow(std::span<const std::byte> pixels, rhi::Extent2D extent, std::string_view what) -> std::expected<void, std::string>
{
    // As fractions of the frame's height: the square's top edge, 0.32 m above the main camera's axis and 1.6 m away,
    // seen with a vertical field of view of 60 degrees, and half the width of the strip above it.
    constexpr float edge{ 0.3268f };
    constexpr float halfWidth{ 0.04f };

    const auto height = static_cast<float>(extent.y);
    const auto left = extent.x / 2 - static_cast<std::uint32_t>(halfWidth * height);
    const auto right = extent.x / 2 + static_cast<std::uint32_t>(halfWidth * height);
    // The strip's mean red between two distances above the edge.
    const auto meanRed = [&](float from, float to) {
        const auto top = static_cast<std::uint32_t>((edge - to) * height);
        const auto bottom = static_cast<std::uint32_t>((edge - from) * height);
        std::size_t sum{ 0 };
        std::size_t count{ 0 };
        for (auto y = top; y < bottom; ++y)
        {
            for (auto x = left; x < right; ++x)
            {
                sum += std::to_integer<std::size_t>(pixels[(std::size_t{ y } * extent.x + x) * 4]);
                ++count;
            }
        }
        return count > 0 ? static_cast<float>(sum) / static_cast<float>(count) : 0.0f;
    };
    const float atEdge = meanRed(0.0015f, 0.0085f);
    const float further = meanRed(0.027f, 0.042f);
    constexpr float minimumFalloff{ 30.0f };
    if (atEdge - further < minimumFalloff)
        return std::unexpected{ std::format("the glow of the {} doesn't fall off: red is {:.0f} at its edge and {:.0f} further up", what, atEdge, further) };
    std::println("Glow verified: red falls from {:.0f} at the edge of the {} to {:.0f} further up", atEdge, what, further);
    return {};
}

// Headless: the last frame, as the engine saved it, is drawn (not one flat color), has the size it should have and,
// with --compare, matches the reference.
auto verifyFrame(const Options& options, const std::filesystem::path& file, rhi::Extent2D extent) -> std::expected<void, std::string>
{
    int width{ 0 };
    int height{ 0 };
    int channels{ 0 };
    const std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> image{
        stbi_load(file.string().c_str(), &width, &height, &channels, 4), &stbi_image_free
    };
    if (!image)
        return std::unexpected{ std::format("failed to read the frame '{}'", file.string()) };
    if (std::cmp_not_equal(width, extent.x) || std::cmp_not_equal(height, extent.y))
        return std::unexpected{ std::format("the frame is {}x{}, the {} {}x{}", width, height, options.view || options.views ? "view" : "target", extent.x, extent.y) };
    const auto pixels = std::as_bytes(std::span{ image.get(), std::size_t{ extent.x } * extent.y * 4 });

    if (!options.compare.empty())
    {
        if (auto matched = compareToReference(options, pixels, extent); !matched)
            return matched;
    }

    if (options.unlit)
    {
        if (auto unlit = verifyUnlit(pixels); !unlit)
            return unlit;
    }

    if (options.doubleSided)
    {
        if (auto backFaces = verifyBackFaces(pixels); !backFaces)
            return backFaces;
    }

    // These show the glow from elsewhere, hide it, or have other post-processing than spriteSettings.
    const bool glowHidden = options.view || options.views || options.movingCamera || options.unlit || options.doubleSided || options.viewModel ||
                            options.viewMode || options.postProcess || options.autoExposure;
    if ((options.billboards || options.emissive) && !glowHidden)
    {
        if (auto glow = verifyGlow(pixels, extent, options.emissive ? "emissive cube" : "orange square"); !glow)
            return glow;
    }

    const auto texel = [&](std::uint32_t x, std::uint32_t y) {
        const auto offset = (std::size_t{ y } * extent.x + x) * 4;
        return std::array{ pixels[offset], pixels[offset + 1], pixels[offset + 2] };
    };
    if (texel(extent.x / 2, extent.y / 2) == texel(0, 0))
        return std::unexpected{ "the scene frame's centre and corner have the same color" };
    std::println("Offscreen scene frame verified: {}x{} {} read back, not uniform", extent.x, extent.y, options.view || options.views ? "view" : "target");
    return {};
}
}

auto disableTemporalAa(render_graph::FrameGraph& graph) -> std::expected<void, std::string>
{
    for (auto* pass : graph.passes())
    {
        const auto settings = pass->settings();
        if (!settings || settings->type.name != "TemporalAaSettings")
            continue;
        if (auto set = settings->type.setText(settings->object, "enabled", "false"); !set)
            return std::unexpected{ reflect::describe(set.error()) };
        return {};
    }
    return std::unexpected{ "the frame graph has no temporal AA pass" };
}

auto disableClusteredLights(render_graph::FrameGraph& graph) -> std::expected<void, std::string>
{
    for (auto* pass : graph.passes())
    {
        const auto settings = pass->settings();
        if (!settings || settings->type.name != "LightingSettings")
            continue;
        if (auto set = settings->type.setText(settings->object, "clusteredLights", "false"); !set)
            return std::unexpected{ reflect::describe(set.error()) };
        return {};
    }
    return std::unexpected{ "the frame graph has no lighting pass" };
}

auto setViewMode(render_graph::FrameGraph& graph, std::string_view mode) -> std::expected<void, std::string>
{
    for (auto* pass : graph.passes())
    {
        const auto settings = pass->settings();
        if (!settings || settings->type.name != "LightingSettings")
            continue;
        if (auto set = settings->type.setText(settings->object, "viewMode", mode); !set)
            return std::unexpected{ reflect::describe(set.error()) };
        return {};
    }
    return std::unexpected{ "the frame graph has no lighting pass" };
}

auto disableAmbientOcclusion(render_graph::FrameGraph& graph) -> std::expected<void, std::string>
{
    for (auto* pass : graph.passes())
    {
        const auto settings = pass->settings();
        if (!settings || settings->type.name != "AmbientOcclusionSettings")
            continue;
        if (auto set = settings->type.setText(settings->object, "enabled", "false"); !set)
            return std::unexpected{ reflect::describe(set.error()) };
        return {};
    }
    return std::unexpected{ "the frame graph has no ambient occlusion pass" };
}

auto runScene(const Options& options) -> int
{
    // Headless, the engine saves the last frame for the checks: to --screenshot, or to a file of its own.
    std::filesystem::path frameFile;
    if (options.headless)
    {
        frameFile = options.screenshot;
        if (frameFile.empty())
            frameFile = std::filesystem::temp_directory_path() / std::format("aegis-test-{:016x}.png", std::random_device{}() * 0x100000001ull);
    }

    auto engine = createTestEngine({
        .title = "aegis-test",
        .width = sceneExtent.x,
        .height = sceneExtent.y,
        .headless = options.headless,
        .frames = options.frames,
        .screenshot = frameFile.string(),
        // Every frame sees the scene's assets, windowed too, so the checks are deterministic; --reset-during-load
        // resets the world while they load
        .waitForStartupAssets = !options.resetDuringLoad,
        .screenshotView = true,
        .gpuDriven = options.gpuDriven,
        .pipelineCache = false,
    });
    if (!engine)
    {
        std::println("Failed to create the engine\n{}", describe(engine.error()));
        return exitFailure;
    }
    if (options.gpuDriven && !(*engine)->useGpuDrivenRendering())
    {
        std::println("{}", skipMeshShaders);
        return skipExitCode;
    }

    SceneResult result;
    result.slotsBefore = (*engine)->assets().slotCount();
    // The game as the launcher starts it, where aegis-test has it (its samples are the project)
#ifdef AEGIS_TEST_EXAMPLES
    const auto game = aegis::launch::gameModule();
    const GameModule* const gameModule = &game;
#else
    const GameModule* const gameModule = nullptr;
#endif
    const auto started = (*engine)->start({
        .game = gameModule,
        .createShell = [&](Engine&) { return std::make_unique<SceneShell>(options, result); },
        .scene = options.sceneFile,
    });
    if (!started)
    {
        std::println("{}", describe(started.error()));
        return exitFailure;
    }

    auto exitCode = (*engine)->run();
    engine->reset(); // The shell has finished with the result
    for (const auto& error : result.errors)
    {
        std::println("{}", error);
        exitCode = exitFailure;
    }
    // The graph follows the view from the first frame on, so the UI can show it in every frame.
    if (options.view && options.frames != 0)
    {
        if (result.viewShown != options.frames)
        {
            std::println("UI texture check failed: the UI showed the view in {} of {} frames", result.viewShown, options.frames);
            exitCode = exitFailure;
        }
        else
            std::println("UI texture verified: the view shown in {} frames, across a resize", result.viewShown);
    }
    // --graph-revision: built before the first frame, as many times again (once per main view) in the frame after the
    // revision stepped, and never else: not for onStartup's revision, nor for the same one again.
    if (options.graphRevision && options.frames != 0)
    {
        const auto& builds = result.graphBuilds;
        const auto first = std::ranges::count(builds, 0u);
        const auto rebuilt = std::ranges::count(builds, graphRevisionFrame + 1);
        if (first == 0 || rebuilt != first || std::cmp_not_equal(builds.size(), first + rebuilt))
        {
            std::println("Graph revision check failed: Shell::buildGraph ran {} times before frame 0's onFrame (the build before the loop and any rebuild of frame 0), {} in frame {} after the revision stepped, {} in all",
                first, rebuilt, graphRevisionFrame + 1, builds.size());
            exitCode = exitFailure;
        }
        else
            std::println("Graph revision verified: the frame graph was rebuilt once, in frame {}, for {} main view(s)", graphRevisionFrame + 1, first);
    }

    if (options.headless && exitCode == exitSuccess)
    {
        if (options.views)
        {
            // One screenshot per view, named after it.
            for (const auto& [view, extent] : { std::pair{ mainView, viewExtent }, std::pair{ sideView, sideViewExtent } })
            {
                const auto file = frameFile.parent_path() / std::format("{}-{}{}", frameFile.stem().string(), view, frameFile.extension().string());
                if (auto verified = verifyFrame(options, file, extent); !verified)
                {
                    std::println("Offscreen frame check failed for the view '{}': {}", view, verified.error());
                    exitCode = exitFailure;
                }
                if (options.screenshot.empty())
                {
                    std::error_code ignored;
                    std::filesystem::remove(file, ignored);
                }
            }
        }
        else if (auto verified = verifyFrame(options, frameFile, options.view ? result.view : sceneExtent); !verified)
        {
            std::println("Offscreen frame check failed: {}", verified.error());
            exitCode = exitFailure;
        }
    }
    if (options.headless && options.screenshot.empty())
    {
        std::error_code ignored;
        std::filesystem::remove(frameFile, ignored);
    }
    return exitCode;
}
}
