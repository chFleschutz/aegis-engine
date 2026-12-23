export module aegis.render_passes:sprite_render_system;
import std;
import aegis.render_passes.scene;
import :gpu_types;
import :pipeline_library;
import :render_system;
import aegis.math;
import aegis.render_graph;
import aegis.rhi;

export namespace aegis::render_passes
{
/// @brief Draws the frame's sprites (FrameScene::sprites) in one instanced draw, back to front in its view, depth tested
///        without writing depth, both faces, unlit and seen through the view's fog (its pass's lighting block,
///        RenderContext::lighting). One pipeline draws every SpriteBlend, premultiplied. It draws nothing without a
///        camera. A render system can't declare a graph buffer, so its pass writes sprites() into one and hands it back
///        in RenderContext::sprites (ForwardPass).
class SpriteRenderSystem : public RenderSystem
{
public:
    /// @param view The index in FrameScene::views of the view it draws in, whose camera culls and sorts the sprites.
    explicit SpriteRenderSystem(std::uint32_t view = 0);

    [[nodiscard]] auto createResources(PipelineLibrary& pipelines, rhi::Device& device, const RenderTargets& targets)
        -> std::expected<void, render_graph::Error> override;
    /// @brief Picks and orders the sprites the view shows (detail::visibleSprites), their textures read with a sampler
    ///        that clamps to the edge instead of their own.
    [[nodiscard]] auto prepare(const FrameScene& frameScene) -> std::expected<void, render_graph::Error> override;
    auto render(const RenderContext& context) -> void override;

    /// @brief The sprites its last prepare left to draw, in drawing order.
    [[nodiscard]] auto sprites() const noexcept -> std::span<const SpriteData> { return m_sprites; }

private:
    std::uint32_t m_view;
    const rhi::Pipeline* m_pipeline{ nullptr };
    rhi::SamplerDescriptor m_sampler{}; // The library's; clamps to the edge
    std::vector<SpriteData> m_sprites;
};
}

export namespace aegis::render_passes::detail
{
/// @brief The world-space corners of 'sprite' seen by 'camera', the C++ twin of sprite.slang's vertex stage: bottom left,
///        bottom right, top left, top right, the top being the texture's first row. A sprite with an axis seen exactly
///        along it has no width: its left and right corners meet.
[[nodiscard]] auto spriteCorners(const FrameScene::Sprite& sprite, const FrameScene::Camera& camera) -> std::array<math::Float3, 4>;

/// @brief The sprites of 'sprites' that 'camera' shows, as the shader reads them, back to front by the view depth of their
///        centers (sortBackToFront). Leaves out those outside the view, of no area or with an alpha of 0; an alpha above 1
///        counts as 1.
[[nodiscard]] auto visibleSprites(std::span<const FrameScene::Sprite> sprites, const FrameScene::Camera& camera) -> std::vector<SpriteData>;
}
