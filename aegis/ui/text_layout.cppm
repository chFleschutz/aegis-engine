export module aegis.ui:text_layout;
import std;
import aegis.math;
import :geometry;
import :font;

export namespace aegis::ui
{
// Where text sits across its box.
enum class HorizontalAlign : std::uint8_t
{
    Start,  // Each line at the box's left edge
    Center, // Each line in the middle
    End,    // Each line at the box's right edge
};

// Where text sits down its box.
enum class VerticalAlign : std::uint8_t
{
    Top,    // The first line at the box's top
    Center, // The lines in the middle
    Bottom, // The last line at the box's bottom
};

// What TextLayout::create lays out, and in what box.
struct TextLayoutDesc
{
    // UTF-8; '\n' starts a new line. Invalid UTF-8 shows U+FFFD.
    std::string_view text;
    // The em size, in UI units.
    float fontSize{ 16.0f };
    // The box the text is aligned, wrapped and cut in, in UI units. A side at or below zero sets no limit on that axis,
    // and the text is aligned within its own measured size there.
    math::Float2 box;
    HorizontalAlign horizontalAlign{ HorizontalAlign::Start };
    VerticalAlign verticalAlign{ VerticalAlign::Top };
    // Breaks a line at its last space before it grows wider than the box. A word wider than the box stays whole.
    bool wrap{ false };
    // Ends text that overflows the box with "…": a line wider than the box is cut to fit, and lines below the last
    // one that fits the box's height are dropped (at least one line stays).
    bool ellipsis{ false };
};

// One glyph to draw: where, and where its distance field is in the font's atlas.
struct GlyphQuad
{
    char32_t codepoint{ 0 };
    // In UI units, from the box's top left.
    Rect rect;
    AtlasRect atlasRect;
};

// Text laid out into positioned glyph quads with a font: what a control draws and measures text with. It turns each
// codepoint into one glyph; shaping can later change how, without changing callers.
struct TextLayout
{
    // The glyphs with an outline, line by line; a space or a missing outline has none.
    std::vector<GlyphQuad> glyphs;
    // The text's own size in UI units after wrapping and cutting: the widest line by the lines' height. Empty text is
    // one line high and zero wide.
    math::Float2 size;
    std::int32_t lineCount{ 0 };
    // Whether the ellipsis cut the text.
    bool elided{ false };

    // Lays `desc`'s text out with `font`, adding the glyphs it lacks to the font's atlas.
    [[nodiscard]] static auto create(Font& font, const TextLayoutDesc& desc) -> TextLayout;
};

// A TextLayout kept between frames, for a control that lays the same text out every frame: get lays it out again only
// when the font, the text or another field of the desc changed since the last call.
class TextLayoutCache
{
public:
    // `desc`'s text laid out with `font`, made again when it differs from the last call's. The reference stays valid
    // until the next call or clear.
    [[nodiscard]] auto get(Font& font, const TextLayoutDesc& desc) -> const TextLayout&;
    // Forgets the layout.
    void clear() { m_layout.reset(); }

private:
    // What the layout was made from; m_desc.text stays empty, m_text holds it
    const Font* m_font{ nullptr };
    std::string m_text;
    TextLayoutDesc m_desc;
    std::optional<TextLayout> m_layout;
};

// The codepoints of UTF-8 `text`, with U+FFFD for each byte that does not start a valid sequence (an overlong form, a
// surrogate, a value past U+10FFFF or a sequence cut short).
[[nodiscard]] auto decodeUtf8(std::string_view text) -> std::u32string;
}
