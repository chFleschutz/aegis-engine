module;

#include <cassert>

#include <stb/stb_truetype.h>

module aegis.ui;
import std;
import aegis.math;

namespace aegis::ui
{
namespace
{
// The first and last codepoint a font renders when it is made: Latin-1
constexpr char32_t firstEagerCodepoint = 0x20;
constexpr char32_t lastEagerCodepoint = 0xFF;

// The distance field's value on a glyph's edge
constexpr unsigned char edgeValue = 128;
}

GlyphAtlas::GlyphAtlas(std::int32_t width, std::int32_t height) :
    m_width{ std::max(width, 1) },
    m_height{ std::max(height, 1) },
    m_pixels(static_cast<std::size_t>(m_width) * static_cast<std::size_t>(m_height), 0),
    m_changed{ AtlasRect{ .x = 0, .y = 0, .width = m_width, .height = m_height } }
{
}

auto GlyphAtlas::allocate(std::int32_t width, std::int32_t height) -> AtlasRect
{
    if (width <= 0 || height <= 0)
        return {};

    std::int32_t newWidth = m_width;
    while (newWidth < width)
        newWidth *= 2;
    if (m_shelfX + width > newWidth)
    {
        m_shelfTop += m_shelfHeight;
        m_shelfHeight = 0;
        m_shelfX = 0;
    }
    std::int32_t newHeight = m_height;
    while (newHeight < m_shelfTop + height)
        newHeight *= 2;
    if (newWidth != m_width || newHeight != m_height)
        grow(newWidth, newHeight);

    const AtlasRect rect{ .x = m_shelfX, .y = m_shelfTop, .width = width, .height = height };
    // One pixel apart, so a quad's bilinear filtering never reads a neighbour
    m_shelfX += width + 1;
    m_shelfHeight = std::max(m_shelfHeight, height + 1);
    return rect;
}

void GlyphAtlas::write(const AtlasRect& rect, std::span<const std::uint8_t> pixels)
{
    assert(rect.x >= 0 && rect.y >= 0 && rect.x + rect.width <= m_width && rect.y + rect.height <= m_height);
    assert(pixels.size() == static_cast<std::size_t>(rect.width) * static_cast<std::size_t>(rect.height));
    if (rect.isEmpty())
        return;
    const auto rowBytes = static_cast<std::size_t>(rect.width);
    for (std::int32_t row = 0; row < rect.height; ++row)
    {
        const auto source = pixels.subspan(static_cast<std::size_t>(row) * rowBytes, rowBytes);
        const auto target = static_cast<std::size_t>(rect.y + row) * static_cast<std::size_t>(m_width) + static_cast<std::size_t>(rect.x);
        std::ranges::copy(source, m_pixels.begin() + static_cast<std::ptrdiff_t>(target));
    }
    markChanged(rect);
}

auto GlyphAtlas::takeChangedRegion() -> std::optional<AtlasRect>
{
    return std::exchange(m_changed, std::nullopt);
}

void GlyphAtlas::grow(std::int32_t width, std::int32_t height)
{
    std::vector<std::uint8_t> pixels(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), 0);
    for (std::int32_t row = 0; row < m_height; ++row)
    {
        const auto source = m_pixels.begin() + static_cast<std::ptrdiff_t>(row) * m_width;
        std::copy(source, source + m_width, pixels.begin() + static_cast<std::ptrdiff_t>(row) * width);
    }
    m_pixels = std::move(pixels);
    m_width = width;
    m_height = height;
    m_changed = AtlasRect{ .x = 0, .y = 0, .width = m_width, .height = m_height };
}

void GlyphAtlas::markChanged(const AtlasRect& rect)
{
    if (!m_changed)
    {
        m_changed = rect;
        return;
    }
    const std::int32_t left = std::min(m_changed->x, rect.x);
    const std::int32_t top = std::min(m_changed->y, rect.y);
    const std::int32_t right = std::max(m_changed->x + m_changed->width, rect.x + rect.width);
    const std::int32_t bottom = std::max(m_changed->y + m_changed->height, rect.y + rect.height);
    m_changed = AtlasRect{ .x = left, .y = top, .width = right - left, .height = bottom - top };
}

struct Font::Face
{
    std::vector<std::byte> ttf;
    stbtt_fontinfo info{};
    // Font units to ems
    float emScale{ 0.0f };
};

auto Font::create(std::vector<std::byte> ttf, const FontSettings& settings) -> std::expected<std::shared_ptr<Font>, Error>
{
    if (settings.baseSize <= 0.0f || settings.spread <= 0.0f || settings.atlasWidth <= 0 || settings.atlasHeight <= 0)
        return makeError(ErrorCode::InvalidFont, "the font settings need a positive base size, spread and atlas size");

    auto face = std::make_unique<Face>();
    face->ttf = std::move(ttf);
    const auto* data = reinterpret_cast<const unsigned char*>(face->ttf.data());
    // stb_truetype reads the first bytes to tell whether this is a font at all
    const int offset = face->ttf.size() >= 12 ? stbtt_GetFontOffsetForIndex(data, 0) : -1;
    if (offset < 0 || stbtt_InitFont(&face->info, data, offset) == 0)
        return makeError(ErrorCode::InvalidFont, "the data is not a TrueType or OpenType font");
    face->emScale = stbtt_ScaleForMappingEmToPixels(&face->info, 1.0f);

    std::shared_ptr<Font> font{ new Font{ std::move(face), settings } };
    for (char32_t codepoint = firstEagerCodepoint; codepoint <= lastEagerCodepoint; ++codepoint)
        static_cast<void>(font->glyph(codepoint));
    return font;
}

Font::Font(std::unique_ptr<Face> face, const FontSettings& settings) :
    m_face{ std::move(face) },
    m_settings{ settings },
    m_atlas{ settings.atlasWidth, settings.atlasHeight }
{
    int ascent = 0;
    int descent = 0;
    int lineGap = 0;
    stbtt_GetFontVMetrics(&m_face->info, &ascent, &descent, &lineGap);
    m_ascent = static_cast<float>(ascent) * m_face->emScale;
    m_descent = static_cast<float>(descent) * m_face->emScale;
    m_lineHeight = static_cast<float>(ascent - descent + lineGap) * m_face->emScale;
}

Font::~Font() = default;

auto Font::hasGlyph(char32_t codepoint) const -> bool
{
    return stbtt_FindGlyphIndex(&m_face->info, static_cast<int>(codepoint)) != 0;
}

auto Font::glyph(char32_t codepoint) -> const Glyph&
{
    if (const auto known = m_codepoints.find(codepoint); known != m_codepoints.end())
        return m_glyphs.at(known->second);

    const int index = stbtt_FindGlyphIndex(&m_face->info, static_cast<int>(codepoint));
    const auto glyphIndex = static_cast<std::uint32_t>(index);
    m_codepoints.emplace(codepoint, glyphIndex);
    if (const auto known = m_glyphs.find(glyphIndex); known != m_glyphs.end())
        return known->second;

    int advance = 0;
    int leftSideBearing = 0;
    stbtt_GetGlyphHMetrics(&m_face->info, index, &advance, &leftSideBearing);
    Glyph glyph{ .index = glyphIndex, .advance = static_cast<float>(advance) * m_face->emScale };

    const float scale = m_face->emScale * m_settings.baseSize;
    const int padding = static_cast<int>(std::ceil(m_settings.spread));
    const float distanceScale = static_cast<float>(edgeValue) / m_settings.spread;
    int width = 0;
    int height = 0;
    int xOffset = 0;
    int yOffset = 0;
    unsigned char* distances = stbtt_GetGlyphSDF(&m_face->info, scale, index, padding, edgeValue, distanceScale, &width, &height, &xOffset, &yOffset);
    if (distances)
    {
        glyph.offset = math::Float2{ static_cast<float>(xOffset), static_cast<float>(yOffset) } / m_settings.baseSize;
        glyph.size = math::Float2{ static_cast<float>(width), static_cast<float>(height) } / m_settings.baseSize;
        glyph.atlasRect = m_atlas.allocate(width, height);
        m_atlas.write(glyph.atlasRect, { distances, static_cast<std::size_t>(width) * static_cast<std::size_t>(height) });
        stbtt_FreeSDF(distances, nullptr);
    }
    return m_glyphs.emplace(glyphIndex, glyph).first->second;
}

auto Font::kerning(char32_t left, char32_t right) const -> float
{
    const int leftIndex = stbtt_FindGlyphIndex(&m_face->info, static_cast<int>(left));
    const int rightIndex = stbtt_FindGlyphIndex(&m_face->info, static_cast<int>(right));
    return static_cast<float>(stbtt_GetGlyphKernAdvance(&m_face->info, leftIndex, rightIndex)) * m_face->emScale;
}
}
