#include <doctest/doctest.h>

import std;
import aegis.assets.data;
import aegis.math;
import aegis.ui;

namespace
{
using namespace aegis;
using namespace aegis::ui;

constexpr math::Float4 red{ 1.0f, 0.0f, 0.0f, 1.0f };
constexpr math::Float4 green{ 0.0f, 1.0f, 0.0f, 1.0f };
constexpr math::Float4 blue{ 0.0f, 0.0f, 1.0f, 1.0f };
constexpr math::Float4 white{ 1.0f, 1.0f, 1.0f, 1.0f };
constexpr math::Float4 yellow{ 1.0f, 1.0f, 0.0f, 1.0f };

auto ready(Theme theme) -> assets::AssetRef<Theme>
{
    static std::uint64_t next = 1;
    return assets::AssetRef<Theme>::ready(assets::AssetId{ next++ }, std::make_shared<Theme>(std::move(theme)));
}

auto normal(ThemeEntry& entry) -> ThemeProperties&
{
    return entry.properties[ControlState::Normal];
}

// A theme with a Label entry, the variation "Title" that falls back to the variation "Heading", which falls back to
// the control's own type
auto customTheme() -> Theme
{
    Theme theme;
    ThemeEntry& label = theme.entries["Label"];
    normal(label).colors["fontColor"] = red;
    normal(label).constants["fromType"] = 1.0f;
    label.properties[ControlState::Hover].colors["fontColor"] = yellow;

    ThemeEntry& title = theme.entries["Title"];
    title.base = "Heading";
    normal(title).colors["fontColor"] = green;

    ThemeEntry& heading = theme.entries["Heading"];
    normal(heading).colors["fontColor"] = blue;
    normal(heading).constants["fromBase"] = 2.0f;
    return theme;
}

// A Label below a parent with the custom theme, below a root
struct Fixture
{
    ControlTree tree;
    Control& parent;
    Label& label;

    Fixture() :
        parent{ tree.root().emplaceChild<Control>() },
        label{ parent.emplaceChild<Label>("text") }
    {
        parent.setTheme(ready(customTheme()));
    }
};
}

TEST_SUITE("ui::Theme lookup")
{
    TEST_CASE("takes the control's own override first")
    {
        Fixture f;
        f.label.setThemeVariation("Title");
        f.label.themeOverrides()[ControlState::Normal].colors["fontColor"] = white;
        CHECK(f.label.themeColor("fontColor") == white);
    }

    TEST_CASE("takes the theme variation before its base and the control type")
    {
        Fixture f;
        f.label.setThemeVariation("Title");
        CHECK(f.label.themeColor("fontColor") == green);
        // Title has no "fromBase": its base Heading has
        CHECK(f.label.themeConstant("fromBase") == 2.0f);
        // Neither variation has "fromType": Heading has no base, so the control type's entry follows
        CHECK(f.label.themeConstant("fromType") == 1.0f);
    }

    TEST_CASE("takes the control type when no variation is picked or the theme lacks it")
    {
        Fixture f;
        CHECK(f.label.themeColor("fontColor") == red);
        CHECK_FALSE(f.label.themeConstant("fromBase"));
        f.label.setThemeVariation("Missing");
        CHECK(f.label.themeColor("fontColor") == red);
    }

    TEST_CASE("takes the nearest theme of the control or its ancestors, then the default theme")
    {
        Fixture f;
        Theme outer;
        normal(outer.entries["Label"]).constants["outerOnly"] = 3.0f;
        normal(outer.entries["Label"]).colors["fontColor"] = white;
        f.tree.root().setTheme(ready(std::move(outer)));

        // The parent's theme is nearer than the root's
        CHECK(f.label.themeColor("fontColor") == red);
        // Only the nearest theme is asked, then the default theme
        CHECK_FALSE(f.label.themeConstant("outerOnly"));
        const auto& defaults = ControlTree::defaultTheme().find("Label")->properties[ControlState::Normal];
        CHECK(f.label.themeColor("fontOutlineColor") == defaults.colors.at("fontOutlineColor"));

        // The control's own theme is nearer still
        Theme own;
        normal(own.entries["Label"]).colors["fontColor"] = blue;
        f.label.setTheme(ready(std::move(own)));
        CHECK(f.label.themeColor("fontColor") == blue);
    }

    TEST_CASE("passes over a theme that is not ready yet")
    {
        Fixture f;
        f.label.setTheme(assets::AssetRef<Theme>{ assets::AssetId{ 99 } });
        CHECK(f.label.themeColor("fontColor") == red);
    }

    TEST_CASE("asks each entry for the state, then for its normal state, before the next")
    {
        Fixture f;
        CHECK(f.label.themeColor("fontColor", ControlState::Hover) == yellow);
        CHECK(f.label.themeColor("fontColor", ControlState::Pressed) == red);
        // The default theme has a Disabled font color, but the custom theme's normal one comes first
        REQUIRE(ControlTree::defaultTheme().find("Label")->properties[ControlState::Disabled].colors.contains("fontColor"));
        CHECK(f.label.themeColor("fontColor", ControlState::Disabled) == red);

        // An override in the normal state wins over a theme's hover state
        f.label.themeOverrides()[ControlState::Normal].colors["fontColor"] = white;
        CHECK(f.label.themeColor("fontColor", ControlState::Hover) == white);
    }

    TEST_CASE("gives none for a property no theme has")
    {
        Fixture f;
        CHECK_FALSE(f.label.themeColor("missing"));
        CHECK_FALSE(f.label.themeConstant("missing"));
        CHECK(f.label.themeStyleBox("missing") == nullptr);
    }

    TEST_CASE("ends a chain of bases that loops in a theme made in code")
    {
        ControlTree tree;
        Theme theme;
        theme.entries["A"].base = "B";
        theme.entries["B"].base = "A";
        normal(theme.entries["Label"]).constants["value"] = 4.0f;
        auto& label = tree.root().emplaceChild<Label>();
        label.setTheme(ready(std::move(theme)));
        label.setThemeVariation("A");
        CHECK(label.themeConstant("value") == 4.0f);
    }

    TEST_CASE("falls back to the default theme's font while a theme's font is not ready")
    {
        Fixture f;
        Theme theme;
        normal(theme.entries["Label"]).font = assets::AssetRef<Font>{ assets::AssetId{ 7 } };
        normal(theme.entries["Label"]).fontSize = 40.0f;
        f.label.setTheme(ready(std::move(theme)));

        CHECK(f.label.themeFontSize() == 40.0f);
        const assets::AssetRef<Font> font = f.label.themeFont();
        CHECK(font.get() == ControlTree::defaultFont().get());
        CHECK(font.get() != nullptr);
    }

    TEST_CASE("looks a named theme type up through the control's overrides, nearest theme and the default theme")
    {
        Fixture f;
        // A plain Control has no properties of its own type; by name it reads the Label entry of its nearest theme
        CHECK_FALSE(f.parent.themeColor("fontColor"));
        CHECK(f.parent.themeColor("fontColor", ControlState::Normal, "Label") == red);
        CHECK(f.parent.themeColor("fontColor", ControlState::Hover, "Label") == yellow);
        CHECK(f.parent.themeConstant("fromType", ControlState::Normal, "Label") == 1.0f);

        // What that theme's entry lacks comes from the same entry of the default theme
        const auto& defaults = ControlTree::defaultTheme().find("Label")->properties[ControlState::Normal];
        CHECK(f.parent.themeColor("fontOutlineColor", ControlState::Normal, "Label") == defaults.colors.at("fontOutlineColor"));
        CHECK(f.parent.themeFontSize(ControlState::Normal, "Label") == defaults.fontSize);
        CHECK(f.parent.themeFont(ControlState::Normal, "Label").get() == ControlTree::defaultFont().get());
        const StyleBox* panel = f.parent.themeStyleBox("panel", ControlState::Normal, "Box");
        REQUIRE(panel != nullptr);
        CHECK(*panel == ControlTree::defaultTheme().find("Box")->properties[ControlState::Normal].styleBoxes.at("panel"));

        // Only the named entry is asked: not the control's theme variation, its own type or the entry's base
        f.label.setThemeVariation("Title");
        CHECK(f.label.themeColor("fontColor") == green);
        CHECK(f.label.themeColor("fontColor", ControlState::Normal, "Label") == red);
        CHECK(f.label.themeColor("fontColor", ControlState::Normal, "Heading") == blue);
        CHECK_FALSE(f.label.themeConstant("fromBase", ControlState::Normal, "Title"));
        CHECK_FALSE(f.label.themeColor("fontColor", ControlState::Normal, "NoSuchType"));

        // The control's own overrides come first, whatever the type
        f.parent.themeOverrides()[ControlState::Normal].colors["fontColor"] = white;
        CHECK(f.parent.themeColor("fontColor", ControlState::Normal, "Label") == white);
    }

    TEST_CASE("finds style boxes and their content margins")
    {
        ControlTree tree;
        auto& control = tree.root().emplaceChild<Control>();
        control.themeOverrides()[ControlState::Normal].styleBoxes["panel"] = TextureStyleBox{ .contentMargins = { 1.0f, 2.0f, 3.0f, 4.0f } };
        const StyleBox* box = control.themeStyleBox("panel");
        REQUIRE(box != nullptr);
        CHECK(std::holds_alternative<TextureStyleBox>(*box));
        CHECK(contentMargins(*box) == Sides{ 1.0f, 2.0f, 3.0f, 4.0f });
    }
}

TEST_SUITE("ui::Theme default")
{
    TEST_CASE("uses Inter and gives text a color, an outline and a size")
    {
        const Theme& theme = ControlTree::defaultTheme();
        const ThemeEntry* label = theme.find("Label");
        REQUIRE(label != nullptr);
        const ThemeProperties& props = label->properties[ControlState::Normal];
        REQUIRE(props.font.has_value());
        CHECK(props.font->get() == ControlTree::defaultFont().get());
        CHECK(props.fontSize == 16.0f);
        CHECK(props.colors.contains("fontColor"));
        CHECK(props.colors.contains("fontOutlineColor"));
        CHECK(theme.find("Box")->properties[ControlState::Normal].styleBoxes.contains("panel"));
    }

    TEST_CASE("the host's font is the default theme's until it is taken back")
    {
        // The tests' host font (default_font.cpp), as the engine gives its asset of Inter
        const auto given = ControlTree::defaultFontAsset();
        REQUIRE(given);
        const auto content = given.shared();
        ControlTree::setDefaultFont(aegis::assets::AssetRef<Font>::ready(aegis::assets::AssetId{ 7 }, content));
        CHECK(ControlTree::defaultFontAsset().id() == aegis::assets::AssetId{ 7 });
        const auto& label = ControlTree::defaultTheme().find("Label")->properties[ControlState::Normal];
        REQUIRE(label.font.has_value());
        CHECK(label.font->id() == aegis::assets::AssetId{ 7 });

        // A host font that is not ready leaves the default theme without one
        ControlTree::setDefaultFont(aegis::assets::AssetRef<Font>{ aegis::assets::AssetId{ 8 } });
        CHECK_FALSE(ControlTree::defaultFont());

        ControlTree::setDefaultFont({});
        CHECK_FALSE(ControlTree::defaultFont());
        CHECK_FALSE(ControlTree::defaultTheme().find("Label")->properties[ControlState::Normal].font->id().valid());

        ControlTree::setDefaultFont(given);
        CHECK(ControlTree::defaultFont().get() == content.get());
    }
}
