export module aegis.ui.render:canvas_pass;
import std;
import aegis.render_graph;
import aegis.render_passes;
import aegis.rhi;
import :canvas_quads;
import :canvas_source;
import :glyph_atlas_images;

export namespace aegis::ui
{
// Draws a view's canvases (the draw lists its CanvasSource holds for the view, in order) onto the view's "Final",
// after post-processing: style boxes, nine-slice textures and SDF glyphs as instanced quads blended with
// premultiplied alpha, one draw per clip rectangle. Add it inside the view's scope (render_passes::names::finalImage
// is the view's), after the scene passes and before the shell's. It records nothing while the source holds no draw
// lists for its view.
class CanvasPass : public render_graph::RenderPass
{
public:
    struct Desc
    {
        // The view's index in the view plan (render_passes::ViewContext::index), which picks its draw lists
        std::uint32_t view{ 0 };
        // The frame's target encodes on write (render_passes::DefaultPassesDesc::targetEncodes): "Final" is linear, and
        // colors pass through. Otherwise "Final" holds encoded values, and colors are encoded before blending.
        bool targetEncodes{ false };
    };

    // 'source', 'atlases' and 'pipelines' must outlive the pass.
    CanvasPass(render_graph::ResourceDeclarations& declarations, const CanvasSource& source, GlyphAtlasImages& atlases,
        render_passes::PipelineLibrary& pipelines, Desc desc);

    [[nodiscard]] auto name() const -> std::string_view override;
    [[nodiscard]] auto createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error> override;
    [[nodiscard]] auto prepare(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error> override;
    auto execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void override;

private:
    const CanvasSource& m_source;
    GlyphAtlasImages& m_atlases;
    render_passes::PipelineLibrary& m_pipelines;
    Desc m_desc;
    render_graph::ResourceId m_final;
    render_graph::ResourceId m_quadBuffer; // "CanvasQuads", the frame's CanvasQuad entries
    std::uint32_t m_capacity;              // Entries the quad buffer holds
    const rhi::Pipeline* m_pipeline{ nullptr };
    rhi::SamplerDescriptor m_sampler{ 0 };
    detail::CanvasQuads m_quads; // Packed in prepare, written and drawn in execute
};
}
