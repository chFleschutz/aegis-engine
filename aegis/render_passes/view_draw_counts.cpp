module aegis.render_passes;
import std;

namespace aegis::render_passes
{
namespace
{
// The CPU-driven path's counts of 'geometry': its StaticMeshRenderSystems' summed, none without a camera.
auto cpuCounts(const GeometryPass& geometry) -> std::optional<DrawCounts>
{
    if (!geometry.hadCamera())
        return std::nullopt;
    DrawCounts sum;
    for (const auto& system : geometry.renderSystems())
    {
        if (const auto* meshes = dynamic_cast<const StaticMeshRenderSystem*>(system.get()))
        {
            sum.drawn += meshes->counts().drawn;
            sum.culled += meshes->counts().culled;
            sum.occluded += meshes->counts().occluded;
        }
    }
    return sum;
}
}

auto viewDrawCounts(const render_graph::FrameGraph& frameGraph, const ViewPlan& plan) -> std::vector<ViewDrawCounts>
{
    const auto passes = frameGraph.describePasses();
    std::vector<ViewDrawCounts> views;
    for (const auto& view : plan.views())
    {
        bool drawsGeometry{ false };
        std::optional<DrawCounts> counts;
        for (const auto& description : passes)
        {
            if (description.scope != view.name)
                continue;
            // Only a G-buffer or depth geometry pass makes the view one that draws geometry.
            // A main view's phase-2 pass counts both phases' instances.
            if (const auto* culling = dynamic_cast<const CullingPass*>(description.pass); culling && culling->phase() != OcclusionPhase::First)
                counts = culling->counts();
            else if (const auto* gpuGeometry = dynamic_cast<const GpuDrivenGeometryPass*>(description.pass);
                gpuGeometry && gpuGeometry->technique() != Technique::Forward)
                drawsGeometry = true;
            else if (const auto* geometry = dynamic_cast<const GeometryPass*>(description.pass);
                geometry && geometry->technique() != Technique::Forward)
            {
                drawsGeometry = true;
                counts = cpuCounts(*geometry);
            }
        }
        if (drawsGeometry)
            views.push_back({ .view = view.name, .counts = counts });
    }
    return views;
}
}
