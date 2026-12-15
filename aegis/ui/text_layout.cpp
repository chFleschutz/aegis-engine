module aegis.ui;
import std;
import aegis.math;

namespace aegis::ui
{
namespace
{
constexpr char32_t replacementCharacter = 0xFFFD;

// A codepoint and its glyph, looked up once for the whole layout
struct ShapedGlyph
{
    char32_t codepoint{ 0 };
    const Glyph* glyph{ nullptr };
};

using ShapedLine = std::vector<ShapedGlyph>;

auto shape(Font& font, std::u32string_view text) -> ShapedLine
{
    ShapedLine shaped;
    shaped.reserve(text.size());
    for (const char32_t codepoint : text)
        shaped.push_back({ .codepoint = codepoint, .glyph = &font.glyph(codepoint) });
    return shaped;
}

auto kerning(const Font& font, const ShapedGlyph& left, const ShapedGlyph& right) -> float
{
    return font.glyphKerning(left.glyph->index, right.glyph->index);
}

// The width of `line` at `fontSize`: its glyphs' advances and the kerning between them
auto measure(const Font& font, std::span<const ShapedGlyph> line, float fontSize) -> float
{
    float width = 0.0f;
    for (std::size_t i = 0; i < line.size(); ++i)
    {
        if (i > 0)
            width += kerning(font, line[i - 1], line[i]);
        width += line[i].glyph->advance;
    }
    return width * fontSize;
}

void trimTrailingSpaces(ShapedLine& line)
{
    while (!line.empty() && line.back().codepoint == U' ')
        line.pop_back();
}

// Appends `paragraph`'s lines to `lines`, each broken at its last space before it grows wider than `width`
void wrapParagraph(const Font& font, std::span<const ShapedGlyph> paragraph, float fontSize, float width, std::vector<ShapedLine>& lines)
{
    std::size_t start = 0;
    while (true)
    {
        // The last space after the line's first codepoint: where it breaks. Spaces themselves never break a line, they
        // hang past its end.
        std::optional<std::size_t> breakAt;
        bool hasWord = false;
        // The width of the line so far, from its start through `end`, in ems: summed as measure sums it
        float lineWidth = 0.0f;
        std::size_t end = start;
        for (; end < paragraph.size(); ++end)
        {
            if (end > start)
                lineWidth += kerning(font, paragraph[end - 1], paragraph[end]);
            lineWidth += paragraph[end].glyph->advance;
            if (paragraph[end].codepoint == U' ')
            {
                // Spaces before the line's first word indent it and never break it
                if (hasWord)
                    breakAt = end;
                continue;
            }
            hasWord = true;
            if (breakAt && lineWidth * fontSize > width)
                break;
        }
        if (end == paragraph.size())
        {
            lines.emplace_back(std::from_range, paragraph.subspan(start));
            return;
        }
        ShapedLine line{ std::from_range, paragraph.subspan(start, *breakAt - start) };
        trimTrailingSpaces(line);
        lines.push_back(std::move(line));
        start = *breakAt;
        while (start < paragraph.size() && paragraph[start].codepoint == U' ')
            ++start;
    }
}

// `line` cut until it fits `width` with `mark` after it, then `mark` appended; just `mark` when nothing fits
auto ellipsize(const Font& font, ShapedLine line, std::span<const ShapedGlyph> mark, float fontSize, float width) -> ShapedLine
{
    // The width of the line's first n glyphs, in ems, for each n: summed as measure sums it
    std::vector<float> prefix(line.size() + 1, 0.0f);
    for (std::size_t i = 0; i < line.size(); ++i)
        prefix[i + 1] = prefix[i] + (i > 0 ? kerning(font, line[i - 1], line[i]) : 0.0f) + line[i].glyph->advance;
    // The width of the first n glyphs with the mark after them, as measure would sum it
    const auto withMark = [&](std::size_t n) {
        float width = prefix[n];
        for (std::size_t j = 0; j < mark.size(); ++j)
        {
            if (j > 0)
                width += kerning(font, mark[j - 1], mark[j]);
            else if (n > 0)
                width += kerning(font, line[n - 1], mark[0]);
            width += mark[j].glyph->advance;
        }
        return width * fontSize;
    };
    std::size_t kept = line.size();
    while (kept > 0 && withMark(kept) > width)
        --kept;
    line.resize(kept);
    trimTrailingSpaces(line);
    line.append_range(mark);
    return line;
}

// How much of the space left over goes before the text, for each alignment
auto spaceBefore(HorizontalAlign align) -> float
{
    switch (align)
    {
    case HorizontalAlign::Start: return 0.0f;
    case HorizontalAlign::Center: return 0.5f;
    case HorizontalAlign::End: return 1.0f;
    }
    return 0.0f;
}

auto spaceBefore(VerticalAlign align) -> float
{
    switch (align)
    {
    case VerticalAlign::Top: return 0.0f;
    case VerticalAlign::Center: return 0.5f;
    case VerticalAlign::Bottom: return 1.0f;
    }
    return 0.0f;
}
}

auto decodeUtf8(std::string_view text) -> std::u32string
{
    std::u32string codepoints;
    codepoints.reserve(text.size());
    std::size_t i = 0;
    while (i < text.size())
    {
        const auto lead = static_cast<std::uint8_t>(text[i]);
        std::size_t length = 0;
        char32_t codepoint = 0;
        char32_t smallest = 0;
        if (lead < 0x80)
        {
            codepoints.push_back(lead);
            ++i;
            continue;
        }
        if ((lead & 0xE0) == 0xC0)
        {
            length = 2;
            codepoint = lead & 0x1Fu;
            smallest = 0x80;
        }
        else if ((lead & 0xF0) == 0xE0)
        {
            length = 3;
            codepoint = lead & 0x0Fu;
            smallest = 0x800;
        }
        else if ((lead & 0xF8) == 0xF0)
        {
            length = 4;
            codepoint = lead & 0x07u;
            smallest = 0x10000;
        }

        bool valid = length > 0 && i + length <= text.size();
        for (std::size_t k = 1; valid && k < length; ++k)
        {
            const auto next = static_cast<std::uint8_t>(text[i + k]);
            valid = (next & 0xC0) == 0x80;
            codepoint = (codepoint << 6) | (next & 0x3Fu);
        }
        valid = valid && codepoint >= smallest && codepoint <= 0x10FFFF && (codepoint < 0xD800 || codepoint > 0xDFFF);
        if (!valid)
        {
            codepoints.push_back(replacementCharacter);
            ++i;
            continue;
        }
        codepoints.push_back(codepoint);
        i += length;
    }
    return codepoints;
}

auto TextLayoutCache::get(Font& font, const TextLayoutDesc& desc) -> const TextLayout&
{
    const bool same = m_layout && m_font == &font && m_text == desc.text && m_desc.fontSize == desc.fontSize && m_desc.box == desc.box && m_desc.horizontalAlign == desc.horizontalAlign && m_desc.verticalAlign == desc.verticalAlign && m_desc.wrap == desc.wrap && m_desc.ellipsis == desc.ellipsis;
    if (!same)
    {
        m_font = &font;
        m_text = desc.text;
        m_desc = desc;
        m_desc.text = {};
        m_layout = TextLayout::create(font, desc);
    }
    return *m_layout;
}

auto TextLayout::create(Font& font, const TextLayoutDesc& desc) -> TextLayout
{
    const float fontSize = desc.fontSize;
    const float lineHeight = font.lineHeight() * fontSize;
    const math::Float2 box = desc.box;

    std::vector<ShapedLine> lines;
    const std::u32string text = decodeUtf8(desc.text);
    const ShapedLine shaped = shape(font, text);
    // Empty text is one empty line, as is the text after a final line break
    for (std::size_t start = 0; start <= text.size();)
    {
        const std::size_t end = std::min(text.find(U'\n', start), text.size());
        std::span<const ShapedGlyph> paragraph = std::span{ shaped }.subspan(start, end - start);
        start = end + 1;
        if (!paragraph.empty() && paragraph.back().codepoint == U'\r')
            paragraph = paragraph.first(paragraph.size() - 1);
        if (desc.wrap && box.x > 0.0f)
            wrapParagraph(font, paragraph, fontSize, box.x, lines);
        else
            lines.emplace_back(std::from_range, paragraph);
    }

    TextLayout layout;
    if (desc.ellipsis)
    {
        const ShapedLine mark = shape(font, font.hasGlyph(U'…') ? U"…" : U"...");
        bool cutLast = false;
        if (box.y > 0.0f && lineHeight > 0.0f)
        {
            // A small tolerance, so a box exactly n lines high keeps n lines
            const auto fitting = std::max<std::size_t>(1, static_cast<std::size_t>(std::floor(box.y / lineHeight + 1e-3f)));
            if (lines.size() > fitting)
            {
                lines.resize(fitting);
                cutLast = true;
            }
        }
        for (std::size_t i = 0; i < lines.size(); ++i)
        {
            const bool forced = cutLast && i + 1 == lines.size();
            const bool tooWide = box.x > 0.0f && measure(font, lines[i], fontSize) > box.x;
            if (!forced && !tooWide)
                continue;
            if (box.x > 0.0f)
            {
                lines[i] = ellipsize(font, std::move(lines[i]), mark, fontSize, box.x);
            }
            else
            {
                trimTrailingSpaces(lines[i]);
                lines[i].append_range(mark);
            }
            layout.elided = true;
        }
    }

    std::vector<float> widths;
    widths.reserve(lines.size());
    for (const auto& line : lines)
    {
        widths.push_back(measure(font, line, fontSize));
        layout.size.x = std::max(layout.size.x, widths.back());
    }
    layout.lineCount = static_cast<std::int32_t>(lines.size());
    layout.size.y = static_cast<float>(lines.size()) * lineHeight;

    const float alignWidth = box.x > 0.0f ? box.x : layout.size.x;
    const float alignHeight = box.y > 0.0f ? box.y : layout.size.y;
    const float top = (alignHeight - layout.size.y) * spaceBefore(desc.verticalAlign);
    for (std::size_t i = 0; i < lines.size(); ++i)
    {
        const ShapedLine& line = lines[i];
        const float baseline = top + static_cast<float>(i) * lineHeight + font.ascent() * fontSize;
        float pen = (alignWidth - widths[i]) * spaceBefore(desc.horizontalAlign);
        for (std::size_t k = 0; k < line.size(); ++k)
        {
            if (k > 0)
                pen += kerning(font, line[k - 1], line[k]) * fontSize;
            const Glyph& glyph = *line[k].glyph;
            if (!glyph.atlasRect.isEmpty())
            {
                layout.glyphs.push_back({
                    .codepoint = line[k].codepoint,
                    .rect = { .position = { pen + glyph.offset.x * fontSize, baseline + glyph.offset.y * fontSize }, .size = glyph.size * fontSize },
                    .atlasRect = glyph.atlasRect,
                });
            }
            pen += glyph.advance * fontSize;
        }
    }
    return layout;
}
}
