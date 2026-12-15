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

// Reads big-endian values out of a font's bytes. A read outside them returns 0 and marks the reader failed, so a
// malformed table never reads past the font.
class FontReader
{
public:
    explicit FontReader(std::span<const std::byte> bytes) :
        m_bytes{ bytes }
    {
    }

    [[nodiscard]] auto failed() const -> bool { return m_failed; }
    void fail() { m_failed = true; }

    // Whether `size` bytes from `offset` lie inside the font; marks the reader failed when not
    auto fits(std::size_t offset, std::size_t size) -> bool
    {
        if (offset > m_bytes.size() || m_bytes.size() - offset < size)
            m_failed = true;
        return !m_failed;
    }

    [[nodiscard]] auto u16(std::size_t offset) -> std::uint16_t
    {
        if (!fits(offset, 2))
            return 0;
        return static_cast<std::uint16_t>((std::to_integer<std::uint16_t>(m_bytes[offset]) << 8) | std::to_integer<std::uint16_t>(m_bytes[offset + 1]));
    }

    [[nodiscard]] auto i16(std::size_t offset) -> std::int16_t { return static_cast<std::int16_t>(u16(offset)); }

    [[nodiscard]] auto u32(std::size_t offset) -> std::uint32_t
    {
        const std::uint32_t high = u16(offset);
        return (high << 16) | u16(offset + 2);
    }

private:
    std::span<const std::byte> m_bytes;
    bool m_failed{ false };
};

// A run of consecutive glyphs and its value: the coverage index of `first` in a coverage table, the class of all of
// them in a class definition
struct GlyphRange
{
    std::uint16_t first{ 0 };
    std::uint16_t last{ 0 };
    std::uint16_t value{ 0 };
};

// Glyph ranges sorted by their first glyph
using GlyphRanges = std::vector<GlyphRange>;

auto findRange(const GlyphRanges& ranges, std::uint16_t glyph) -> const GlyphRange*
{
    const auto after = std::ranges::upper_bound(ranges, glyph, {}, &GlyphRange::first);
    if (after == ranges.begin() || std::prev(after)->last < glyph)
        return nullptr;
    return &*std::prev(after);
}

auto coverageIndex(const GlyphRanges& coverage, std::uint16_t glyph) -> std::optional<std::uint32_t>
{
    const GlyphRange* range = findRange(coverage, glyph);
    if (!range)
        return std::nullopt;
    return static_cast<std::uint32_t>(range->value) + (glyph - range->first);
}

auto glyphClass(const GlyphRanges& classes, std::uint16_t glyph) -> std::uint16_t
{
    const GlyphRange* range = findRange(classes, glyph);
    return range ? range->value : 0;
}

// A value record (OpenType ValueFormat) holds two bytes for each field its format has; the X advance follows the two
// placements
constexpr std::uint16_t xAdvanceFlag = 0x0004;

auto valueRecordSize(std::uint16_t valueFormat) -> std::size_t
{
    return 2 * static_cast<std::size_t>(std::popcount(static_cast<std::uint16_t>(valueFormat & 0x00FF)));
}

auto xAdvanceOffset(std::uint16_t valueFormat) -> std::size_t
{
    return 2 * static_cast<std::size_t>(std::popcount(static_cast<std::uint16_t>(valueFormat & 0x0003)));
}

auto readCoverage(FontReader& reader, std::size_t offset) -> GlyphRanges
{
    GlyphRanges ranges;
    const std::uint16_t format = reader.u16(offset);
    const std::uint16_t count = reader.u16(offset + 2);
    if (format == 1)
    {
        if (!reader.fits(offset + 4, 2 * std::size_t{ count }))
            return {};
        for (std::uint16_t i = 0; i < count; ++i)
        {
            const std::uint16_t glyph = reader.u16(offset + 4 + 2 * std::size_t{ i });
            // Consecutive glyphs at consecutive indices share a range
            if (!ranges.empty() && ranges.back().last + 1 == glyph && ranges.back().value + (glyph - ranges.back().first) == i)
                ranges.back().last = glyph;
            else
                ranges.push_back({ .first = glyph, .last = glyph, .value = i });
        }
    }
    else if (format == 2)
    {
        if (!reader.fits(offset + 4, 6 * std::size_t{ count }))
            return {};
        for (std::uint16_t i = 0; i < count; ++i)
        {
            const std::size_t record = offset + 4 + 6 * std::size_t{ i };
            const GlyphRange range{ .first = reader.u16(record), .last = reader.u16(record + 2), .value = reader.u16(record + 4) };
            if (range.first <= range.last)
                ranges.push_back(range);
        }
    }
    else
    {
        reader.fail();
    }
    std::ranges::sort(ranges, {}, &GlyphRange::first);
    return ranges;
}

// The ranges of a class definition's glyphs in classes other than 0, the class of every glyph it doesn't list
auto readClassDef(FontReader& reader, std::size_t offset) -> GlyphRanges
{
    GlyphRanges ranges;
    const std::uint16_t format = reader.u16(offset);
    if (format == 1)
    {
        const std::uint32_t start = reader.u16(offset + 2);
        const std::uint16_t count = reader.u16(offset + 4);
        if (!reader.fits(offset + 6, 2 * std::size_t{ count }))
            return {};
        for (std::uint32_t i = 0; i < count && start + i <= 0xFFFF; ++i)
        {
            const auto glyph = static_cast<std::uint16_t>(start + i);
            const std::uint16_t value = reader.u16(offset + 6 + 2 * std::size_t{ i });
            if (value == 0)
                continue;
            if (!ranges.empty() && ranges.back().last + 1 == glyph && ranges.back().value == value)
                ranges.back().last = glyph;
            else
                ranges.push_back({ .first = glyph, .last = glyph, .value = value });
        }
    }
    else if (format == 2)
    {
        const std::uint16_t count = reader.u16(offset + 2);
        if (!reader.fits(offset + 4, 6 * std::size_t{ count }))
            return {};
        for (std::uint16_t i = 0; i < count; ++i)
        {
            const std::size_t record = offset + 4 + 6 * std::size_t{ i };
            const GlyphRange range{ .first = reader.u16(record), .last = reader.u16(record + 2), .value = reader.u16(record + 4) };
            if (range.first <= range.last && range.value != 0)
                ranges.push_back(range);
        }
    }
    else
    {
        reader.fail();
    }
    std::ranges::sort(ranges, {}, &GlyphRange::first);
    return ranges;
}

// A pair-adjustment subtable (GPOS lookup type 2) reduced to the X advance of its pairs' first glyph, in font units
struct PairAdjustment
{
    struct SecondGlyph
    {
        std::uint16_t glyph{ 0 };
        std::int16_t advance{ 0 };
    };

    // Format 1: the pairs of the covered first glyph at coverage index i are
    // pairs[pairSetStarts[i], pairSetStarts[i + 1]), sorted by the second glyph
    struct PairSets
    {
        std::vector<std::uint32_t> pairSetStarts;
        std::vector<SecondGlyph> pairs;
    };

    // Format 2: the advance of each pair of classes, row by row; empty when the subtable adjusts no X advance
    struct ClassPairs
    {
        GlyphRanges firstClasses;
        GlyphRanges secondClasses;
        std::uint16_t firstClassCount{ 0 };
        std::uint16_t secondClassCount{ 0 };
        std::vector<std::int16_t> advances;
    };

    GlyphRanges coverage;
    std::variant<PairSets, ClassPairs> pairs;

    // The pair's advance when this subtable holds the pair, which ends the search through its lookup's subtables
    [[nodiscard]] auto find(std::uint16_t left, std::uint16_t right) const -> std::optional<std::int16_t>
    {
        const auto index = coverageIndex(coverage, left);
        if (!index)
            return std::nullopt;
        if (const auto* sets = std::get_if<PairSets>(&pairs))
        {
            if (*index + 1 >= sets->pairSetStarts.size())
                return std::nullopt;
            const auto begin = sets->pairs.begin() + sets->pairSetStarts[*index];
            const auto end = sets->pairs.begin() + sets->pairSetStarts[*index + 1];
            const auto pair = std::ranges::lower_bound(begin, end, right, {}, &SecondGlyph::glyph);
            if (pair == end || pair->glyph != right)
                return std::nullopt;
            return pair->advance;
        }
        const auto& classes = std::get<ClassPairs>(pairs);
        const std::uint16_t firstClass = glyphClass(classes.firstClasses, left);
        const std::uint16_t secondClass = glyphClass(classes.secondClasses, right);
        if (firstClass >= classes.firstClassCount || secondClass >= classes.secondClassCount)
            return std::nullopt;
        if (classes.advances.empty())
            return std::int16_t{ 0 };
        return classes.advances[std::size_t{ firstClass } * classes.secondClassCount + secondClass];
    }
};

auto readPairAdjustment(FontReader& reader, std::size_t offset) -> PairAdjustment
{
    PairAdjustment adjustment;
    const std::uint16_t format = reader.u16(offset);
    adjustment.coverage = readCoverage(reader, offset + reader.u16(offset + 2));
    const std::uint16_t firstFormat = reader.u16(offset + 4);
    const std::uint16_t secondFormat = reader.u16(offset + 6);
    const bool hasAdvance = (firstFormat & xAdvanceFlag) != 0;
    const std::size_t advanceOffset = xAdvanceOffset(firstFormat);
    const std::size_t valuesSize = valueRecordSize(firstFormat) + valueRecordSize(secondFormat);

    if (format == 1)
    {
        PairAdjustment::PairSets sets;
        const std::uint16_t setCount = reader.u16(offset + 8);
        const std::size_t recordSize = 2 + valuesSize;
        sets.pairSetStarts.push_back(0);
        for (std::uint16_t set = 0; set < setCount && !reader.failed(); ++set)
        {
            const std::size_t setOffset = offset + reader.u16(offset + 10 + 2 * std::size_t{ set });
            const std::uint16_t pairCount = reader.u16(setOffset);
            if (!reader.fits(setOffset + 2, recordSize * pairCount))
                break;
            const auto setBegin = static_cast<std::ptrdiff_t>(sets.pairs.size());
            for (std::uint16_t pair = 0; pair < pairCount; ++pair)
            {
                const std::size_t record = setOffset + 2 + recordSize * pair;
                const std::int16_t advance = hasAdvance ? reader.i16(record + 2 + advanceOffset) : std::int16_t{ 0 };
                sets.pairs.push_back({ .glyph = reader.u16(record), .advance = advance });
            }
            std::ranges::stable_sort(sets.pairs.begin() + setBegin, sets.pairs.end(), {}, &PairAdjustment::SecondGlyph::glyph);
            sets.pairSetStarts.push_back(static_cast<std::uint32_t>(sets.pairs.size()));
        }
        adjustment.pairs = std::move(sets);
    }
    else if (format == 2)
    {
        PairAdjustment::ClassPairs classes;
        classes.firstClasses = readClassDef(reader, offset + reader.u16(offset + 8));
        classes.secondClasses = readClassDef(reader, offset + reader.u16(offset + 10));
        classes.firstClassCount = reader.u16(offset + 12);
        classes.secondClassCount = reader.u16(offset + 14);
        const std::size_t classPairCount = std::size_t{ classes.firstClassCount } * classes.secondClassCount;
        // A subtable that adjusts no X advance still ends the search for the pairs it covers, with 0
        if (hasAdvance && reader.fits(offset + 16, classPairCount * valuesSize))
        {
            classes.advances.reserve(classPairCount);
            for (std::size_t i = 0; i < classPairCount; ++i)
                classes.advances.push_back(reader.i16(offset + 16 + i * valuesSize + advanceOffset));
        }
        adjustment.pairs = std::move(classes);
    }
    else
    {
        reader.fail();
    }
    return adjustment;
}

// The kerning in a font's GPOS table: the pair adjustments of its `kern` feature's lookups
struct GposKerning
{
    // Each lookup's subtables, in lookup list order
    std::vector<std::vector<PairAdjustment>> lookups;

    // In font units: each lookup adds the advance of its first subtable that holds the pair
    [[nodiscard]] auto advance(std::uint16_t left, std::uint16_t right) const -> std::int32_t
    {
        std::int32_t advance = 0;
        for (const auto& lookup : lookups)
        {
            for (const PairAdjustment& subtable : lookup)
            {
                if (const auto pairAdvance = subtable.find(left, right))
                {
                    advance += *pairAdvance;
                    break;
                }
            }
        }
        return advance;
    }
};

// Reads the kerning of the GPOS table at `gpos` (from the start of `font`), following extension lookups (type 9) to
// the pair adjustments they wrap. A malformed table ends the read with the subtables read before it.
auto readGposKerning(std::span<const std::byte> font, std::size_t gpos) -> GposKerning
{
    constexpr std::uint16_t pairAdjustmentType = 2;
    constexpr std::uint16_t extensionType = 9;
    constexpr std::uint32_t kernTag = 0x6B65726E; // 'kern'

    FontReader reader{ font };
    GposKerning kerning;
    if (reader.u16(gpos) != 1)
        return kerning;
    const std::size_t featureList = gpos + reader.u16(gpos + 6);
    const std::size_t lookupList = gpos + reader.u16(gpos + 8);

    // The feature list holds the features of every script and language system
    std::vector<std::uint16_t> lookupIndices;
    const std::uint16_t featureCount = reader.u16(featureList);
    for (std::uint16_t i = 0; i < featureCount && !reader.failed(); ++i)
    {
        const std::size_t record = featureList + 2 + 6 * std::size_t{ i };
        if (reader.u32(record) != kernTag)
            continue;
        const std::size_t feature = featureList + reader.u16(record + 4);
        const std::uint16_t lookupCount = reader.u16(feature + 2);
        for (std::uint16_t j = 0; j < lookupCount && !reader.failed(); ++j)
            lookupIndices.push_back(reader.u16(feature + 4 + 2 * std::size_t{ j }));
    }
    if (reader.failed())
        return kerning;
    // Lookups apply in lookup list order, each once
    std::ranges::sort(lookupIndices);
    const auto duplicates = std::ranges::unique(lookupIndices);
    lookupIndices.erase(duplicates.begin(), duplicates.end());

    const std::uint16_t lookupCount = reader.u16(lookupList);
    for (const std::uint16_t index : lookupIndices)
    {
        if (index >= lookupCount || reader.failed())
            break;
        const std::size_t lookup = lookupList + reader.u16(lookupList + 2 + 2 * std::size_t{ index });
        const std::uint16_t type = reader.u16(lookup);
        const std::uint16_t subtableCount = reader.u16(lookup + 4);
        if (type != pairAdjustmentType && type != extensionType)
            continue;

        std::vector<PairAdjustment> subtables;
        for (std::uint16_t i = 0; i < subtableCount && !reader.failed(); ++i)
        {
            std::size_t subtable = lookup + reader.u16(lookup + 6 + 2 * std::size_t{ i });
            if (type == extensionType)
            {
                if (reader.u16(subtable) != 1)
                {
                    reader.fail();
                    break;
                }
                if (reader.u16(subtable + 2) != pairAdjustmentType)
                    continue;
                subtable += reader.u32(subtable + 4);
            }
            PairAdjustment adjustment = readPairAdjustment(reader, subtable);
            if (!reader.failed())
                subtables.push_back(std::move(adjustment));
        }
        if (!subtables.empty())
            kerning.lookups.push_back(std::move(subtables));
    }
    return kerning;
}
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
    // When the font has a GPOS table; without one, stb_truetype reads the `kern` table
    std::optional<GposKerning> gposKerning;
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
    // stb_truetype doesn't follow extension lookups, where fonts like Inter keep most of their kerning
    if (face->info.gpos > 0)
        face->gposKerning = readGposKerning(face->ttf, static_cast<std::size_t>(face->info.gpos));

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
    return glyphKerning(static_cast<std::uint32_t>(leftIndex), static_cast<std::uint32_t>(rightIndex));
}

auto Font::glyphKerning(std::uint32_t left, std::uint32_t right) const -> float
{
    if (m_face->gposKerning)
    {
        const std::int32_t advance = m_face->gposKerning->advance(static_cast<std::uint16_t>(left), static_cast<std::uint16_t>(right));
        return static_cast<float>(advance) * m_face->emScale;
    }
    return static_cast<float>(stbtt_GetGlyphKernAdvance(&m_face->info, static_cast<int>(left), static_cast<int>(right))) * m_face->emScale;
}
}
