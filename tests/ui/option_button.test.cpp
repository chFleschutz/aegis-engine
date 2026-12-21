#include <doctest/doctest.h>

import std;
import aegis.assets.data;
import aegis.math;
import aegis.reflect;
import aegis.ui;

namespace
{
using namespace aegis;
using namespace aegis::ui;

constexpr ControlId buttonId{ 2 };
constexpr math::Float4 red{ 1.0f, 0.0f, 0.0f, 1.0f };

auto press(math::Float2 at) -> InputFrame
{
    return { .cursor = at, .primaryDown = true, .primaryPressed = true };
}

auto hold(math::Float2 at) -> InputFrame
{
    return { .cursor = at, .primaryDown = true };
}

auto release(math::Float2 at) -> InputFrame
{
    return { .cursor = at, .primaryReleased = true };
}

auto keys(InputKey pressed) -> InputFrame
{
    return { .keysPressed = pressed };
}

auto changed(std::int32_t index) -> ControlEvent
{
    return { .control = buttonId, .kind = ControlEventKind::ValueChanged, .value = static_cast<float>(index) };
}

auto ready(Theme theme) -> assets::AssetRef<Theme>
{
    static std::uint64_t next = 1;
    return assets::AssetRef<Theme>::ready(assets::AssetId{ next++ }, std::make_shared<Theme>(std::move(theme)));
}

// A tree whose UI units are pixels, 800 by 600, holding an OptionButton 200 wide and 32 high at (100, `top`), its
// items Low, Medium, High and Ultra, Medium selected
struct Fixture
{
    ControlTree tree{ ScaleSettings{ .mode = ScaleMode::Dpi } };
    OptionButton& button;

    explicit Fixture(float top = 100.0f) :
        button{ tree.root().emplaceChild<OptionButton>() }
    {
        tree.root().setId(ControlId{ 1 });
        button.setId(buttonId);
        button.setOffsets({ 100.0f, top, 300.0f, top + 32.0f });
        button.setItemsText("Low\nMedium\nHigh\nUltra");
        button.setSelected(1);
        layout();
    }

    void layout() { tree.layout({ 800.0f, 600.0f }); }

    // Handles `frame`, then lays out, as a host's frame does
    auto input(const InputFrame& frame) -> std::vector<ControlEvent>
    {
        std::vector<ControlEvent> events = tree.handleInput(frame).events;
        layout();
        return events;
    }

    // The middle of the button
    [[nodiscard]] auto center() const -> math::Float2 { return button.rect().position + button.rect().size * 0.5f; }

    // The middle of item `index`'s row in the open list
    [[nodiscard]] auto item(std::int32_t index) const -> math::Float2
    {
        const Rect rows = button.list().childClip();
        const float row = button.list().rowHeight();
        return { rows.left() + 10.0f, rows.top() + (static_cast<float>(index) + 0.5f) * row - button.list().scrollOffset() };
    }

    // Opens the popup by a click on the button
    void open()
    {
        CHECK(input(press(center())).empty());
        CHECK(input(release(center())).empty());
        REQUIRE(button.popup().isOpen());
    }

    [[nodiscard]] auto focusedOnButton() const -> bool { return tree.focused() == &button; }
    [[nodiscard]] auto focusedOnList() const -> bool { return tree.focused() == &button.list(); }
};
}

TEST_SUITE("ui::OptionButton")
{
    TEST_CASE("starts as a Press button with no items, reading the arrows, Enter and Space")
    {
        OptionButton button;
        CHECK(button.actionMode() == ActionMode::Press);
        CHECK(button.items().empty());
        CHECK(button.selected() == -1);
        CHECK(button.text().empty());
        CHECK(button.mouseFilter() == MouseFilter::Stop);
        CHECK(button.focusMode() == FocusMode::All);
        CHECK(button.keysRead() == (InputKey::Up | InputKey::Down | InputKey::Enter | InputKey::Space));
        // Its popup is an internal child: it has no children of its own
        CHECK(button.children().empty());
        REQUIRE(button.internalChildren().size() == 1);
        CHECK(button.internalChildren()[0].get() == &button.popup());
        CHECK(button.themeType() == "OptionButton");
        CHECK(std::ranges::equal(button.themeTypes(), std::array<std::string_view, 2>{ "OptionButton", "Button" }));
    }

    TEST_CASE("shows the selected item's text, and none for a selection outside the items")
    {
        Fixture f;
        CHECK(f.button.text() == "Medium");
        f.button.setSelected(3);
        CHECK(f.button.text() == "Ultra");
        f.button.setSelected(-1);
        CHECK(f.button.text().empty());
        f.button.setSelected(7);
        CHECK(f.button.text().empty());
        f.layout();
        CHECK(f.button.selected() == -1);
    }

    TEST_CASE("a press opens its list below it, the selected item selected and focused, and its release leaves it open")
    {
        Fixture f;
        CHECK(f.input(press(f.center())).empty());
        REQUIRE(f.button.popup().isOpen());
        // The popup is as wide as the button and as high as its four rows inside the list's panel (margins of 4)
        const Rect& popup = f.button.popup().rect();
        CHECK(popup.left() == doctest::Approx(100.0f));
        CHECK(popup.top() == doctest::Approx(132.0f));
        CHECK(popup.size.x == doctest::Approx(200.0f));
        CHECK(popup.size.y == doctest::Approx(4.0f * f.button.list().rowHeight() + 8.0f));
        CHECK(f.button.list().rect() == popup);
        CHECK(f.button.list().selected() == 1);
        CHECK(f.focusedOnList());

        CHECK(f.input(release(f.center())).empty());
        CHECK(f.button.popup().isOpen());
        CHECK(f.button.selected() == 1);
    }

    TEST_CASE("opens above itself near the bottom of the tree")
    {
        Fixture f{ 560.0f };
        f.open();
        const Rect& popup = f.button.popup().rect();
        CHECK(popup.bottom() == doctest::Approx(560.0f));
        CHECK(popup.left() == doctest::Approx(100.0f));
    }

    TEST_CASE("Space and Enter open it while it has the focus")
    {
        Fixture f;
        f.tree.setFocus(&f.button);
        CHECK(f.input(keys(InputKey::Space)).empty());
        CHECK(f.button.popup().isOpen());
        CHECK(f.focusedOnList());

        CHECK(f.input(keys(InputKey::Escape)).empty());
        CHECK_FALSE(f.button.popup().isOpen());
        CHECK(f.focusedOnButton());
        CHECK(f.input(keys(InputKey::Enter)).empty());
        CHECK(f.button.popup().isOpen());
    }

    TEST_CASE("a second click on an item picks it")
    {
        Fixture f;
        f.open();
        CHECK(f.input(press(f.item(3))) == std::vector{ changed(3) });
        CHECK(f.input(release(f.item(3))).empty());
        CHECK_FALSE(f.button.popup().isOpen());
        CHECK(f.button.selected() == 3);
        CHECK(f.button.text() == "Ultra");
        CHECK(f.focusedOnButton());

        // A click on the item already selected closes the list with no event
        f.open();
        CHECK(f.input(press(f.item(3))).empty());
        CHECK_FALSE(f.button.popup().isOpen());
        CHECK(f.focusedOnButton());
    }

    TEST_CASE("press, drag into the list and release picks the item under the pointer")
    {
        Fixture f;
        std::vector<ControlEvent> events = f.input(press(f.center()));
        REQUIRE(f.button.popup().isOpen());
        std::ranges::copy(f.input(hold(f.item(0))), std::back_inserter(events));
        std::ranges::copy(f.input(hold(f.item(2))), std::back_inserter(events));
        CHECK(events.empty());
        CHECK(f.input(release(f.item(2))) == std::vector{ changed(2) });
        CHECK_FALSE(f.button.popup().isOpen());
        CHECK(f.button.selected() == 2);
        CHECK(f.focusedOnButton());
    }

    TEST_CASE("a release outside the list after a drag into it leaves the list open")
    {
        Fixture f;
        CHECK(f.input(press(f.center())).empty());
        CHECK(f.input(hold(f.item(2))).empty());
        CHECK(f.input(hold(f.center())).empty());
        CHECK(f.input(release(f.center())).empty());
        CHECK(f.button.popup().isOpen());
        CHECK(f.button.selected() == 1);

        // The second click then picks
        CHECK(f.input(press(f.item(0))) == std::vector{ changed(0) });
        CHECK_FALSE(f.button.popup().isOpen());
    }

    TEST_CASE("a click where its list last showed opens the list and picks nothing")
    {
        Fixture f;
        f.open();
        CHECK(f.input(keys(InputKey::Escape)).empty());
        // The button moves down over where its closed list was last laid out, which a closed popup keeps
        f.button.setOffsets({ 100.0f, 140.0f, 300.0f, 172.0f });
        f.layout();
        const math::Float2 at = f.center();
        REQUIRE(f.button.list().itemAt(at) >= 0);

        // The press and the release in one frame, before the tree places the list anew
        CHECK(f.input({ .cursor = at, .primaryDown = false, .primaryPressed = true, .primaryReleased = true }).empty());
        CHECK(f.button.popup().isOpen());
        CHECK(f.button.selected() == 1);
    }

    TEST_CASE("Down and Enter in the open list pick the next item")
    {
        Fixture f;
        f.open();
        // Down moves the list's highlight only
        CHECK(f.input(keys(InputKey::Down)).empty());
        CHECK(f.button.selected() == 1);
        CHECK(f.button.popup().isOpen());
        CHECK(f.input(keys(InputKey::Enter)) == std::vector{ changed(2) });
        CHECK_FALSE(f.button.popup().isOpen());
        CHECK(f.button.selected() == 2);
        CHECK(f.focusedOnButton());
    }

    TEST_CASE("Escape and a press outside close the list with no change")
    {
        Fixture f;
        f.open();
        CHECK(f.input(keys(InputKey::Down)).empty());
        CHECK(f.input(keys(InputKey::Escape)).empty());
        CHECK_FALSE(f.button.popup().isOpen());
        CHECK(f.button.selected() == 1);
        CHECK(f.focusedOnButton());

        // The list shows the button's selection again when it reopens
        f.open();
        CHECK(f.button.list().selected() == 1);
        CHECK(f.input(press({ 700.0f, 500.0f })).empty());
        CHECK(f.input(release({ 700.0f, 500.0f })).empty());
        CHECK_FALSE(f.button.popup().isOpen());
        CHECK(f.button.selected() == 1);
        CHECK(f.focusedOnButton());
    }

    TEST_CASE("Up and Down step the selection while it is closed and focused")
    {
        Fixture f;
        f.tree.setFocus(&f.button);
        CHECK(f.input(keys(InputKey::Down)) == std::vector{ changed(2) });
        CHECK(f.input(keys(InputKey::Down)) == std::vector{ changed(3) });
        CHECK(f.input(keys(InputKey::Down)).empty());
        CHECK(f.input(keys(InputKey::Up)) == std::vector{ changed(2) });
        CHECK(f.button.text() == "High");
        CHECK_FALSE(f.button.popup().isOpen());

        // From none, either key selects the first item
        f.button.setSelected(-1);
        CHECK(f.input(keys(InputKey::Up)) == std::vector{ changed(0) });
    }

    TEST_CASE("with no items it opens nothing and shows no text")
    {
        Fixture f;
        f.button.setItemsText("");
        f.layout();
        CHECK(f.button.text().empty());
        CHECK(f.input(press(f.center())).empty());
        CHECK(f.input(release(f.center())).empty());
        CHECK_FALSE(f.button.popup().isOpen());
    }

    TEST_CASE("shows at most maxVisibleItems rows, scrolled to the selected item")
    {
        Fixture f;
        std::vector<std::string> items;
        for (int i = 0; i < 30; ++i)
            items.push_back(std::format("Option {}", i));
        f.button.setItems(std::move(items));
        f.button.setSelected(25);
        f.layout();
        f.open();
        const float row = f.button.list().rowHeight();
        CHECK(f.button.popup().rect().size.y == doctest::Approx(10.0f * row + 8.0f));
        CHECK(f.button.list().scrollBar().shown());
        const auto [first, end] = f.button.list().visibleRows();
        CHECK(first <= 25);
        CHECK(end > 25);
    }

    TEST_CASE("a game theme's Button entry styles it before the default theme's OptionButton entry")
    {
        Fixture f;
        // From the default theme: the OptionButton entry's maxVisibleItems, the Button entry's boxes and text
        CHECK(f.button.themeConstant("maxVisibleItems") == 10.0f);
        const StyleBox* normal = f.button.themeStyleBox("normal", ControlState::Normal);
        REQUIRE(normal != nullptr);
        CHECK(*normal == ControlTree::defaultTheme().find("Button")->properties[ControlState::Normal].styleBoxes.at("normal"));

        Theme game;
        game.entries["Button"].properties[ControlState::Normal].colors["fontColor"] = red;
        game.entries["Button"].properties[ControlState::Normal].constants["maxVisibleItems"] = 3.0f;
        f.tree.root().setTheme(ready(std::move(game)));
        CHECK(f.button.themeColor("fontColor") == red);
        CHECK(f.button.themeConstant("maxVisibleItems") == 3.0f);

        // The game theme's own OptionButton entry comes before its Button entry, and a variation before both
        Theme withEntry;
        withEntry.entries["Button"].properties[ControlState::Normal].constants["maxVisibleItems"] = 3.0f;
        withEntry.entries["OptionButton"].properties[ControlState::Normal].constants["maxVisibleItems"] = 5.0f;
        withEntry.entries["ShortOptions"].base = "Button";
        withEntry.entries["ShortOptions"].properties[ControlState::Normal].constants["maxVisibleItems"] = 2.0f;
        f.tree.root().setTheme(ready(std::move(withEntry)));
        CHECK(f.button.themeConstant("maxVisibleItems") == 5.0f);
        f.button.setThemeVariation("ShortOptions");
        CHECK(f.button.themeConstant("maxVisibleItems") == 2.0f);
        f.button.setThemeVariation("");

        // Through the chain the list opened shows that many rows
        f.open();
        CHECK(f.button.popup().rect().size.y == doctest::Approx(4.0f * f.button.list().rowHeight() + 8.0f));
    }

    TEST_CASE("a game's class derived from it is styled as its own type, then as Button")
    {
        class QualityPicker : public OptionButton
        {
        public:
            [[nodiscard]] auto themeType() const -> std::string_view override { return "QualityPicker"; }
        };
        ControlTree tree;
        auto& picker = tree.root().emplaceChild<QualityPicker>();
        CHECK(std::ranges::equal(picker.themeTypes(), std::array<std::string_view, 2>{ "QualityPicker", "Button" }));
        Theme game;
        game.entries["QualityPicker"].properties[ControlState::Normal].colors["fontColor"] = red;
        tree.root().setTheme(ready(std::move(game)));
        CHECK(picker.themeColor("fontColor") == red);
        CHECK(picker.themeStyleBox("normal", ControlState::Normal) != nullptr);
    }

    TEST_CASE("draws its text cut with an ellipsis before the arrow at its end")
    {
        Fixture f;
        f.button.setItems({ "A rather long option name that cannot fit" });
        f.button.setSelected(0);
        f.layout();

        DrawList list;
        f.tree.draw(list);
        std::vector<const DrawGlyphs*> runs;
        for (const DrawCommand& command : list.commands())
        {
            if (const auto* glyphs = std::get_if<DrawGlyphs>(&command))
                runs.push_back(glyphs);
        }
        REQUIRE(runs.size() == 2);
        // The arrow, a smaller glyph, inset by the normal box's right content margin (12)
        const DrawGlyphs* arrow = runs[0];
        REQUIRE(arrow->glyphs.size() == 1);
        CHECK(arrow->glyphs[0].codepoint == U'\u25BC');
        CHECK(arrow->fontSize == doctest::Approx(0.6f * 16.0f));
        // (a glyph's quad reaches past its outline by the distance field's padding, a few pixels)
        CHECK(arrow->glyphs[0].rect.right() <= 300.0f - 12.0f + 3.0f);
        CHECK(arrow->glyphs[0].rect.right() >= 300.0f - 12.0f - 3.0f);

        const DrawGlyphs* text = runs[1];
        REQUIRE_FALSE(text->glyphs.empty());
        CHECK(text->glyphs.front().codepoint == U'A');
        CHECK(text->glyphs.front().rect.left() >= 100.0f + 12.0f - 3.0f);
        CHECK(text->glyphs.back().codepoint == U'\u2026');
        CHECK(text->glyphs.back().rect.right() <= arrow->glyphs[0].rect.left() + 3.0f);
    }

    TEST_CASE("its fields are items, selected and actionMode")
    {
        reflect::TypeRegistry types;
        REQUIRE(registerControls(types).has_value());
        const reflect::TypeInfo* info = types.find("OptionButton");
        REQUIRE(info != nullptr);
        CHECK(info->findField("items") != nullptr);
        CHECK(info->findField("selected") != nullptr);
        CHECK(info->findField("actionMode") != nullptr);
        CHECK(info->findField("text") == nullptr);
        CHECK(types.find("Button")->findField("actionMode") != nullptr);
        CHECK(types.find("CheckBox")->findField("actionMode") != nullptr);

        auto created = createControl(types, "OptionButton");
        REQUIRE(created.has_value());
        auto* button = dynamic_cast<OptionButton*>(created->get());
        REQUIRE(button != nullptr);
        // As ItemList's: an empty line is an empty item, and a line break at the end adds none
        REQUIRE(info->setText(button, "items", "alpha\n\nbeta\n").has_value());
        REQUIRE(button->items().size() == 3);
        CHECK(button->items()[1].empty());
        CHECK(button->itemsText() == "alpha\n\nbeta");
        REQUIRE(info->setText(button, "selected", "2").has_value());
        CHECK(button->text() == "beta");
        REQUIRE(info->setText(button, "actionMode", "Release").has_value());
        CHECK(button->actionMode() == ActionMode::Release);
    }
}
