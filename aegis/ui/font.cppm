export module aegis.ui:font;
import std;
import aegis.math;
import :error;

export namespace aegis::ui
{
// What a font renders its glyph atlas with: the one place these constants live. The canvas shader antialiases by the
// distance field's screen-space slope, so it reads neither; the spread only caps how far an outline reaches.
struct FontSettings
{
    // The size the glyphs are rendered at, in pixels per em; text of any size scales them.
    float baseSize{ 48.0f };
    // How far the distance field reaches past a glyph's edge, in pixels at the base size: a texel there or further out
    // is 0, the edge is 128 and as far inside is 255. Each glyph is padded by it. An outline ends where the field does:
    // spread / baseSize ems past the edge (1/6 em by default), whatever its outlineSize.
    float spread{ 8.0f };
    // The atlas's size before it first grows, in pixels.
    std::int32_t atlasWidth{ 1024 };
    std::int32_t atlasHeight{ 1024 };
};

// A rectangle of whole pixels in a glyph atlas, origin at its top left.
struct AtlasRect
{
    std::int32_t x{ 0 };
    std::int32_t y{ 0 };
    std::int32_t width{ 0 };
    std::int32_t height{ 0 };

    [[nodiscard]] constexpr auto isEmpty() const -> bool { return width <= 0 || height <= 0; }
    friend constexpr auto operator==(const AtlasRect&, const AtlasRect&) -> bool = default;
};

// The glyphs of one font as single-channel distance fields packed into one R8 image, held as CPU pixels. Regions are
// handed out in shelves, left to right and then top to bottom, and never move: a full atlas grows to twice its height
// (or width, for a region wider than it), keeping what it holds where it is. It records which region changed since it
// was last taken, for whoever uploads it.
class GlyphAtlas
{
public:
    GlyphAtlas(std::int32_t width, std::int32_t height);

    [[nodiscard]] auto width() const -> std::int32_t { return m_width; }
    [[nodiscard]] auto height() const -> std::int32_t { return m_height; }
    // The pixels, row by row from the top, width() bytes each.
    [[nodiscard]] auto pixels() const -> std::span<const std::uint8_t> { return m_pixels; }

    // A free region of `width` x `height` pixels, kept one pixel apart from the others, growing the atlas when it is
    // full. An empty size gives an empty rectangle.
    [[nodiscard]] auto allocate(std::int32_t width, std::int32_t height) -> AtlasRect;
    // Copies `pixels` (row by row, rect.width bytes each) into `rect`, which allocate returned.
    void write(const AtlasRect& rect, std::span<const std::uint8_t> pixels);

    // The region changed since the last call (the whole atlas after it grew), which it then forgets; none when nothing
    // changed. A new atlas counts as changed.
    [[nodiscard]] auto takeChangedRegion() -> std::optional<AtlasRect>;

private:
    void grow(std::int32_t width, std::int32_t height);
    void markChanged(const AtlasRect& rect);

    std::int32_t m_width{ 0 };
    std::int32_t m_height{ 0 };
    std::vector<std::uint8_t> m_pixels;

    // The shelf being filled: its top, its height so far and where its next region starts.
    std::int32_t m_shelfTop{ 0 };
    std::int32_t m_shelfHeight{ 0 };
    std::int32_t m_shelfX{ 0 };

    std::optional<AtlasRect> m_changed;
};

// One glyph of a font, in ems (multiply by a font size for UI units) and in its atlas.
struct Glyph
{
    // The glyph's index in the font; 0 is its missing glyph.
    std::uint32_t index{ 0 };
    // How far the pen moves after the glyph.
    float advance{ 0.0f };
    // The top left of the glyph's quad from the pen on the baseline (y down), and its size, padding included.
    math::Float2 offset;
    math::Float2 size;
    // The glyph's distance field in the atlas; empty for a glyph with no outline (a space).
    AtlasRect atlasRect;
};

// A TrueType font, made from a TTF file's bytes: the face's metrics, glyph advances and kerning, and a glyph atlas of
// signed-distance glyphs. The atlas holds Latin-1 (U+0020 to U+00FF) once the font is made and adds any other glyph the
// first time it is asked for. A codepoint the font lacks gets its missing glyph. Metrics are in ems: multiply them by
// a font size for UI units.
class Font
{
public:
    static constexpr std::string_view assetType{ "Font" }; // For the editor (reflect::FieldInfo::assetType)

    // Reads the font in `ttf`, which it keeps, and renders Latin-1 into its atlas. Fails with InvalidFont when `ttf` is
    // not a TrueType or OpenType font.
    [[nodiscard]] static auto create(std::vector<std::byte> ttf, const FontSettings& settings = {}) -> std::expected<std::shared_ptr<Font>, Error>;

    Font(const Font&) = delete;
    Font& operator=(const Font&) = delete;
    ~Font();

    [[nodiscard]] auto settings() const -> const FontSettings& { return m_settings; }

    // From the baseline up to the top of the tallest glyphs, and down to the bottom of the lowest (negative).
    [[nodiscard]] auto ascent() const -> float { return m_ascent; }
    [[nodiscard]] auto descent() const -> float { return m_descent; }
    // The distance from one baseline to the next.
    [[nodiscard]] auto lineHeight() const -> float { return m_lineHeight; }

    // Whether the font has a glyph of its own for `codepoint`.
    [[nodiscard]] auto hasGlyph(char32_t codepoint) const -> bool;
    // The glyph for `codepoint`, added to the atlas if it is not there yet. The reference stays valid while the font
    // lives.
    [[nodiscard]] auto glyph(char32_t codepoint) -> const Glyph&;
    // What the pen moves by between `left` and `right` on top of the left glyph's advance: usually 0, negative to
    // bring a pair closer.
    [[nodiscard]] auto kerning(char32_t left, char32_t right) const -> float;
    // The same between two glyphs by their index (Glyph::index), for text whose glyphs are already looked up.
    [[nodiscard]] auto glyphKerning(std::uint32_t left, std::uint32_t right) const -> float;

    [[nodiscard]] auto atlas() -> GlyphAtlas& { return m_atlas; }
    [[nodiscard]] auto atlas() const -> const GlyphAtlas& { return m_atlas; }

private:
    // The stb_truetype state, kept out of the interface
    struct Face;

    Font(std::unique_ptr<Face> face, const FontSettings& settings);

    std::unique_ptr<Face> m_face;
    FontSettings m_settings;
    float m_ascent{ 0.0f };
    float m_descent{ 0.0f };
    float m_lineHeight{ 0.0f };
    GlyphAtlas m_atlas;
    // The glyph index of each codepoint asked for, and the glyphs by index (a missing codepoint shares glyph 0)
    std::unordered_map<char32_t, std::uint32_t> m_codepoints;
    std::unordered_map<std::uint32_t, Glyph> m_glyphs;
};
}
