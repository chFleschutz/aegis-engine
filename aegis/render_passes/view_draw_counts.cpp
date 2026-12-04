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
            if (const auto* culling = dynamic_cast<const CullingPass*>(description.pass))
                counts = culling->counts();
            else if (dynamic_cast<const GpuDrivenGeometryPass*>(description.pass))
                drawsGeometry = true;
            else if (const auto* geometry = dynamic_cast<const GeometryPass*>(description.pass))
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
