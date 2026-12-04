export module aegis.render_passes:view_draw_counts;
import std;
import :static_mesh_render_system;
import :view_plan;
import aegis.render_graph;

export namespace aegis::render_passes
{
/// @brief A view's instances drawn and culled (viewDrawCounts).
struct ViewDrawCounts
{
    /// @brief The view's name (ViewPlan::View::name), which is its frame graph scope's.
    std::string view;
    /// @brief None when the view had no camera in the frame the counts come from, or before the first such frame.
    std::optional<DrawCounts> counts;
};

/// @brief The instances each view of 'plan' drew and culled: one entry per view whose scope in 'frameGraph' has a
///        G-buffer or depth geometry pass, in the plan's order (ViewPlan::views: the main views, their cascades, then
///        the spot shadow views), matched to the passes by PassDescription::scope. Only the batches the geometry pass
///        draws count: blended instances, which ForwardPass draws, count as neither.
///
///        On the GPU-driven path the counts are the scope's CullingPass's (CullingPass::counts), which lag the
///        recorded frame by framesInFlight frames. On the CPU-driven path they are the StaticMeshRenderSystems' of the
///        scope's GeometryPass, summed, of the last recorded frame, and none when that frame found no camera for the
///        view (GeometryPass::hadCamera).
[[nodiscard]] auto viewDrawCounts(const render_graph::FrameGraph& frameGraph, const ViewPlan& plan) -> std::vector<ViewDrawCounts>;
}
