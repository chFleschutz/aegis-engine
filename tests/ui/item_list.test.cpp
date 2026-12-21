#include <doctest/doctest.h>

import std;
import aegis.math;
import aegis.reflect;
import aegis.ui;

namespace
{
using namespace aegis;
using namespace aegis::ui;

auto move(float x, float y) -> InputFrame
{
    return { .cursor = math::Float2{ x, y } };
}

auto press(float x, float y) -> InputFrame
{
    return { .cursor = math::Float2{ x, y }, .primaryDown = true, .primaryPressed = true };
}

auto release(float x, float y) -> InputFrame
{
    return { .cursor = math::Float2{ x, y }, .primaryReleased = true };
}

auto key(InputKey pressed) -> InputFrame
{
    return { .keysPressed = pressed };
}

auto wheel(float x, float y, float steps) -> InputFrame
{
    InputFrame frame = move(x, y);
    frame.wheel = { 0.0f, steps };
    return frame;
}

auto numbered(std::int32_t count) -> std::vector<std::string>
{
    std::vector<std::string> items;
    items.reserve(static_cast<std::size_t>(count));
    for (std::int32_t i = 0; i < count; ++i)
        items.push_back(std::format("Item {}", i));
    return items;
}

auto changed(std::int32_t index) -> ControlEvent
{
    return { .control = ControlId{ 3 }, .kind = ControlEventKind::ValueChanged, .value = static_cast<float>(index) };
}

auto activated(std::int32_t index) -> ControlEvent
{
    return { .control = ControlId{ 3 }, .kind = ControlEventKind::ItemActivated, .value = static_cast<float>(index) };
}

// A tree whose UI units are pixels, holding an ItemList 200 units wide and 10.5 rows high at its top left. Its panel
// has no content margins, so its rows start at its top left and are as wide as it less the scroll bar (8 units).
struct Fixture
{
    ControlTree tree{ ScaleSettings{ .mode = ScaleMode::Dpi } };
    ItemList& list;
    float row;

    explicit Fixture(std::int32_t items) :
        list{ tree.root().emplaceChild<ItemList>() },
        row{ list.rowHeight() }
    {
        list.setId(ControlId{ 3 });
        list.themeOverrides()[ControlState::Normal].styleBoxes["panel"] = FlatStyleBox{};
        list.setOffsets({ 0.0f, 0.0f, 200.0f, 10.5f * row });
        list.setItems(numbered(items));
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

    // A press and a release at (x, y): the events of both
    auto click(float x, float y) -> std::vector<ControlEvent>
    {
        std::vector<ControlEvent> events = input(press(x, y));
        std::ranges::copy(input(release(x, y)), std::back_inserter(events));
        return events;
    }

    auto drawn() const -> DrawList
    {
        DrawList list;
        tree.draw(list);
        return list;
    }
};

auto rows(const ItemList& list) -> std::pair<std::int32_t, std::int32_t>
{
    return list.visibleRows();
}
}

TEST_SUITE("ui::ItemList")
{
    TEST_CASE("starts as a hit target that takes the focus and reads the list keys")
    {
        ItemList list;
        CHECK(list.mouseFilter() == MouseFilter::Stop);
        CHECK(list.focusMode() == FocusMode::All);
        CHECK(list.keysRead() == (InputKey::Up | InputKey::Down | InputKey::Home | InputKey::End | InputKey::PageUp | InputKey::PageDown | InputKey::Enter));
        CHECK(list.selected() == -1);
        CHECK(list.rowHeight() > 8.0f);
    }

    TEST_CASE("its rows in view at the top, the middle and the end of 100,000 items")
    {
        Fixture f{ 100'000 };
        CHECK(f.list.scrollBar().shown());
        CHECK(f.list.maxScrollOffset() == doctest::Approx(99'989.5 * f.row).epsilon(1e-6));
        CHECK(rows(f.list) == std::pair{ 0, 11 });

        f.list.setScrollOffset(50'000.5f * f.row);
        f.layout();
        CHECK(rows(f.list) == std::pair{ 50'000, 50'011 });

        // Past the end: the layout brings it back to the last rows
        f.list.setScrollOffset(1.0e9f);
        f.layout();
        CHECK(f.list.scrollOffset() == doctest::Approx(f.list.maxScrollOffset()));
        CHECK(rows(f.list) == std::pair{ 99'989, 100'000 });
    }

    TEST_CASE("rows that fit show no scroll bar and take the whole width")
    {
        Fixture f{ 10 };
        CHECK_FALSE(f.list.scrollBar().shown());
        CHECK(f.list.maxScrollOffset() == 0.0f);
        CHECK(f.list.childClip().size.x == doctest::Approx(200.0f));
        CHECK(rows(f.list) == std::pair{ 0, 10 });

        f.list.setItems({});
        f.layout();
        CHECK(rows(f.list) == std::pair{ 0, 0 });
    }

    TEST_CASE("a press selects the row under it in a scrolled view")
    {
        Fixture f{ 100 };
        f.list.setScrollOffset(20.25f * f.row);
        f.layout();

        // Row 20 shows its last three quarters at the top, row 21 below it
        CHECK(f.list.itemAt({ 10.0f, 0.5f * f.row }) == 20);
        CHECK(f.click(10.0f, f.row) == std::vector{ changed(21) });
        CHECK(f.list.selected() == 21);
        CHECK(f.list.hasFocus());

        // Pressing it again changes nothing
        f.input(move(300.0f, 300.0f));
        CHECK(f.click(10.0f, f.row + 10.0f).empty());

        // A press on the scroll bar or past the last row selects nothing
        CHECK(f.click(196.0f, f.row).empty());
        CHECK(f.list.selected() == 21);
    }

    TEST_CASE("a press past the last row of a short list selects nothing")
    {
        Fixture f{ 3 };
        CHECK(f.click(10.0f, 5.0f * f.row).empty());
        CHECK(f.list.selected() == -1);
    }

    TEST_CASE("each navigation key moves the selection and keeps it in view")
    {
        Fixture f{ 100 };
        f.tree.setFocus(&f.list);
        const auto offset = [&] { return f.list.scrollOffset() / f.row; };

        CHECK(f.input(key(InputKey::Down)) == std::vector{ changed(0) });
        CHECK(offset() == doctest::Approx(0.0f));

        CHECK(f.input(key(InputKey::End)) == std::vector{ changed(99) });
        CHECK(offset() == doctest::Approx(89.5f));

        CHECK(f.input(key(InputKey::Home)) == std::vector{ changed(0) });
        CHECK(offset() == doctest::Approx(0.0f));

        // A page is the 10 rows that fit whole
        CHECK(f.input(key(InputKey::PageDown)) == std::vector{ changed(10) });
        CHECK(offset() == doctest::Approx(0.5f));
        CHECK(f.input(key(InputKey::PageDown)) == std::vector{ changed(20) });
        CHECK(offset() == doctest::Approx(10.5f));

        // Row 19 is in view already
        CHECK(f.input(key(InputKey::Up)) == std::vector{ changed(19) });
        CHECK(offset() == doctest::Approx(10.5f));

        CHECK(f.input(key(InputKey::PageUp)) == std::vector{ changed(9) });
        CHECK(offset() == doctest::Approx(9.0f));

        // At the ends the selection stays, and nothing is emitted
        f.input(key(InputKey::Home));
        CHECK(f.input(key(InputKey::Up)).empty());
        CHECK(f.input(key(InputKey::PageUp)).empty());
        f.input(key(InputKey::End));
        CHECK(f.input(key(InputKey::Down)).empty());
        CHECK(f.input(key(InputKey::PageDown)).empty());
        CHECK(f.list.selected() == 99);

        // The tree keeps the list's keys from the game
        CHECK(f.tree.handleInput(key(InputKey::Down)).keysConsumed == (InputKey::Tab | f.list.keysRead()));
    }

    TEST_CASE("two clicks on one row and Enter activate the selected item")
    {
        Fixture f{ 100 };
        CHECK(f.click(10.0f, 3.5f * f.row) == std::vector{ changed(3) });
        CHECK(f.click(10.0f, 3.5f * f.row) == std::vector{ activated(3) });

        // A second click 2 pixels away, but on the next row, only selects it
        f.input(move(300.0f, 300.0f));
        CHECK(f.click(10.0f, 5.0f * f.row - 1.0f) == std::vector{ changed(4) });
        CHECK(f.click(10.0f, 5.0f * f.row + 1.0f) == std::vector{ changed(5) });

        CHECK(f.input(key(InputKey::Enter)) == std::vector{ activated(5) });
    }

    TEST_CASE("an empty list or one with nothing selected ignores Enter, and an empty one the navigation keys")
    {
        Fixture f{ 0 };
        f.tree.setFocus(&f.list);
        for (const InputKey pressed : { InputKey::Up, InputKey::Down, InputKey::Home, InputKey::End, InputKey::PageUp, InputKey::PageDown, InputKey::Enter })
            CHECK(f.input(key(pressed)).empty());
        CHECK(f.list.selected() == -1);

        f.list.setItems(numbered(4));
        f.layout();
        CHECK(f.input(key(InputKey::Enter)).empty());
    }

    TEST_CASE("a selection past the items becomes none at the next layout")
    {
        Fixture f{ 10 };
        f.list.setSelected(7);
        f.layout();
        CHECK(f.list.selected() == 7);

        f.list.setItems(numbered(5));
        CHECK(f.list.selected() == 7);
        f.layout();
        CHECK(f.list.selected() == -1);

        f.list.setSelected(-4);
        f.layout();
        CHECK(f.list.selected() == -1);
    }

    TEST_CASE("the wheel scrolls by the scroll bar's step within the range")
    {
        Fixture f{ 20 };
        const float most = f.list.maxScrollOffset();
        REQUIRE(most > 48.0f);
        f.input(wheel(10.0f, 10.0f, -1.0f));
        CHECK(f.list.scrollOffset() == doctest::Approx(48.0f));
        f.input(wheel(10.0f, 10.0f, -100.0f));
        CHECK(f.list.scrollOffset() == doctest::Approx(most));
        f.input(wheel(10.0f, 10.0f, 100.0f));
        CHECK(f.list.scrollOffset() == doctest::Approx(0.0f));
    }

    TEST_CASE("at the end of its range the wheel goes on to a ScrollContainer around it")
    {
        ControlTree tree{ ScaleSettings{ .mode = ScaleMode::Dpi } };
        auto& scroll = tree.root().emplaceChild<ScrollContainer>();
        scroll.setOffsets({ 0.0f, 0.0f, 300.0f, 100.0f });
        auto& column = scroll.emplaceChild<Column>();
        auto& list = column.emplaceChild<ItemList>();
        list.setCustomMinimumSize({ 0.0f, 80.0f });
        list.setItems(numbered(10));
        column.emplaceChild<Control>().setCustomMinimumSize({ 0.0f, 200.0f });
        tree.layout({ 800.0f, 600.0f });

        tree.handleInput(wheel(10.0f, 10.0f, -1.0f));
        tree.layout({ 800.0f, 600.0f });
        CHECK(list.scrollOffset() > 0.0f);
        CHECK(scroll.scrollOffset().y == 0.0f);

        tree.handleInput(wheel(10.0f, 10.0f, -100.0f));
        tree.handleInput(wheel(10.0f, 10.0f, -1.0f));
        tree.layout({ 800.0f, 600.0f });
        CHECK(list.scrollOffset() == doctest::Approx(list.maxScrollOffset()));
        CHECK(scroll.scrollOffset().y > 0.0f);
    }

    TEST_CASE("ensureVisible scrolls the least distance and ignores an index outside the items")
    {
        Fixture f{ 100 };
        f.list.ensureVisible(50);
        f.layout();
        CHECK(f.list.scrollOffset() / f.row == doctest::Approx(40.5f));
        f.list.ensureVisible(45);
        CHECK(f.list.scrollOffset() / f.row == doctest::Approx(40.5f));
        f.list.ensureVisible(30);
        CHECK(f.list.scrollOffset() / f.row == doctest::Approx(30.0f));
        f.list.ensureVisible(100);
        f.list.ensureVisible(-1);
        CHECK(f.list.scrollOffset() / f.row == doctest::Approx(30.0f));
    }

    TEST_CASE("draws only the rows in view, the selected and hovered ones marked, clipped to its rows")
    {
        Fixture f{ 100'000 };
        f.list.setScrollOffset(50'000.5f * f.row);
        f.list.setSelected(50'002);
        f.layout();
        // The pointer over row 50,003
        f.input(move(10.0f, 3.0f * f.row));

        const DrawList list = f.drawn();
        std::size_t glyphRuns = 0;
        std::size_t boxes = 0;
        bool clipped = false;
        bool selectedColor = false;
        for (const DrawCommand& command : list.commands())
        {
            if (const auto* clip = std::get_if<PushClip>(&command))
            {
                clipped = true;
                CHECK(clip->rect.size.x == doctest::Approx(192.0f));
            }
            if (const auto* glyphs = std::get_if<DrawGlyphs>(&command))
            {
                ++glyphRuns;
                REQUIRE_FALSE(glyphs->glyphs.empty());
                // Every run sits inside the rows' rectangle, give or take the row cut at each edge
                CHECK(glyphs->glyphs.front().rect.position.y > -f.row);
                CHECK(glyphs->glyphs.front().rect.position.y < 11.0f * f.row);
                selectedColor = selectedColor || glyphs->color == math::Float4{ 1.0f, 1.0f, 1.0f, 1.0f };
            }
            if (std::holds_alternative<DrawStyleBox>(command))
                ++boxes;
        }
        CHECK(clipped);
        CHECK(glyphRuns == 11);
        CHECK(selectedColor);
        // The panel, the selected row, the hovered row and the scroll bar's track and grabber
        CHECK(boxes == 5);
    }

    TEST_CASE("its minimum size is one row high and 4 ems wide, plus the panel's margins and the bar")
    {
        ControlTree tree{ ScaleSettings{ .mode = ScaleMode::Dpi } };
        auto& list = tree.root().emplaceChild<ItemList>();
        tree.layout({ 800.0f, 600.0f });
        // The default theme's panel has margins of 4, the bar is 8 wide and the font size is 16
        CHECK(list.minimumSize().x == doctest::Approx(4.0f * 16.0f + 8.0f + 8.0f));
        CHECK(list.minimumSize().y == doctest::Approx(list.rowHeight() + 8.0f));
    }

    TEST_CASE("the items field holds one item per line")
    {
        reflect::TypeRegistry types;
        REQUIRE(registerControls(types).has_value());
        const reflect::TypeInfo* info = types.find("ItemList");
        REQUIRE(info != nullptr);
        auto created = createControl(types, "ItemList");
        REQUIRE(created.has_value());
        auto* list = dynamic_cast<ItemList*>(created->get());
        REQUIRE(list != nullptr);

        // An empty line is an empty item; a line break at the end adds none
        REQUIRE(info->setText(created->get(), "items", "alpha\n\nbeta\n").has_value());
        REQUIRE(list->items().size() == 3);
        CHECK(list->items()[0] == "alpha");
        CHECK(list->items()[1].empty());
        CHECK(list->items()[2] == "beta");
        CHECK(list->itemsText() == "alpha\n\nbeta");

        REQUIRE(info->setText(created->get(), "selected", "2").has_value());
        CHECK(list->selected() == 2);

        list->setItemsText("");
        CHECK(list->items().empty());
        list->setItemsText("\n");
        REQUIRE(list->items().size() == 1);
        CHECK(list->items()[0].empty());
    }
}
