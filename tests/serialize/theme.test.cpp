#include <doctest/doctest.h>

import std;
import aegis.assets.data;
import aegis.math;
import aegis.serialize;
import aegis.ui;

namespace
{
using namespace aegis;
using aegis::serialize::ErrorCode;
using aegis::serialize::parseTheme;
using aegis::serialize::ThemeFile;
using aegis::serialize::writeTheme;

// A theme file in the writer's layout, with every kind of property
constexpr std::string_view fullTheme = R"({
  "type": "Theme",
  "id": "3c5e7a9b1d2f4608",
  "version": 1,
  "types": {
    "Box": {
      "normal": {
        "styleBoxes": {
          "frame": {
            "kind": "texture",
            "texture": "08e3f5b6a1c47d29",
            "sliceMargins": [4, 4, 4, 4],
            "tint": [1, 1, 1, 0.5],
            "contentMargins": [6, 6, 6, 6]
          },
          "panel": {
            "kind": "flat",
            "fillColor": [0.1, 0.1, 0.1, 0.8],
            "cornerRadius": [4, 4, 0, 0],
            "borderWidth": 1,
            "borderColor": [1, 1, 1, 0.25],
            "shadowColor": [0, 0, 0, 0.5],
            "shadowSize": 6,
            "shadowOffset": [0, 2],
            "contentMargins": [8, 8, 8, 8]
          }
        }
      }
    },
    "Label": {
      "normal": {
        "colors": {
          "fontColor": [0.9, 0.9, 0.9, 1],
          "fontOutlineColor": [0, 0, 0, 0.75]
        },
        "constants": {
          "outlineSize": 1.5
        },
        "font": "5b0e17d2c94af3a1",
        "fontSize": 18
      },
      "hover": {
        "colors": {
          "fontColor": [1, 1, 1, 1]
        }
      },
      "disabled": {
        "colors": {
          "fontColor": [0.3, 0.3, 0.3, 1]
        }
      }
    },
    "TitleLabel": {
      "base": "Label",
      "normal": {
        "fontSize": 32
      }
    }
  }
}
)";

// A theme file whose "types" (from line 5) are `types`
auto themeText(std::string_view types) -> std::string
{
    return std::format(R"({{
  "type": "Theme",
  "id": "00000000000000aa",
  "version": 1,
  "types": {{
{}
  }}
}}
)",
        types);
}

auto parse(std::string_view text) -> std::expected<ThemeFile, aegis::serialize::Error>
{
    auto theme = parseTheme(text);
    if (!theme)
        MESSAGE(aegis::serialize::describe(theme.error()));
    return theme;
}
}

TEST_SUITE("serialize::theme")
{
    TEST_CASE("round-trips a theme file to identical bytes")
    {
        auto file = parse(fullTheme);
        REQUIRE(file.has_value());
        CHECK(writeTheme(*file).value() == fullTheme);
    }

    TEST_CASE("reads every kind of property")
    {
        auto file = parse(fullTheme);
        REQUIRE(file.has_value());
        CHECK(file->id == 0x3c5e7a9b1d2f4608);
        const ui::Theme& theme = file->theme;

        const ui::ThemeEntry* label = theme.find("Label");
        REQUIRE(label != nullptr);
        CHECK(label->base.empty());
        const ui::ThemeProperties& normal = label->properties[ui::ControlState::Normal];
        CHECK(normal.colors.at("fontColor") == math::Float4{ 0.9f, 0.9f, 0.9f, 1.0f });
        CHECK(normal.constants.at("outlineSize") == 1.5f);
        REQUIRE(normal.font.has_value());
        CHECK(normal.font->id() == assets::AssetId{ 0x5b0e17d2c94af3a1 });
        CHECK(normal.fontSize == 18.0f);
        CHECK(label->properties[ui::ControlState::Hover].colors.at("fontColor") == math::Float4{ 1.0f, 1.0f, 1.0f, 1.0f });
        CHECK(label->properties[ui::ControlState::Pressed].empty());

        CHECK(theme.find("TitleLabel")->base == "Label");

        const auto& boxes = theme.find("Box")->properties[ui::ControlState::Normal].styleBoxes;
        const auto* panel = std::get_if<ui::FlatStyleBox>(&boxes.at("panel"));
        REQUIRE(panel != nullptr);
        CHECK(panel->cornerRadius == ui::Corners{ 4.0f, 4.0f, 0.0f, 0.0f });
        CHECK(panel->shadowOffset == math::Float2{ 0.0f, 2.0f });
        CHECK(panel->contentMargins == ui::Sides{ 8.0f, 8.0f, 8.0f, 8.0f });
        const auto* frame = std::get_if<ui::TextureStyleBox>(&boxes.at("frame"));
        REQUIRE(frame != nullptr);
        CHECK(frame->texture.id() == assets::AssetId{ 0x08e3f5b6a1c47d29 });
        CHECK(frame->tint == math::Float4{ 1.0f, 1.0f, 1.0f, 0.5f });
    }

    TEST_CASE("writes a theme made in code and reads it back as the same theme")
    {
        ThemeFile file{ .id = 0xaa, .theme = ui::makeDefaultTheme() };
        // The default theme's font is the engine's, with no asset ID: written as null and read back as none
        for (auto& [name, entry] : file.theme.entries)
            entry.properties[ui::ControlState::Normal].font.reset();
        auto read = parse(writeTheme(file).value());
        REQUIRE(read.has_value());
        CHECK(read->theme == file.theme);
        CHECK(writeTheme(*read).value() == writeTheme(file).value());
    }

    TEST_CASE("fills members a style box leaves out with their defaults")
    {
        auto file = parse(themeText(R"(    "Box": { "normal": { "styleBoxes": { "panel": { "kind": "flat", "borderWidth": 2 } } } })"));
        REQUIRE(file.has_value());
        const auto& box = std::get<ui::FlatStyleBox>(file->theme.find("Box")->properties[ui::ControlState::Normal].styleBoxes.at("panel"));
        CHECK(box == ui::FlatStyleBox{ .borderWidth = 2.0f });
    }
}

TEST_SUITE("serialize::theme errors")
{
    TEST_CASE("refuses a chain of bases that loops, at its line")
    {
        auto file = parseTheme(themeText(R"(    "A": { "base": "B" },
    "B": { "base": "C" },
    "C": { "base": "A" })"));
        REQUIRE_FALSE(file.has_value());
        CHECK(file.error().code == ErrorCode::Cycle);
        // C's base closes the loop
        CHECK(file.error().line == 8);

        auto self = parseTheme(themeText(R"(    "Label": {},
    "Loop": { "base": "Loop" })"));
        REQUIRE_FALSE(self.has_value());
        CHECK(self.error().code == ErrorCode::Cycle);
        CHECK(self.error().line == 7);
    }

    TEST_CASE("names the line of a base in the loop, not of an entry leading into it")
    {
        // A falls back into the loop B -> C -> B, which C's base (line 8) closes
        auto file = parseTheme(themeText(R"(    "A": { "base": "B" },
    "B": { "base": "C" },
    "C": { "base": "B" })"));
        REQUIRE_FALSE(file.has_value());
        CHECK(file.error().code == ErrorCode::Cycle);
        CHECK(file.error().line == 8);
    }

    TEST_CASE("accepts a base that names an entry the theme does not have")
    {
        CHECK(parse(themeText(R"(    "DangerButton": { "base": "Button" })")).has_value());
    }

    TEST_CASE("refuses an unknown state, property or style box member at its line")
    {
        auto state = parseTheme(themeText(R"(    "Label": { "hovered": {} })"));
        REQUIRE_FALSE(state.has_value());
        CHECK(state.error().code == ErrorCode::InvalidData);
        CHECK(state.error().line == 6);

        auto property = parseTheme(themeText(R"(    "Label": {
      "normal": { "colour": {} }
    })"));
        REQUIRE_FALSE(property.has_value());
        CHECK(property.error().line == 7);

        auto member = parseTheme(themeText(R"(    "Box": { "normal": { "styleBoxes": { "panel": { "kind": "texture", "fillColor": [0, 0, 0, 1] } } } })"));
        REQUIRE_FALSE(member.has_value());
        CHECK(member.error().code == ErrorCode::InvalidData);
    }

    TEST_CASE("refuses values of the wrong shape")
    {
        auto color = parseTheme(themeText(R"(    "Label": { "normal": { "colors": { "fontColor": [1, 1, 1] } } })"));
        REQUIRE_FALSE(color.has_value());
        CHECK(color.error().code == ErrorCode::InvalidValue);
        CHECK(color.error().line == 6);

        auto kind = parseTheme(themeText(R"(    "Box": { "normal": { "styleBoxes": { "panel": { "kind": "gradient" } } } })"));
        REQUIRE_FALSE(kind.has_value());
        CHECK(kind.error().code == ErrorCode::InvalidValue);

        auto font = parseTheme(themeText(R"(    "Label": { "normal": { "font": 5 } })"));
        REQUIRE_FALSE(font.has_value());
        CHECK(font.error().code == ErrorCode::InvalidValue);

        auto size = parseTheme(themeText(R"(    "Label": { "normal": { "fontSize": "big" } })"));
        REQUIRE_FALSE(size.has_value());
        CHECK(size.error().code == ErrorCode::InvalidValue);
    }

    TEST_CASE("refuses a file of another type")
    {
        auto file = parseTheme(R"({ "type": "Material", "id": "00000000000000aa", "version": 1 })");
        REQUIRE_FALSE(file.has_value());
        CHECK(file.error().code == ErrorCode::WrongType);
    }
}
