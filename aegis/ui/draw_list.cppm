export module aegis.ui:draw_list;
import std;
import aegis.assets.data;
import aegis.math;
import :font;
import :geometry;
import :text_layout;
import :theme;

export namespace aegis::ui
{
// A style box filling a rectangle. Its lengths (corner radii, border, shadow, content margins) are in pixels; a
// texture style box's slice margins stay in the texture's pixels.
struct DrawStyleBox
{
    Rect rect;
    StyleBox box;
};

// A texture stretched over a rectangle, its color multiplied by a linear tint.
struct DrawTexture
{
    Rect rect;
    assets::AssetRef<assets::Texture> texture;
    math::Float4 tint{ 1.0f, 1.0f, 1.0f, 1.0f };
};

// Glyphs of one font, in one color: a line of text or more.
struct DrawGlyphs
{
    assets::AssetRef<Font> font;
    // Their rectangles in pixels, and where their distance fields are in the font's atlas
    std::vector<GlyphQuad> glyphs;
    // The em size in pixels
    float fontSize{ 0.0f };
    math::Float4 color{ 1.0f, 1.0f, 1.0f, 1.0f };
    // An outline around each glyph, `outlineSize` pixels wide, up to the reach of the font's distance field
    // (FontSettings::spread); none at 0
    math::Float4 outlineColor{ 0.0f, 0.0f, 0.0f, 0.0f };
    float outlineSize{ 0.0f };
};

// Cuts what is drawn after it to `rect` (pixels), until the PopClip that matches it. The rectangle is already cut to
// the clip rectangles around it.
struct PushClip
{
    Rect rect;
};

// Ends the PushClip before it.
struct PopClip
{
};

using DrawCommand = std::variant<DrawStyleBox, DrawTexture, DrawGlyphs, PushClip, PopClip>;

// What a control tree draws, in pixels and in order, later commands on top: ControlTree::draw fills it and the canvas
// pass draws it. Textures and fonts are named by their AssetRefs, which whoever draws it turns into descriptors, so
// aegis.ui stays free of rhi. A command whose asset is not ready yet is left out.
class DrawList
{
public:
    // A texture's size in pixels, which only the drawing side knows (aegis.ui never sees a texture); none while unknown.
    using TextureSizeLookup = std::function<std::optional<math::Float2>(const assets::AssetRef<assets::Texture>&)>;

    DrawList() = default;
    explicit DrawList(TextureSizeLookup textureSize) :
        m_textureSize{ std::move(textureSize) }
    {
    }

    [[nodiscard]] auto commands() const -> std::span<const DrawCommand> { return m_commands; }
    // Forgets the commands, keeping the texture size lookup.
    void clear();

    // The pixels per UI unit of the tree being drawn, which ControlTree::draw sets.
    [[nodiscard]] auto scale() const -> float { return m_scale; }
    void setScale(float scale) { m_scale = scale; }

    // The size of `texture` in pixels; none without a lookup or while the lookup does not know it.
    [[nodiscard]] auto textureSize(const assets::AssetRef<assets::Texture>& texture) const -> std::optional<math::Float2>;

    // Adds `box` (lengths in UI units) over `rect` (pixels), its lengths turned into pixels. A texture style box whose
    // texture is not ready is left out.
    void addStyleBox(const Rect& rect, const StyleBox& box);
    // Adds `texture` over `rect`; left out while the texture is not ready.
    void addTexture(const Rect& rect, const assets::AssetRef<assets::Texture>& texture, const math::Float4& tint);
    // Adds the glyphs of `layout` (UI units from its box's top left), with that top left at `origin` (pixels), at the
    // em size `fontSize` (UI units). Left out without a font or glyphs. `outlineSize` is in UI units.
    void addText(math::Float2 origin, const TextLayout& layout, const assets::AssetRef<Font>& font, float fontSize, const math::Float4& color,
        const math::Float4& outlineColor = {}, float outlineSize = 0.0f);

    // Cuts what follows to `rect` within the clip rectangles already pushed, until popClip.
    void pushClip(const Rect& rect);
    void popClip();

private:
    std::vector<DrawCommand> m_commands;
    std::vector<Rect> m_clips;
    float m_scale{ 1.0f };
    TextureSizeLookup m_textureSize;
};
}
