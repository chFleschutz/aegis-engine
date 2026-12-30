#include <doctest/doctest.h>

import std;
import aegis.math;
import aegis.paths;
import aegis.ui;

namespace
{
using namespace aegis;
using namespace aegis::ui;

auto interBytes() -> std::vector<std::byte>
{
    std::ifstream file{ paths::content() / "fonts/Inter-Regular.ttf", std::ios::binary };
    REQUIRE(file);
    std::vector<std::byte> bytes;
    for (auto it = std::istreambuf_iterator<char>{ file }; it != std::istreambuf_iterator<char>{}; ++it)
        bytes.push_back(static_cast<std::byte>(*it));
    return bytes;
}

// Inter in an atlas of its own, for a test that checks or fills the atlas; making one is slow in Debug (0.4 s)
auto newInter(const FontSettings& settings = {}) -> std::shared_ptr<Font>
{
    auto font = Font::create(interBytes(), settings);
    REQUIRE(font);
    return *std::move(font);
}

// The Inter that the tests share (default_font.cpp); its atlas may hold glyphs that other tests asked for
auto inter() -> std::shared_ptr<Font>
{
    auto font = ControlTree::defaultFont();
    REQUIRE(font);
    return font;
}

// Inter's font units to ems: its head table's unitsPerEm
constexpr float interEmScale = 1.0f / 2048.0f;

// Big-endian access to a font's bytes, to break its tables on purpose
auto readU16(std::span<const std::byte> bytes, std::size_t offset) -> std::size_t
{
    return (std::to_integer<std::size_t>(bytes[offset]) << 8) | std::to_integer<std::size_t>(bytes[offset + 1]);
}

auto readU32(std::span<const std::byte> bytes, std::size_t offset) -> std::size_t
{
    return (readU16(bytes, offset) << 16) | readU16(bytes, offset + 2);
}

void writeU16(std::span<std::byte> bytes, std::size_t offset, std::uint16_t value)
{
    bytes[offset] = static_cast<std::byte>(value >> 8);
    bytes[offset + 1] = static_cast<std::byte>(value & 0xFF);
}

void writeU32(std::span<std::byte> bytes, std::size_t offset, std::uint32_t value)
{
    writeU16(bytes, offset, static_cast<std::uint16_t>(value >> 16));
    writeU16(bytes, offset + 2, static_cast<std::uint16_t>(value & 0xFFFF));
}

// Where the subtable `subtable` of the GPOS lookup `lookup` starts (an extension subtable's, not the one it wraps)
auto gposSubtable(std::span<const std::byte> bytes, std::size_t lookup, std::size_t subtable) -> std::size_t
{
    const std::size_t tableCount = readU16(bytes, 4);
    for (std::size_t i = 0; i < tableCount; ++i)
    {
        const std::size_t record = 12 + 16 * i;
        if (readU32(bytes, record) != 0x47504F53) // 'GPOS'
            continue;
        const std::size_t gpos = readU32(bytes, record + 8);
        const std::size_t lookupList = gpos + readU16(bytes, gpos + 8);
        const std::size_t lookupOffset = lookupList + readU16(bytes, lookupList + 2 + 2 * lookup);
        return lookupOffset + readU16(bytes, lookupOffset + 6 + 2 * subtable);
    }
    FAIL("the font has no GPOS table");
    return 0;
}

// The sum of the advances and of the kerning between neighbours of `text` (ASCII), at `fontSize`
auto advancesAndKerning(Font& font, std::string_view text, float fontSize) -> float
{
    float width = 0.0f;
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        if (i > 0)
            width += font.kerning(static_cast<char32_t>(text[i - 1]), static_cast<char32_t>(text[i]));
        width += font.glyph(static_cast<char32_t>(text[i])).advance;
    }
    return width * fontSize;
}

auto pixelsOf(const GlyphAtlas& atlas, const AtlasRect& rect) -> std::vector<std::uint8_t>
{
    std::vector<std::uint8_t> pixels;
    for (std::int32_t y = rect.y; y < rect.y + rect.height; ++y)
    {
        const auto row = atlas.pixels().subspan(static_cast<std::size_t>(y * atlas.width() + rect.x), static_cast<std::size_t>(rect.width));
        pixels.insert(pixels.end(), row.begin(), row.end());
    }
    return pixels;
}

auto contains(const AtlasRect& outer, const AtlasRect& inner) -> bool
{
    return inner.x >= outer.x && inner.y >= outer.y && inner.x + inner.width <= outer.x + outer.width && inner.y + inner.height <= outer.y + outer.height;
}
}

TEST_SUITE("ui::GlyphAtlas")
{
    TEST_CASE("hands out regions apart from each other and records the changed region")
    {
        GlyphAtlas atlas{ 16, 16 };
        CHECK(atlas.takeChangedRegion() == AtlasRect{ .x = 0, .y = 0, .width = 16, .height = 16 });
        CHECK_FALSE(atlas.takeChangedRegion());

        const AtlasRect a = atlas.allocate(4, 3);
        const AtlasRect b = atlas.allocate(4, 2);
        CHECK(a == AtlasRect{ .x = 0, .y = 0, .width = 4, .height = 3 });
        CHECK(b == AtlasRect{ .x = 5, .y = 0, .width = 4, .height = 2 });
        // Too wide for the shelf left: the next one starts below the tallest region
        const AtlasRect c = atlas.allocate(8, 2);
        CHECK(c == AtlasRect{ .x = 0, .y = 4, .width = 8, .height = 2 });

        atlas.write(b, std::vector<std::uint8_t>(8, 7));
        atlas.write(c, std::vector<std::uint8_t>(16, 9));
        CHECK(atlas.takeChangedRegion() == AtlasRect{ .x = 0, .y = 0, .width = 9, .height = 6 });
        CHECK(atlas.allocate(0, 5).isEmpty());
    }

    TEST_CASE("grows to twice its height when full and keeps its pixels")
    {
        GlyphAtlas atlas{ 8, 8 };
        const AtlasRect first = atlas.allocate(8, 6);
        atlas.write(first, std::vector<std::uint8_t>(48, 5));
        static_cast<void>(atlas.takeChangedRegion());

        const AtlasRect second = atlas.allocate(8, 6);
        CHECK(atlas.width() == 8);
        CHECK(atlas.height() == 16);
        CHECK(second.y == 7);
        CHECK(pixelsOf(atlas, first) == std::vector<std::uint8_t>(48, 5));
        CHECK(atlas.takeChangedRegion() == AtlasRect{ .x = 0, .y = 0, .width = 8, .height = 16 });
    }
}

TEST_SUITE("ui::Font")
{
    TEST_CASE("rejects data that is not a font")
    {
        const std::string text = "this is not a font file at all";
        std::vector<std::byte> bytes(text.size());
        std::ranges::transform(text, bytes.begin(), [](char c) { return static_cast<std::byte>(c); });
        const auto font = Font::create(std::move(bytes));
        REQUIRE_FALSE(font);
        CHECK(font.error().code == ErrorCode::InvalidFont);
    }

    TEST_CASE("reads the face's metrics and holds Latin-1 once made")
    {
        auto font = newInter();
        CHECK(font->ascent() > 0.0f);
        CHECK(font->descent() < 0.0f);
        CHECK(font->lineHeight() >= font->ascent() - font->descent());
        CHECK(font->hasGlyph(U'A'));
        CHECK_FALSE(font->hasGlyph(U'\U0001F600'));

        // Latin-1 is in the atlas already: asking for its glyphs changes nothing
        static_cast<void>(font->atlas().takeChangedRegion());
        CHECK_FALSE(font->glyph(U'A').atlasRect.isEmpty());
        CHECK_FALSE(font->glyph(U'é').atlasRect.isEmpty());
        CHECK(font->glyph(U' ').atlasRect.isEmpty());
        CHECK_FALSE(font->atlas().takeChangedRegion());
    }

    TEST_CASE("renders a codepoint the font lacks as its missing glyph")
    {
        auto font = inter();
        CHECK(font->glyph(U'\U0001F600').index == 0);
        CHECK(&font->glyph(U'\U0001F600') == &font->glyph(U'\U0001F601'));
    }

    TEST_CASE("adds a glyph outside Latin-1 to the atlas the first time text asks for it")
    {
        auto font = newInter();
        static_cast<void>(font->atlas().takeChangedRegion());

        const TextLayout layout = TextLayout::create(*font, { .text = "\xC4\x80", .fontSize = 20.0f }); // U+0100
        REQUIRE(layout.glyphs.size() == 1);
        CHECK(layout.glyphs[0].codepoint == U'Ā');
        const AtlasRect added = font->glyph(U'Ā').atlasRect;
        CHECK_FALSE(added.isEmpty());
        CHECK(layout.glyphs[0].atlasRect == added);
        CHECK(font->atlas().takeChangedRegion() == added);
        CHECK(std::ranges::any_of(pixelsOf(font->atlas(), added), [](std::uint8_t value) { return value > 128; }));
    }

    TEST_CASE("grows a full atlas and keeps the glyphs it holds")
    {
        auto font = newInter({ .atlasWidth = 256, .atlasHeight = 256 });
        const AtlasRect a = font->glyph(U'A').atlasRect;
        const std::vector<std::uint8_t> before = pixelsOf(font->atlas(), a);
        // The glyph has its distance field in the atlas already, through the growths Latin-1 needed
        REQUIRE(std::ranges::any_of(before, [](std::uint8_t value) { return value > 128; }));
        const std::int32_t height = font->atlas().height();

        for (char32_t codepoint = 0x100; codepoint < 0x2000 && font->atlas().height() == height; ++codepoint)
            static_cast<void>(font->glyph(codepoint));

        CHECK(font->atlas().width() == 256);
        CHECK(font->atlas().height() == height * 2);
        CHECK(font->glyph(U'A').atlasRect == a);
        CHECK(pixelsOf(font->atlas(), a) == before);
        CHECK(font->atlas().takeChangedRegion() == AtlasRect{ .x = 0, .y = 0, .width = 256, .height = height * 2 });
    }

    TEST_CASE("kerns the pairs a font keeps in GPOS extension lookups")
    {
        auto font = inter();
        // Inter keeps these in an extension lookup (type 9) that wraps pair adjustments
        CHECK(font->kerning(U'A', U'V') == doctest::Approx(-140.0f * interEmScale));
        CHECK(font->kerning(U'T', U'o') == doctest::Approx(-160.0f * interEmScale));
        // By glyph index, as TextLayout kerns
        CHECK(font->glyphKerning(font->glyph(U'A').index, font->glyph(U'V').index) == font->kerning(U'A', U'V'));
        const TextLayout layout = TextLayout::create(*font, { .text = "AV", .fontSize = 32.0f });
        CHECK(layout.size.x < (font->glyph(U'A').advance + font->glyph(U'V').advance) * 32.0f);
    }

    TEST_CASE("kerns the pairs of plain GPOS pair-adjustment lookups")
    {
        auto font = inter();
        CHECK(font->kerning(U'7', U'5') == doctest::Approx(-20.0f * interEmScale));
        CHECK(font->kerning(U'.', U'5') == doctest::Approx(-29.0f * interEmScale));
        CHECK(font->kerning(U'o', U'n') == 0.0f);
    }

    TEST_CASE("reads no kerning from a GPOS subtable whose offset leaves the font")
    {
        std::vector<std::byte> bytes = interBytes();
        // The extension subtable that wraps A-V points past the font's end
        const std::size_t extension = gposSubtable(bytes, 1, 0);
        REQUIRE(readU16(bytes, extension + 2) == 2); // It wraps a pair adjustment
        writeU32(bytes, extension + 4, 0xFFFFFF00);
        const auto font = Font::create(std::move(bytes));
        REQUIRE(font);
        CHECK((*font)->kerning(U'A', U'V') == 0.0f);
    }

    TEST_CASE("keeps the kerning read before a malformed GPOS subtable")
    {
        std::vector<std::byte> bytes = interBytes();
        // The lookup that holds 7-5 comes after the one that holds A-V; its first subtable's coverage gets a format
        // OpenType doesn't have
        const std::size_t subtable = gposSubtable(bytes, 2, 0);
        writeU16(bytes, subtable + readU16(bytes, subtable + 2), 0x7777);
        const auto font = Font::create(std::move(bytes));
        REQUIRE(font);
        CHECK((*font)->kerning(U'A', U'V') == doctest::Approx(-140.0f * interEmScale));
        CHECK((*font)->kerning(U'7', U'5') == 0.0f);
    }
}

TEST_SUITE("ui::TextLayout")
{
    TEST_CASE("measures a line as the sum of its advances and kerning")
    {
        auto font = inter();
        // Inter kerns these pairs, so the kerning is part of what is measured
        REQUIRE(font->kerning(U'W', U'a') != 0.0f);
        REQUIRE(font->kerning(U'7', U'5') != 0.0f);
        REQUIRE(font->kerning(U'.', U'5') != 0.0f);
        const TextLayout layout = TextLayout::create(*font, { .text = "Wave 7.5 of 75", .fontSize = 32.0f });
        CHECK(layout.size.x == doctest::Approx(advancesAndKerning(*font, "Wave 7.5 of 75", 32.0f)));
        CHECK(layout.size.y == doctest::Approx(font->lineHeight() * 32.0f));
        CHECK(layout.lineCount == 1);
        CHECK(layout.glyphs.size() == 11); // The spaces have no quad
    }

    TEST_CASE("measures empty text as one line high and zero wide")
    {
        auto font = inter();
        const TextLayout layout = TextLayout::create(*font, { .text = "", .fontSize = 10.0f });
        CHECK(layout.size == math::Float2{ 0.0f, font->lineHeight() * 10.0f });
        CHECK(layout.lineCount == 1);
        CHECK(layout.glyphs.empty());
    }

    TEST_CASE("starts a new line at a line break")
    {
        auto font = inter();
        const TextLayout layout = TextLayout::create(*font, { .text = "ab\ncd", .fontSize = 10.0f });
        CHECK(layout.lineCount == 2);
        REQUIRE(layout.glyphs.size() == 4);
        CHECK(layout.glyphs[2].rect.position.x == doctest::Approx(layout.glyphs[0].rect.position.x + 0.0f).epsilon(0.5));
        CHECK(layout.glyphs[2].rect.top() - layout.glyphs[0].rect.top() == doctest::Approx(font->lineHeight() * 10.0f).epsilon(0.05));
    }

    TEST_CASE("wraps at the last space before the width")
    {
        auto font = inter();
        const float fontSize = 20.0f;
        const float width = advancesAndKerning(*font, "one two", fontSize) + 1.0f;
        const TextLayout layout = TextLayout::create(*font, { .text = "one two three", .fontSize = fontSize, .box = { width, 0.0f }, .wrap = true });
        CHECK(layout.lineCount == 2);
        CHECK(layout.size.x == doctest::Approx(advancesAndKerning(*font, "one two", fontSize)));
        // "three" starts the second line at the left edge
        REQUIRE(layout.glyphs.size() == 11);
        const GlyphQuad& t = layout.glyphs[6];
        CHECK(t.codepoint == U't');
        CHECK(t.rect.left() < fontSize * 0.2f);
        CHECK(t.rect.top() > layout.glyphs[0].rect.top() + font->lineHeight() * fontSize * 0.5f);

        // A word wider than the box stays whole
        const TextLayout narrow = TextLayout::create(*font, { .text = "unbreakable", .fontSize = fontSize, .box = { 10.0f, 0.0f }, .wrap = true });
        CHECK(narrow.lineCount == 1);
        CHECK(narrow.size.x > 10.0f);

        // Spaces before the first word don't break the line before it
        const TextLayout indented = TextLayout::create(*font, { .text = "  unbreakable", .fontSize = fontSize, .box = { 10.0f, 0.0f }, .wrap = true });
        CHECK(indented.lineCount == 1);
    }

    TEST_CASE("ends a line wider than the box with an ellipsis")
    {
        auto font = inter();
        const TextLayout layout = TextLayout::create(*font, { .text = "Hello wonderful world", .fontSize = 20.0f, .box = { 100.0f, 0.0f }, .ellipsis = true });
        CHECK(layout.elided);
        CHECK(layout.lineCount == 1);
        CHECK(layout.size.x <= 100.0f);
        REQUIRE_FALSE(layout.glyphs.empty());
        CHECK(layout.glyphs.front().codepoint == U'H');
        CHECK(layout.glyphs.back().codepoint == U'…');

        // Text that fits keeps all of it
        const TextLayout fits = TextLayout::create(*font, { .text = "Hi", .fontSize = 20.0f, .box = { 100.0f, 0.0f }, .ellipsis = true });
        CHECK_FALSE(fits.elided);
        CHECK(fits.glyphs.size() == 2);
    }

    TEST_CASE("drops the lines below the box's height and ends the last one with an ellipsis")
    {
        auto font = inter();
        const float fontSize = 20.0f;
        const float lineHeight = font->lineHeight() * fontSize;
        const TextLayout layout = TextLayout::create(*font, { .text = "one two three four five six", .fontSize = fontSize, .box = { 80.0f, lineHeight * 2.0f }, .wrap = true, .ellipsis = true });
        CHECK(layout.elided);
        CHECK(layout.lineCount == 2);
        CHECK(layout.size.y == doctest::Approx(lineHeight * 2.0f));
        CHECK(layout.glyphs.back().codepoint == U'…');
    }

    TEST_CASE("wraps each line at the last word that fits")
    {
        auto font = inter();
        const float fontSize = 16.0f;
        const std::string text = "Wave 7.5 of the night arrives at the gate, so AV towers kern their Tower labels while the players wait for "
                                 "the next round of the long evening to begin";
        // At each width, the lines a greedy fit of whole words gives, each measured with the trailing word on it
        for (float width = 60.0f; width < 400.0f; width += 3.0f)
        {
            CAPTURE(width);
            std::int32_t expectedLines = 1;
            float widest = 0.0f;
            std::string line;
            for (const auto part : std::views::split(text, ' '))
            {
                const std::string word{ std::string_view{ part } };
                const std::string candidate = line.empty() ? word : line + " " + word;
                if (!line.empty() && advancesAndKerning(*font, candidate, fontSize) > width)
                {
                    widest = std::max(widest, advancesAndKerning(*font, line, fontSize));
                    ++expectedLines;
                    line = word;
                }
                else
                {
                    line = candidate;
                }
            }
            widest = std::max(widest, advancesAndKerning(*font, line, fontSize));
            const TextLayout layout = TextLayout::create(*font, { .text = text, .fontSize = fontSize, .box = { width, 0.0f }, .wrap = true });
            CHECK(layout.lineCount == expectedLines);
            CHECK(layout.size.x == doctest::Approx(widest));
        }
    }

    TEST_CASE("keeps the most of a line that fits before the ellipsis")
    {
        auto font = inter();
        const float fontSize = 20.0f;
        const std::string text = "AVATAR.Towers.7.5.Wave";
        const Glyph& mark = font->glyph(U'…');
        const auto markKerning = [&](char last) { return font->glyphKerning(font->glyph(static_cast<char32_t>(last)).index, mark.index); };
        // Some of its glyphs kern with the ellipsis, so the kerning before it is part of what is measured
        REQUIRE(std::ranges::any_of(text, [&](char c) { return markKerning(c) != 0.0f; }));
        // The width of the text's first `count` characters with the ellipsis after them
        const auto withMark = [&](std::size_t count) {
            const std::string prefix = text.substr(0, count);
            return advancesAndKerning(*font, prefix, fontSize) + (markKerning(prefix.back()) + mark.advance) * fontSize;
        };
        for (float width = 40.0f; width < advancesAndKerning(*font, text, fontSize); width += 2.0f)
        {
            CAPTURE(width);
            const TextLayout layout = TextLayout::create(*font, { .text = text, .fontSize = fontSize, .box = { width, 0.0f }, .ellipsis = true });
            REQUIRE(layout.elided);
            REQUIRE(layout.glyphs.back().codepoint == U'…');
            const std::size_t kept = layout.glyphs.size() - 1;
            REQUIRE(kept > 0);
            REQUIRE(kept < text.size());
            CHECK(withMark(kept) <= width);
            CHECK(withMark(kept + 1) > width);
        }
    }

    TEST_CASE("centers the lines in the box")
    {
        auto font = inter();
        const float fontSize = 20.0f;
        const math::Float2 box{ 200.0f, 100.0f };
        const TextLayout start = TextLayout::create(*font, { .text = "Hi", .fontSize = fontSize, .box = box });
        const TextLayout centered = TextLayout::create(*font, { .text = "Hi", .fontSize = fontSize, .box = box, .horizontalAlign = HorizontalAlign::Center, .verticalAlign = VerticalAlign::Center });
        REQUIRE(centered.glyphs.size() == start.glyphs.size());
        const float shiftX = (box.x - start.size.x) * 0.5f;
        const float shiftY = (box.y - start.size.y) * 0.5f;
        for (std::size_t i = 0; i < start.glyphs.size(); ++i)
        {
            CHECK(centered.glyphs[i].rect.left() == doctest::Approx(start.glyphs[i].rect.left() + shiftX));
            CHECK(centered.glyphs[i].rect.top() == doctest::Approx(start.glyphs[i].rect.top() + shiftY));
        }

        const TextLayout ended = TextLayout::create(*font, { .text = "Hi", .fontSize = fontSize, .box = box, .horizontalAlign = HorizontalAlign::End, .verticalAlign = VerticalAlign::Bottom });
        CHECK(ended.glyphs[0].rect.left() == doctest::Approx(start.glyphs[0].rect.left() + box.x - start.size.x));
        CHECK(ended.glyphs[0].rect.top() == doctest::Approx(start.glyphs[0].rect.top() + box.y - start.size.y));
    }

    TEST_CASE("shows invalid UTF-8 as U+FFFD")
    {
        CHECK(decodeUtf8("a\xC3\xA9\xE2\x80\xA6") == U"aé…");
        CHECK(decodeUtf8("\xFF") == U"�");
        CHECK(decodeUtf8("\xC0\xAF") == U"��");      // Overlong
        CHECK(decodeUtf8("\xED\xA0\x80") == U"���"); // A surrogate
        CHECK(decodeUtf8("\xE2\x80") == U"��");      // Cut short

        auto font = inter();
        const TextLayout layout = TextLayout::create(*font, { .text = "\xFF", .fontSize = 20.0f });
        REQUIRE(layout.glyphs.size() == 1);
        CHECK(layout.glyphs[0].codepoint == U'�');
    }

    TEST_CASE("puts the caret offsets where the glyphs' pens are, kerned pairs included")
    {
        auto font = inter();
        const float fontSize = 20.0f;
        // Inter kerns A-V, W-a and 7-5; the spaces have no glyph quad but a boundary each
        REQUIRE(font->kerning(U'A', U'V') != 0.0f);
        REQUIRE(font->kerning(U'W', U'a') != 0.0f);
        REQUIRE(font->kerning(U'7', U'5') != 0.0f);
        const std::string text = "AVA Wave 75 \xC3\xA9\xE2\x82\xAC";
        const std::u32string codepoints = decodeUtf8(text);
        const std::vector<float> offsets = caretOffsets(*font, text, fontSize);
        const TextLayout layout = TextLayout::create(*font, { .text = text, .fontSize = fontSize });
        REQUIRE(offsets.size() == codepoints.size() + 1);
        CHECK(offsets.front() == 0.0f);
        CHECK(offsets.back() == doctest::Approx(layout.size.x));

        // Each glyph quad's pen (its left less the glyph's bearing) is the boundary before its codepoint
        std::size_t quad = 0;
        for (std::size_t k = 0; k < codepoints.size(); ++k)
        {
            if (codepoints[k] == U' ')
                continue;
            REQUIRE(quad < layout.glyphs.size());
            const GlyphQuad& glyph = layout.glyphs[quad++];
            REQUIRE(glyph.codepoint == codepoints[k]);
            CHECK(glyph.rect.left() - font->glyph(codepoints[k]).offset.x * fontSize == doctest::Approx(offsets[k]));
        }
        CHECK(quad == layout.glyphs.size());
        // Kerned: the boundary after A is its advance plus the A-V kerning
        CHECK(offsets[1] == doctest::Approx((font->glyph(U'A').advance + font->kerning(U'A', U'V')) * fontSize));
    }

    TEST_CASE("gives one caret offset per codepoint and one more, U+FFFD for each invalid byte")
    {
        auto font = inter();
        CHECK(caretOffsets(*font, "", 16.0f) == std::vector{ 0.0f });
        CHECK(caretOffsets(*font, "\xF0\x9F\x98\x80", 16.0f).size() == 2);
        const std::vector<float> invalid = caretOffsets(*font, "a\xFF"
                                                               "b",
            16.0f);
        REQUIRE(invalid.size() == 4);
        CHECK(invalid[2] - invalid[1] == doctest::Approx(font->glyph(U'\xFFFD').advance * 16.0f + font->kerning(U'\xFFFD', U'b') * 16.0f));
    }
}

TEST_SUITE("ui::TextLayoutCache")
{
    // Whether `cached` is what TextLayout::create makes of `desc` with `font`
    auto matchesFresh(const TextLayout& cached, Font& font, const TextLayoutDesc& desc) -> bool
    {
        const TextLayout fresh = TextLayout::create(font, desc);
        if (cached.size != fresh.size || cached.lineCount != fresh.lineCount || cached.elided != fresh.elided || cached.glyphs.size() != fresh.glyphs.size())
            return false;
        for (std::size_t i = 0; i < fresh.glyphs.size(); ++i)
        {
            const GlyphQuad& a = cached.glyphs[i];
            const GlyphQuad& b = fresh.glyphs[i];
            if (a.codepoint != b.codepoint || a.rect.position != b.rect.position || a.rect.size != b.rect.size || a.atlasRect != b.atlasRect)
                return false;
        }
        return true;
    }

    TEST_CASE("lays the text out again when the text, the font or a field changes")
    {
        auto font = inter();
        auto otherFont = newInter({ .baseSize = 32.0f });
        TextLayoutCache cache;
        // The desc's text is a view: the cache keeps its own copy, so changing the string in place is a change
        std::string text = "Hello world";
        TextLayoutDesc desc{ .text = text, .fontSize = 20.0f, .box = { 200.0f, 50.0f } };
        CHECK(matchesFresh(cache.get(*font, desc), *font, desc));
        CHECK(matchesFresh(cache.get(*font, desc), *font, desc));

        text = "Hello there";
        CHECK(matchesFresh(cache.get(*font, desc), *font, desc));
        desc.fontSize = 24.0f;
        CHECK(matchesFresh(cache.get(*font, desc), *font, desc));
        desc.box = { 60.0f, 50.0f };
        CHECK(matchesFresh(cache.get(*font, desc), *font, desc));
        desc.horizontalAlign = HorizontalAlign::End;
        CHECK(matchesFresh(cache.get(*font, desc), *font, desc));
        desc.verticalAlign = VerticalAlign::Bottom;
        CHECK(matchesFresh(cache.get(*font, desc), *font, desc));
        desc.wrap = true;
        CHECK(matchesFresh(cache.get(*font, desc), *font, desc));
        desc.ellipsis = true;
        CHECK(matchesFresh(cache.get(*otherFont, desc), *otherFont, desc));
        CHECK(matchesFresh(cache.get(*font, desc), *font, desc));
    }
}

TEST_SUITE("ui::Label")
{
    TEST_CASE("has its text's measured size as its minimum size")
    {
        const auto& font = ControlTree::defaultFont();
        REQUIRE(font);
        ControlTree tree{ ScaleSettings{ .mode = ScaleMode::Dpi } };
        auto& label = tree.root().emplaceChild<Label>("Score: 1200");
        label.setFontSize(24.0f);
        tree.layout({ 800.0f, 600.0f });

        const math::Float2 measured = TextLayout::create(*font, { .text = "Score: 1200", .fontSize = 24.0f }).size;
        CHECK(label.minimumSize().x == doctest::Approx(measured.x));
        CHECK(label.minimumSize().y == doctest::Approx(measured.y));
        CHECK(label.rect().size.x == doctest::Approx(measured.x));
        CHECK(label.textLayout().size.x == doctest::Approx(measured.x));

        // A change of text lays it out again
        label.setText("Score: 1200000");
        tree.layout({ 800.0f, 600.0f });
        CHECK(label.minimumSize().x > measured.x);
    }

    TEST_CASE("measures one line high and zero wide when empty")
    {
        ControlTree tree{ ScaleSettings{ .mode = ScaleMode::Dpi } };
        auto& label = tree.root().emplaceChild<Label>();
        tree.layout({ 800.0f, 600.0f });
        CHECK(label.minimumSize().x == 0.0f);
        CHECK(label.minimumSize().y == doctest::Approx(ControlTree::defaultFont()->lineHeight() * label.effectiveFontSize()));
    }

    TEST_CASE("has no minimum width when it wraps, and the height of its wrapped text")
    {
        ControlTree tree{ ScaleSettings{ .mode = ScaleMode::Dpi } };
        auto& label = tree.root().emplaceChild<Label>("one two three four five six seven");
        label.setWrap(true);
        label.setAnchors(AnchorPreset::TopWide);
        label.setOffsets({ .left = 0.0f, .top = 0.0f, .right = -700.0f, .bottom = 0.0f });
        tree.layout({ 800.0f, 600.0f });

        CHECK(label.minimumSize().x == 0.0f);
        CHECK(label.rect().size.x == doctest::Approx(100.0f));
        CHECK(label.textLayout().lineCount > 1);
        CHECK(label.minimumSize().y == doctest::Approx(label.textLayout().size.y));
    }

    TEST_CASE("in a Column has the height of its text wrapped at the width it is placed at, after one layout")
    {
        const auto& font = ControlTree::defaultFont();
        REQUIRE(font);
        const std::string text = "one two three four five";
        constexpr float fontSize = 16.0f;
        const TextLayout narrow = TextLayout::create(*font, { .text = text, .fontSize = fontSize, .box = { 100.0f, 0.0f }, .wrap = true });
        const TextLayout wide = TextLayout::create(*font, { .text = text, .fontSize = fontSize, .box = { 300.0f, 0.0f }, .wrap = true });
        REQUIRE(narrow.lineCount == 3);
        REQUIRE(wide.lineCount < narrow.lineCount);

        ControlTree tree{ ScaleSettings{ .mode = ScaleMode::Dpi } };
        auto& column = tree.root().emplaceChild<Column>();
        column.setAnchors(AnchorPreset::FullRect);
        auto& label = column.emplaceChild<Label>(text);
        label.setFontSize(fontSize);
        label.setWrap(true);
        auto& below = column.emplaceChild<Control>();
        below.setCustomMinimumSize({ 0.0f, 10.0f });

        tree.layout({ 100.0f, 600.0f });
        CHECK(label.minimumSize().y == doctest::Approx(narrow.size.y));
        CHECK(label.rect().size.y == doctest::Approx(narrow.size.y));
        CHECK(below.rect().position.y == doctest::Approx(narrow.size.y));

        // A resize to a wider target gives the new height in the same call
        tree.layout({ 300.0f, 600.0f });
        CHECK(label.minimumSize().y == doctest::Approx(wide.size.y));
        CHECK(label.rect().size.y == doctest::Approx(wide.size.y));
        CHECK(below.rect().position.y == doctest::Approx(wide.size.y));
    }
}
