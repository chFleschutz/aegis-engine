export module aegis.ui.render:canvas_quads;
import std;
import aegis.assets.data;
import aegis.rhi;
import aegis.ui;
import :canvas_source;
import :glyph_atlas_images;
import :gpu_types;

// How the canvas pass turns draw lists into quads and draws, without a device, so tests can pin it.
export namespace aegis::ui::detail
{
// The vertices the canvas pass draws a quad of 'kind' with, two triangles each: nine slices for a texture, one quad for
// a flat box or a glyph.
[[nodiscard]] constexpr auto verticesPerQuad(CanvasQuadKind kind) -> std::uint32_t
{
    return kind == CanvasQuadKind::Texture ? 9 * 6 : 6;
}

// Quads drawn in one call under one clip rectangle, all with the same vertex count: the quads from 'firstQuad' on.
struct CanvasDraw
{
    std::uint32_t firstQuad{ 0 };
    std::uint32_t quadCount{ 0 };
    // verticesPerQuad of each of its quads' kinds
    std::uint32_t verticesPerQuad{ 6 };
    // In pixels; none: the whole view
    std::optional<Rect> clip;
    friend auto operator==(const CanvasDraw&, const CanvasDraw&) -> bool = default;
};

// A frame's quads for one view and the draws that cover them, in order.
struct CanvasQuads
{
    std::vector<CanvasQuad> quads;
    std::vector<CanvasDraw> draws;

    auto clear() -> void
    {
        quads.clear();
        draws.clear();
    }
};

// The image of a font's atlas; none while it has none (GlyphAtlasImages::find).
using AtlasLookup = std::function<std::optional<AtlasImage>(const Font&)>;

// Fills 'out' with the quads of 'drawLists', in order: a style box, a texture or a glyph each. Each draw list starts
// unclipped; PushClip and PopClip keep a stack of clip rectangles, each cut to the one below, and a new draw starts
// wherever the clip changes, and wherever a texture follows another kind or another kind a texture (verticesPerQuad).
// A texture missing from 'textures', or a font without an atlas image, draws nothing.
auto packCanvasQuads(std::span<const DrawList* const> drawLists, const std::unordered_map<const assets::Texture*, CanvasTexture>& textures,
    const AtlasLookup& atlases, CanvasQuads& out) -> void;

// The scissor rectangle of 'clip' in a view of 'extent': its pixels, rounded outwards and cut to the view; the whole
// view without a clip. Empty when nothing of it is in the view.
[[nodiscard]] auto scissorRect(const std::optional<Rect>& clip, rhi::Extent2D extent) -> rhi::Rect2D;
}
