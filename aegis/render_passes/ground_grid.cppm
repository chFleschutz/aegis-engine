export module aegis.render_passes:ground_grid;
import std;
import aegis.math;
import aegis.render_graph;
import aegis.render_passes.scene;
import aegis.rhi;
import :default_graph;
import :pipeline_library;

export namespace aegis::render_passes
{
/// @brief What GroundGridPass draws, in linear colors with straight alpha. Whoever builds the graph owns it and may change
///        it each frame.
struct GroundGrid
{
    bool visible{ false };
    math::Float4 minorColor; // The finest lines
    math::Float4 majorColor; // Every tenth line; brighter than the minor ones, as the brightest wins where lines meet
    math::Float4 axisXColor; // The line along X through the origin
    math::Float4 axisYColor;
};

/// @brief Draws a GroundGrid onto a main view's "Final", after its scene passes: endless lines on the plane Z = 0 and the
///        X and Y axes, debugLineWidth pixels wide, through the view's unjittered camera ("CameraData"), alpha blended.
///        The spacing is a power of ten from 1 cm up that follows, pixel by pixel, how large the cells are on screen, and
///        one fades into the next; the grid fades out towards the horizon and the far plane. Where the view's "Depth"
///        hides a line, it draws at debugLineHiddenAlpha of its alpha. Add it in the view's scope, before the
///        DebugLinePass whose lines go over it. It records nothing while the grid is not visible or the view has no camera.
class GroundGridPass : public render_graph::RenderPass
{
public:
    /// @brief 'grid' must outlive the pass; 'desc' and 'view' are those the pass is declared with, whose scene and
    ///        pipelines outlive the graph.
    GroundGridPass(render_graph::ResourceDeclarations& declarations, const GroundGrid& grid, const DefaultPassesDesc& desc,
        const ViewContext& view);

    [[nodiscard]] auto name() const -> std::string_view override;
    [[nodiscard]] auto createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error> override;
    auto execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void override;

private:
    const GroundGrid& m_grid;
    const FrameSceneSource& m_scene;
    PipelineLibrary& m_pipelines;
    std::uint32_t m_view;
    bool m_targetEncodes;
    render_graph::ResourceId m_final;
    render_graph::ResourceId m_depth;
    render_graph::ResourceId m_cameraData;
    const rhi::Pipeline* m_pipeline{ nullptr };
};
}
