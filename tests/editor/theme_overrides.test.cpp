#include <doctest/doctest.h>

import std;
import aegis.assets.data;
import aegis.editor.core;
import aegis.math;
import aegis.reflect;
import aegis.serialize;
import aegis.ui;
import aegis.world;

namespace
{
using aegis::editor::addableThemeOverrides;
using aegis::editor::applyEdits;
using aegis::editor::ControlThemeEdit;
using aegis::editor::editControlTheme;
using aegis::editor::EditedUiDocuments;
using aegis::editor::EditSide;
using aegis::editor::editTitle;
using aegis::editor::EditWorld;
using aegis::editor::ErrorCode;
using aegis::editor::ThemeOverride;
using aegis::editor::ThemeOverrideKind;
using aegis::editor::UndoStack;
using aegis::math::Float4;
using aegis::reflect::TypeRegistry;
using aegis::reflect::Value;
using aegis::ui::ControlId;
using aegis::ui::ControlState;
using aegis::ui::FlatStyleBox;
using aegis::ui::StyleBox;
using aegis::ui::TextureStyleBox;
using aegis::ui::ThemeStates;

constexpr std::uint64_t pause{ 0x2c7e91d04b6a3f15 };
constexpr ControlId score{ 3 };
constexpr ControlId resume{ 4 };

constexpr std::string_view pauseText = R"({
  "type": "UiDocument",
  "id": "2c7e91d04b6a3f15",
  "version": 1,
  "types": { "Button": 1, "Control": 1, "Label": 1 },
  "root": {
    "id": "0000000000000001",
    "name": "Root",
    "type": "Control",
    "children": [
      {
        "id": "0000000000000002",
        "name": "Menu",
        "type": "Control",
        "children": [
          { "id": "0000000000000003", "name": "Score", "type": "Label", "fields": { "text": "0" } },
          { "id": "0000000000000004", "name": "Resume", "type": "Button", "fields": { "text": "Resume" } }
        ]
      }
    ]
  }
})";

constexpr Float4 yellow{ 1.0f, 0.8f, 0.0f, 1.0f };
constexpr Float4 red{ 1.0f, 0.0f, 0.0f, 1.0f };

auto controlTypes() -> TypeRegistry
{
    TypeRegistry types;
    REQUIRE(aegis::ui::registerControls(types).has_value());
    return types;
}

auto parse(std::string_view text, const TypeRegistry& types) -> aegis::serialize::UiDocument
{
    auto document = aegis::serialize::parseUiDocument(text, types);
    REQUIRE(document.has_value());
    return std::move(*document);
}

auto fontColor(Float4 color) -> ThemeStates
{
    ThemeStates states;
    states[ControlState::Normal].colors["fontColor"] = color;
    return states;
}

// The editor's documents and history around one open pause.ui
struct Fixture
{
    aegis::world::World world;
    TypeRegistry types{ controlTypes() };
    EditedUiDocuments documents;
    EditWorld edits{ .types = types, .registry = world.registry(), .uiDocuments = &documents };
    UndoStack history;

    Fixture() { REQUIRE(documents.open(pause, "ui/pause.ui", parse(pauseText, types), types).has_value()); }

    auto control(ControlId id) -> aegis::ui::Control&
    {
        auto* found = documents.find(pause)->tree().find(id);
        REQUIRE(found);
        return *found;
    }
    void undo() { REQUIRE(applyEdits(edits, history.undo(), EditSide::Old).empty()); }
    void redo() { REQUIRE(applyEdits(edits, history.redo(), EditSide::New).empty()); }
};

auto names(std::span<const ThemeOverride> overrides, ThemeOverrideKind kind) -> std::vector<std::string>
{
    std::vector<std::string> found;
    for (const auto& each : overrides)
    {
        if (each.kind == kind)
            found.push_back(each.name);
    }
    return found;
}

auto has(std::span<const ThemeOverride> overrides, ThemeOverrideKind kind) -> bool
{
    return std::ranges::contains(overrides, kind, &ThemeOverride::kind);
}
}

TEST_SUITE("editor::ControlThemeEdit")
{
    TEST_CASE("a theme override edit applies, undoes and redoes")
    {
        Fixture f;
        REQUIRE(editControlTheme(f.edits, f.history, pause, score, fontColor(yellow)).has_value());
        CHECK(f.control(score).themeOverrides() == fontColor(yellow));
        CHECK(f.documents.find(pause)->dirty(f.types));
        CHECK(aegis::editor::entryTitle(f.history.nextUndo(), f.history.nextUndoTitle(), f.world.registry()) == "Edit 'Score' Theme Overrides");

        f.undo();
        CHECK(f.control(score).themeOverrides().empty());
        CHECK_FALSE(f.documents.find(pause)->dirty(f.types));
        f.redo();
        CHECK(f.control(score).themeOverrides() == fontColor(yellow));
    }

    TEST_CASE("a drag's continuous theme edits merge into one entry")
    {
        Fixture f;
        REQUIRE(editControlTheme(f.edits, f.history, pause, score, fontColor(red), true).has_value());
        REQUIRE(editControlTheme(f.edits, f.history, pause, score, fontColor(Float4{ 1.0f, 0.5f, 0.0f, 1.0f }), true).has_value());
        REQUIRE(editControlTheme(f.edits, f.history, pause, score, fontColor(yellow), true).has_value());
        f.history.seal();

        const auto entry = f.history.nextUndo();
        REQUIRE(entry.size() == 1);
        const auto& merged = std::get<ControlThemeEdit>(entry.front());
        CHECK(merged.oldOverrides.empty());
        CHECK(merged.newOverrides == fontColor(yellow));

        f.undo();
        CHECK(f.control(score).themeOverrides().empty());
        CHECK_FALSE(f.history.canUndo());
    }

    TEST_CASE("another control's theme edit is its own entry, and one that changes nothing is not recorded")
    {
        Fixture f;
        REQUIRE(editControlTheme(f.edits, f.history, pause, score, fontColor(red), true).has_value());
        REQUIRE(editControlTheme(f.edits, f.history, pause, resume, fontColor(red), true).has_value());
        f.history.seal();
        CHECK(f.history.nextUndo().size() == 1);
        f.undo();
        CHECK(f.history.canUndo());
        f.undo();
        CHECK_FALSE(f.history.canUndo());

        REQUIRE(editControlTheme(f.edits, f.history, pause, score, ThemeStates{}).has_value());
        CHECK_FALSE(f.history.canUndo());
    }

    TEST_CASE("refuses a document that is not open and a missing control")
    {
        Fixture f;
        CHECK(editControlTheme(f.edits, f.history, 0x1234, score, fontColor(red)).error().code == ErrorCode::MissingDocument);
        CHECK(editControlTheme(f.edits, f.history, pause, ControlId{ 77 }, fontColor(red)).error().code == ErrorCode::MissingControl);
        CHECK_FALSE(f.history.canUndo());
    }

    TEST_CASE("titles and describes the edit by the control's name")
    {
        const ControlThemeEdit edit{ .document = pause, .file = "pause.ui", .control = score, .name = "Score", .newOverrides = fontColor(red) };
        aegis::world::World world;
        CHECK(editTitle(edit, world.registry()) == "Edit 'Score' Theme Overrides");
        CHECK(aegis::editor::describe(aegis::editor::Edit{ edit }) == "the edit of the theme overrides of 'Score' in 'pause.ui'");
    }

    TEST_CASE("a saved override reads back as the control's overrides")
    {
        Fixture f;
        auto overrides = aegis::editor::withThemeOverride(f.control(resume), nullptr, ControlState::Normal, { .kind = ThemeOverrideKind::StyleBox, .name = "normal" });
        std::get<FlatStyleBox>(overrides[ControlState::Normal].styleBoxes.at("normal")).fillColor = red;
        overrides[ControlState::Hover].colors["fontColor"] = yellow;
        REQUIRE(editControlTheme(f.edits, f.history, pause, resume, overrides).has_value());

        const auto text = f.documents.find(pause)->text(f.types);
        REQUIRE(text.has_value());
        CHECK(text->contains("\"themeOverrides\""));
        const auto reread = parse(*text, f.types);
        const auto& menu = reread.root.children.front();
        CHECK(menu.children.back().themeOverrides == overrides);
    }
}

TEST_SUITE("editor::theme overrides")
{
    TEST_CASE("the Add menu offers a Label's names from the default theme, then the font and its size")
    {
        Fixture f;
        const auto addable = addableThemeOverrides(f.control(score), nullptr, ControlState::Normal);
        CHECK(names(addable, ThemeOverrideKind::Color) == std::vector<std::string>{ "fontColor", "fontOutlineColor" });
        CHECK(names(addable, ThemeOverrideKind::Constant) == std::vector<std::string>{ "outlineSize" });
        CHECK(names(addable, ThemeOverrideKind::StyleBox).empty());
        CHECK(has(addable, ThemeOverrideKind::Font));
        CHECK(has(addable, ThemeOverrideKind::FontSize));
        CHECK(addable.size() == 5);
    }

    TEST_CASE("the Add menu offers a Button's style boxes too, by name")
    {
        Fixture f;
        const auto addable = addableThemeOverrides(f.control(resume), nullptr, ControlState::Hover);
        CHECK(names(addable, ThemeOverrideKind::Color) == std::vector<std::string>{ "fontColor", "fontOutlineColor" });
        CHECK(names(addable, ThemeOverrideKind::Constant) == std::vector<std::string>{ "outlineSize" });
        CHECK(names(addable, ThemeOverrideKind::StyleBox) == std::vector<std::string>{ "disabled", "focus", "hover", "normal", "pressed" });
        CHECK(has(addable, ThemeOverrideKind::Font));
        CHECK(has(addable, ThemeOverrideKind::FontSize));
    }

    TEST_CASE("the Add menu leaves out what the state sets, and adds the names of the nearest ready theme")
    {
        Fixture f;
        auto& label = f.control(score);
        label.themeOverrides()[ControlState::Normal].colors["fontColor"] = red;
        label.themeOverrides()[ControlState::Normal].fontSize = 20.0f;

        aegis::ui::Theme own;
        own.entries["Label"].properties[ControlState::Pressed].colors["shadowColor"] = red;
        own.entries["Button"].properties[ControlState::Normal].constants["ignored"] = 1.0f;
        const auto normal = addableThemeOverrides(label, &own, ControlState::Normal);
        CHECK(names(normal, ThemeOverrideKind::Color) == std::vector<std::string>{ "fontOutlineColor", "shadowColor" });
        CHECK(names(normal, ThemeOverrideKind::Constant) == std::vector<std::string>{ "outlineSize" });
        CHECK(has(normal, ThemeOverrideKind::Font));
        CHECK_FALSE(has(normal, ThemeOverrideKind::FontSize));

        // Another state sets none of them yet
        const auto hover = addableThemeOverrides(label, &own, ControlState::Hover);
        CHECK(names(hover, ThemeOverrideKind::Color) == std::vector<std::string>{ "fontColor", "fontOutlineColor", "shadowColor" });
        CHECK(has(hover, ThemeOverrideKind::FontSize));
    }

    TEST_CASE("the nearest ready theme is the control's own or its nearest ancestor's that is loaded")
    {
        Fixture f;
        const aegis::assets::AssetId menuTheme{ 0x51 };
        const aegis::assets::AssetId rootTheme{ 0x52 };
        f.control(ControlId{ 2 }).setTheme(aegis::assets::AssetRef<aegis::ui::Theme>{ menuTheme });
        f.control(ControlId{ 1 }).setTheme(aegis::assets::AssetRef<aegis::ui::Theme>{ rootTheme });
        const aegis::ui::Theme loaded;
        const auto onlyRoot = [&](const aegis::assets::AssetRef<aegis::ui::Theme>& theme) { return theme.id() == rootTheme ? &loaded : nullptr; };
        CHECK(aegis::editor::nearestReadyTheme(f.control(score), onlyRoot) == &loaded);
        const auto none = [](const aegis::assets::AssetRef<aegis::ui::Theme>&) -> const aegis::ui::Theme* { return nullptr; };
        CHECK(aegis::editor::nearestReadyTheme(f.control(score), none) == nullptr);
    }

    TEST_CASE("a new override starts at what the control gets, and removing it takes it out")
    {
        Fixture f;
        const ThemeOverride color{ .kind = ThemeOverrideKind::Color, .name = "fontColor" };
        const auto& defaults = aegis::ui::ControlTree::defaultTheme().find("Label")->properties;

        // Disabled has its own font color in the default theme; Hover takes the normal one's
        auto added = aegis::editor::withThemeOverride(f.control(score), nullptr, ControlState::Disabled, color);
        CHECK(added[ControlState::Disabled].colors.at("fontColor") == defaults[ControlState::Disabled].colors.at("fontColor"));
        added = aegis::editor::withThemeOverride(f.control(score), nullptr, ControlState::Hover, color);
        CHECK(added[ControlState::Hover].colors.at("fontColor") == defaults[ControlState::Normal].colors.at("fontColor"));

        // The control's own normal override comes first
        f.control(score).themeOverrides() = fontColor(yellow);
        added = aegis::editor::withThemeOverride(f.control(score), nullptr, ControlState::Hover, color);
        CHECK(added[ControlState::Hover].colors.at("fontColor") == yellow);

        const auto size = aegis::editor::withThemeOverride(f.control(score), nullptr, ControlState::Normal, { .kind = ThemeOverrideKind::FontSize });
        CHECK(size[ControlState::Normal].fontSize == defaults[ControlState::Normal].fontSize);

        // A name no theme has starts at a default
        const auto shadow = aegis::editor::withThemeOverride(f.control(score), nullptr, ControlState::Normal, { .kind = ThemeOverrideKind::StyleBox, .name = "shadow" });
        CHECK(shadow[ControlState::Normal].styleBoxes.at("shadow") == StyleBox{ FlatStyleBox{} });

        const auto removed = aegis::editor::withoutThemeOverride(added, ControlState::Hover, color);
        CHECK(removed == fontColor(yellow));
    }

    TEST_CASE("lists the set overrides by kind and reads and writes their values")
    {
        aegis::ui::ThemeProperties properties;
        properties.styleBoxes["normal"] = FlatStyleBox{};
        properties.fontSize = 24.0f;
        properties.colors["fontColor"] = red;
        properties.constants["outlineSize"] = 2.0f;
        const auto set = aegis::editor::setThemeOverrides(properties);
        REQUIRE(set.size() == 4);
        CHECK(set[0] == ThemeOverride{ .kind = ThemeOverrideKind::Color, .name = "fontColor" });
        CHECK(set[1] == ThemeOverride{ .kind = ThemeOverrideKind::Constant, .name = "outlineSize" });
        CHECK(set[2] == ThemeOverride{ .kind = ThemeOverrideKind::FontSize });
        CHECK(set[3] == ThemeOverride{ .kind = ThemeOverrideKind::StyleBox, .name = "normal" });

        CHECK(aegis::editor::themeOverrideValue(properties, set[0]) == Value{ red });
        CHECK(aegis::editor::setThemeOverrideValue(properties, set[2], Value{ 30.0f }));
        CHECK(properties.fontSize == 30.0f);
        CHECK_FALSE(aegis::editor::setThemeOverrideValue(properties, set[0], Value{ 1.0f }));
        CHECK(properties.colors.at("fontColor") == red);
        CHECK(aegis::editor::setThemeOverrideValue(properties, { .kind = ThemeOverrideKind::Font }, Value{ std::uint64_t{ 0x77 } }));
        CHECK(properties.font->id().value == 0x77);

        const auto* field = aegis::editor::themeValueField(ThemeOverrideKind::Font);
        REQUIRE(field);
        CHECK(field->assetType == "Font");
        CHECK(aegis::editor::themeValueField(ThemeOverrideKind::Color)->meta.widget == aegis::reflect::FieldWidget::Color);
        CHECK(aegis::editor::themeOverrideLabel(set[0]) == "Font Color");
        CHECK(aegis::editor::themeOverrideLabel(set[2]) == "Font Size");
    }

    TEST_CASE("a style box's fields write a copy, and a change of kind keeps its content margins")
    {
        const auto& flat = aegis::editor::flatStyleBoxType();
        FlatStyleBox box;
        const auto* corner = flat.findField("cornerTopLeft");
        REQUIRE(corner);
        REQUIRE(corner->setter(&box, Value{ 6.0f }).has_value());
        CHECK(box.cornerRadius.topLeft == 6.0f);
        REQUIRE(flat.findField("contentMarginBottom")->setter(&box, Value{ 3.0f }).has_value());
        CHECK(flat.findField("fillColor")->getter(&box) == Value{ box.fillColor });

        const auto textured = aegis::editor::withStyleBoxKind(box, true);
        REQUIRE(std::holds_alternative<TextureStyleBox>(textured));
        CHECK(std::get<TextureStyleBox>(textured).contentMargins.bottom == 3.0f);
        CHECK(aegis::editor::withStyleBoxKind(textured, true) == textured);
        CHECK(aegis::editor::textureStyleBoxType().findField("texture")->assetType == "Texture");
    }
}
