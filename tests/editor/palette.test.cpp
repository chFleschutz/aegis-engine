#include <doctest/doctest.h>

import std;
import aegis.editor.core;

namespace
{
using aegis::editor::PaletteEntry;
using aegis::editor::PaletteKind;
using aegis::editor::paletteMatch;
using aegis::editor::PalettePick;
using aegis::editor::PaletteSource;
using aegis::editor::parsePaletteQuery;
using aegis::editor::rankPalette;

auto entry(PaletteKind kind, std::string text) -> PaletteEntry
{
    return { .pick = { .kind = kind, .key = text }, .text = text };
}

// The texts of the entries 'rankPalette' lists for 'query', in its order.
auto ranked(std::span<const PaletteEntry> entries, std::string_view query, std::span<const PalettePick> recent = {}, std::size_t limit = aegis::editor::paletteLimit)
    -> std::vector<std::string>
{
    std::vector<std::string> texts;
    for (const auto index : rankPalette(entries, query, recent, limit))
        texts.push_back(entries[index].text);
    return texts;
}

using Texts = std::vector<std::string>;
}

TEST_SUITE("editor::palette")
{
    TEST_CASE("parses the prefix off the query")
    {
        const auto commands = parsePaletteQuery(">save");
        CHECK(commands.source == PaletteSource::Commands);
        CHECK(commands.text == "save");
        CHECK(parsePaletteQuery("@ Cube").source == PaletteSource::Entities);
        CHECK(parsePaletteQuery("@ Cube").text == "Cube"); // The spaces after the prefix are not matched
        CHECK(parsePaletteQuery("#brick").source == PaletteSource::Assets);
        CHECK(parsePaletteQuery(":").source == PaletteSource::Scenes);
        CHECK(parsePaletteQuery(":").text.empty());
    }

    TEST_CASE("searches every source without a prefix")
    {
        const auto query = parsePaletteQuery("cube>");
        CHECK_FALSE(query.source);
        CHECK(query.text == "cube>"); // A prefix character later is matched like any other
        CHECK(query.includes(PaletteKind::Entity));
        CHECK(query.includes(PaletteKind::Scene));
        CHECK_FALSE(parsePaletteQuery("").source);
    }

    TEST_CASE("lists panels with the actions")
    {
        const auto query = parsePaletteQuery(">");
        CHECK(query.includes(PaletteKind::Action));
        CHECK(query.includes(PaletteKind::Panel));
        CHECK_FALSE(query.includes(PaletteKind::Entity));
        CHECK_FALSE(query.includes(PaletteKind::Asset));
        CHECK_FALSE(query.includes(PaletteKind::Scene));
    }

    TEST_CASE("matches a subsequence ignoring case")
    {
        CHECK(paletteMatch("sv", "Save"));
        CHECK(paletteMatch("SAVE", "save as"));
        CHECK(paletteMatch("fvp", "Full Viewport"));
        CHECK_FALSE(paletteMatch("evas", "Save"));
        CHECK_FALSE(paletteMatch("saves", "Save"));
        CHECK_FALSE(paletteMatch("x", ""));
        CHECK(paletteMatch("", "anything") == 0);
    }

    TEST_CASE("scores word starts above characters inside a word")
    {
        CHECK(*paletteMatch("b", "a b") > *paletteMatch("b", "ab"));
        CHECK(*paletteMatch("b", "a_b") > *paletteMatch("b", "ab"));
        CHECK(*paletteMatch("b", "a/b") > *paletteMatch("b", "ab"));
        CHECK(*paletteMatch("b", "aB") > *paletteMatch("b", "ab")); // camelCase
        CHECK(*paletteMatch("fv", "Full Viewport") > *paletteMatch("fv", "Fold Overview"));
    }

    TEST_CASE("scores contiguous runs above scattered characters")
    {
        CHECK(*paletteMatch("ab", "xaby") > *paletteMatch("ab", "xaxb"));
        CHECK(*paletteMatch("sa", "Save As") > *paletteMatch("sa", "Visa"));
        // Of two alignments the better one counts: the run at the end, not the first 'a'
        CHECK(*paletteMatch("ab", "axxxab") == *paletteMatch("ab", "xxxxab"));
    }

    TEST_CASE("scores shorter gaps higher")
    {
        CHECK(*paletteMatch("ac", "abc") > *paletteMatch("ac", "abbbc"));
    }

    TEST_CASE("ranks the best match first")
    {
        const std::vector entries{ entry(PaletteKind::Action, "Visa"), entry(PaletteKind::Action, "Save As"), entry(PaletteKind::Action, "Open") };
        CHECK(ranked(entries, "sa") == Texts{ "Save As", "Visa" });
    }

    TEST_CASE("breaks ties by recent use, then by the shorter name")
    {
        const std::vector entries{
            entry(PaletteKind::Entity, "Cube Large"),
            entry(PaletteKind::Entity, "Cube"),
            entry(PaletteKind::Entity, "Cube Small"),
        };
        CHECK(ranked(entries, "cube") == Texts{ "Cube", "Cube Large", "Cube Small" });
        const std::vector recent{ entries[2].pick, entries[0].pick };
        CHECK(ranked(entries, "cube", recent) == Texts{ "Cube Small", "Cube Large", "Cube" });
    }

    TEST_CASE("keeps to the source the prefix names")
    {
        const std::vector entries{
            entry(PaletteKind::Action, "Save"),
            entry(PaletteKind::Panel, "Statistics"),
            entry(PaletteKind::Entity, "Sun"),
            entry(PaletteKind::Asset, "scenes/sponza.scene"),
            entry(PaletteKind::Scene, "scenes/simple.scene"),
        };
        CHECK(ranked(entries, ">s") == Texts{ "Save", "Statistics" });
        CHECK(ranked(entries, "@s") == Texts{ "Sun" });
        CHECK(ranked(entries, "#s") == Texts{ "scenes/sponza.scene" });
        CHECK(ranked(entries, ":s") == Texts{ "scenes/simple.scene" });
        CHECK(ranked(entries, "s").size() == entries.size());
    }

    TEST_CASE("lists every entry of the source for a prefix alone")
    {
        const std::vector entries{
            entry(PaletteKind::Scene, "scenes/sponza.scene"),
            entry(PaletteKind::Action, "Open..."),
            entry(PaletteKind::Scene, "scenes/a.scene"),
        };
        CHECK(ranked(entries, ":") == Texts{ "scenes/a.scene", "scenes/sponza.scene" });
        const std::vector recent{ entries[0].pick };
        CHECK(ranked(entries, ": ", recent) == Texts{ "scenes/sponza.scene", "scenes/a.scene" });
    }

    TEST_CASE("lists the recent picks that resolve for the empty query")
    {
        const std::vector entries{ entry(PaletteKind::Action, "Save"), entry(PaletteKind::Entity, "Sun"), entry(PaletteKind::Panel, "Renderer") };
        const std::vector<PalettePick> recent{
            { .kind = PaletteKind::Entity, .key = "Sun" },
            { .kind = PaletteKind::Entity, .key = "Of another scene" },
            { .kind = PaletteKind::Panel, .key = "Save" }, // Another kind with the same key does not resolve
            { .kind = PaletteKind::Action, .key = "Save" },
        };
        CHECK(ranked(entries, "", recent) == Texts{ "Sun", "Save" });
        CHECK(ranked(entries, "").empty());
    }

    TEST_CASE("returns at most the limit")
    {
        std::vector<PaletteEntry> entries;
        for (int i = 0; i < 80; ++i)
            entries.push_back(entry(PaletteKind::Entity, std::format("Cube {}", i)));
        CHECK(rankPalette(entries, "cube", {}).size() == aegis::editor::paletteLimit);
        CHECK(ranked(entries, "cube", {}, 3) == Texts{ "Cube 0", "Cube 1", "Cube 2" });
        CHECK(ranked(entries, "@", {}, 2).size() == 2);
    }
}
