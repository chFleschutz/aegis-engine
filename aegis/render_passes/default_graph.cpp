module;
#include <cassert>

module aegis.render_passes;
import std;

namespace aegis::render_passes
{
namespace
{
// The instances a view with a world of its own starts with room for: a preview holds a few, not a level's
constexpr std::uint32_t ownWorldCapacity{ 256 };

// 'desc' for a view with a world of its own: that world's scene and settings, and nothing shared. Every field is named, as
// a copy's references can't be pointed elsewhere.
auto ownWorldDesc(const DefaultPassesDesc& desc, const OwnWorld& own) -> DefaultPassesDesc
{
    return {
        .scene = *own.scene,
        .pipelines = desc.pipelines,
        .settings = *own.settings,
        .gpuDriven = desc.gpuDriven,
        .targetFormat = desc.targetFormat,
        .ui = desc.ui,
        .uiBackend = desc.uiBackend,
        .views = desc.views,
        .lights = nullptr,
        .shownViews = desc.shownViews,
        .ownWorlds = desc.ownWorlds,
    };
}

// Adds the SkinningPass of the scene source 'desc' reads unless the graph has one: addSharedPasses adds the one the views
// share, a view's passes declared without them, or with a world of their own, add theirs.
auto addSkinning(render_graph::GraphBuilder& graph, const DefaultPassesDesc& desc) -> void
{
    const auto passes = graph.addedPasses();
    if (std::ranges::none_of(passes, [&desc](const auto& pass) {
            const auto* skinning = dynamic_cast<const SkinningPass*>(pass.get());
            return skinning && &skinning->scene() == &desc.scene;
        }))
        graph.add<SkinningPass>(desc.scene, desc.pipelines);
}

// A view's GPU-driven passes: an instance update of its own unless addSharedPasses added the one the views share (then
// 'desc' has its lights too), then culling, draw compaction and geometry. A main view (the G-buffer
// technique) culls in two phases around its depth pyramid; a shadow view in one, by frustum only.
auto addGpuDrivenPasses(render_graph::GraphBuilder& graph, const DefaultPassesDesc& desc, std::uint32_t view, Technique technique, std::optional<DepthTile> tile) -> void
{
    if (!desc.lights)
    {
        if (desc.views.view(view).ownWorld)
            graph.add<InstanceUpdatePass>(desc.scene, ownWorldCapacity, ownWorldCapacity);
        else
            graph.add<InstanceUpdatePass>(desc.scene);
    }
    if (technique != Technique::GBuffer)
    {
        graph.add<CullingPass>(desc.scene, desc.pipelines, view);
        graph.add<DrawCompactionPass>(desc.scene, desc.pipelines, view);
        graph.add<GpuDrivenGeometryPass>(desc.scene, desc.pipelines, technique, view, std::move(tile));
        return;
    }

    auto& settings = desc.settings.culling;
    graph.add<CullingPass>(desc.scene, desc.pipelines, view, OcclusionPhase::First);
    graph.add<DrawCompactionPass>(desc.scene, desc.pipelines, view, OcclusionPhase::First);
    graph.add<GpuDrivenGeometryPass>(desc.scene, desc.pipelines, technique, view, std::nullopt, OcclusionPhase::First);
    graph.add<DepthPyramidPass>(desc.pipelines);
    graph.add<CullingPass>(desc.scene, desc.pipelines, view, OcclusionPhase::Second, &settings);
    graph.add<DrawCompactionPass>(desc.scene, desc.pipelines, view, OcclusionPhase::Second);
    graph.add<GpuDrivenGeometryPass>(desc.scene, desc.pipelines, technique, view, std::nullopt, OcclusionPhase::Second, &settings);
}
}

auto addSharedPasses(render_graph::GraphBuilder& graph, const DefaultPassesDesc& desc) -> SharedPasses
{
    SharedPasses shared{ .lights = &graph.add<LightUpdatePass>(desc.scene) };
    if (desc.views.drawsShadowAtlas())
        addShadowAtlasPass(graph);
    if (desc.gpuDriven)
        graph.add<InstanceUpdatePass>(desc.scene);
    // After the instance update and before any view's culling: both paths and every view draw the skinned vertices.
    addSkinning(graph, desc);
    return shared;
}

auto addScenePasses(render_graph::GraphBuilder& graph, const DefaultPassesDesc& desc, const ViewContext& view) -> void
{
    const auto& described = desc.views.view(view.index);
    if (described.kind == ViewKind::Shadow)
    {
        addShadowPasses(graph, desc, view);
        return;
    }

    const auto& scene = desc.scene;
    addSkinning(graph, desc);
    graph.add<SceneUpdatePass>(scene, view.index, &desc.settings.temporalAa);
    if (!desc.lights)
        graph.add<LightUpdatePass>(scene);
    if (desc.gpuDriven)
        addGpuDrivenPasses(graph, desc, view.index, Technique::GBuffer, std::nullopt);
    else
    {
        graph.add<GeometryPass>(scene, desc.pipelines, Technique::GBuffer, view.index).addRenderSystem<StaticMeshRenderSystem>();
    }

    // Over the whole G-buffer, before anything reads it
    graph.add<DecalPass>(scene, desc.pipelines, view.index);

    std::optional<LightingPass::ShadowMaps> shadow;
    if (described.shadow)
    {
        shadow = LightingPass::ShadowMaps{ .view = *described.shadow, .map = render_graph::scopedName(view.name, names::directionalShadowMap) };
        if (desc.views.drawsShadowAtlas())
            shadow->atlas = std::string{ names::shadowAtlas };
    }
    graph.add<AmbientOcclusionPass>(scene, desc.pipelines, desc.settings.ambientOcclusion, view.index);
    graph.add<LightCullingPass>(scene, desc.pipelines, desc.settings.lighting, view.index);
    graph.add<LightingPass>(scene, desc.pipelines, desc.settings.lighting, view.index, shadow, &desc.settings.ambientOcclusion);
    // Onto the lit "SceneColor", in one rendering: the sky behind everything, then the blended surfaces (the CPU-driven
    // draw on both geometry paths) and the sprites; none of them while a view mode shows a channel.
    auto& forward = graph.add<ForwardPass>(scene, desc.pipelines, view.index, shadow, &desc.settings.lighting);
    forward.addRenderSystem<SkyBoxRenderSystem>();
    forward.addRenderSystem<StaticMeshRenderSystem>(Technique::Forward);
    forward.addRenderSystem<SpriteRenderSystem>(view.index);
    graph.add<TemporalAaPass>(scene, desc.pipelines, desc.settings.temporalAa, view.index);
    graph.add<AutoExposurePass>(scene, desc.pipelines, view.index);
    graph.add<BloomPass>(scene, desc.pipelines, desc.settings.bloom, view.index);
    graph.add<PostProcessingPass>(scene, desc.pipelines, PostProcessingPass::Desc{ .view = view.index, .targetEncodes = desc.targetEncodes(), .lighting = &desc.settings.lighting });
}

auto addShadowPasses(render_graph::GraphBuilder& graph, const DefaultPassesDesc& desc, const ViewContext& view) -> void
{
    const auto& scene = desc.scene;
    std::optional<DepthTile> tile;
    if (const auto& rect = desc.views.view(view.index).tile)
        tile = DepthTile{ .texture = std::string{ names::shadowAtlas }, .rect = *rect };
    else if (const auto cascade = desc.views.cascadeOf(view.index))
    {
        const auto& main = desc.views.view(cascade->view);
        tile = DepthTile{ .texture = render_graph::scopedName(main.name, names::directionalShadowMap), .layer = cascade->cascade };
    }
    addSkinning(graph, desc);
    graph.add<SceneUpdatePass>(scene, view.index);
    if (desc.gpuDriven)
        addGpuDrivenPasses(graph, desc, view.index, Technique::Depth, std::move(tile));
    else
    {
        graph.add<GeometryPass>(scene, desc.pipelines, Technique::Depth, view.index, std::move(tile)).addRenderSystem<StaticMeshRenderSystem>(Technique::Depth);
    }
}

auto addOutputPasses(render_graph::GraphBuilder& graph, const DefaultPassesDesc& desc) -> void
{
    std::vector<std::string> finals;
    for (const auto& view : desc.views.views())
    {
        if (view.kind == ViewKind::Main)
            finals.push_back(render_graph::scopedName(view.name, names::finalImage));
    }

    if (desc.shownViews)
    {
        // The frame's target shows only the UI; each "Final" stays its view's, for the UI to show, and so does each
        // "Inspect" a shell declared (TextureInspectPass), which the UI shows too.
        for (const auto& view : desc.views.views())
        {
            const auto inspect = render_graph::scopedName(view.name, names::inspect);
            if (view.kind == ViewKind::Main && graph.declarations().find(inspect))
                finals.push_back(inspect);
        }
        graph.add<UiPass>(UiPass::Desc{ .backend = desc.uiBackend, .targetFormat = desc.targetFormat, .finals = std::move(finals) });
        return;
    }
    if (desc.ui)
        graph.add<UiPass>(UiPass::Desc{ .backend = desc.uiBackend, .finals = { finals.front() } });
    graph.add<PresentPass>(desc.targetFormat, finals.front());
}

auto addDefaultPasses(render_graph::GraphBuilder& graph, const DefaultPassesDesc& desc, const MainViewPasses& mainView) -> void
{
    auto viewDesc = desc;
    viewDesc.lights = addSharedPasses(graph, desc).lights;
    for (const auto index : desc.views.declarationOrder())
    {
        const auto view = ViewContext::of(desc.views, index);
        const auto& described = desc.views.view(index);
        graph.beginScope(view.name, view.extent);
        if (described.kind == ViewKind::Shadow)
            addShadowPasses(graph, viewDesc, view);
        else
        {
            if (described.shadow)
                addDirectionalShadowMapPass(graph);
            const auto declare = [&](const DefaultPassesDesc& passesDesc) {
                if (mainView)
                    mainView(graph, passesDesc, view);
                else
                    addScenePasses(graph, passesDesc, view);
            };
            if (described.ownWorld)
            {
                const auto own = desc.ownWorlds.find(index);
                assert(own != desc.ownWorlds.end() && "addDefaultPasses: a view with a world of its own needs its entry in ownWorlds");
                declare(ownWorldDesc(desc, own->second));
            }
            else
                declare(viewDesc);
        }
        graph.endScope();
    }
    addOutputPasses(graph, viewDesc);
}
}
