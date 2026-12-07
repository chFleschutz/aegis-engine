export module aegis.render_passes:sky_box_render_system;
import std;
import :frame_scene;
import :pipeline_library;
import :render_system;
import aegis.render_graph;
import aegis.math;
import aegis.rhi;

export namespace aegis::render_passes
{
/// @brief Draws the scene environment's sky box wherever its pass's depth is still clear, seen from its pass's camera
///        (RenderContext::viewCamera). It draws nothing without a camera or a sky box.
class SkyBoxRenderSystem : public RenderSystem
{
public:
    [[nodiscard]] auto createResources(PipelineLibrary& pipelines, rhi::Device& device, const RenderTargets& targets)
        -> std::expected<void, render_graph::Error> override;
    auto render(const RenderContext& context) -> void override;

private:
    const rhi::Pipeline* m_pipeline{ nullptr };
};
}

export namespace aegis::render_passes::detail
{
/// @brief The sky box's view-projection (row-major): the camera's rotation only, as the sky is infinitely
///        far away.
[[nodiscard]] auto makeSkyBoxViewProjection(const FrameScene::Camera& camera) -> math::Float4x4;
}
