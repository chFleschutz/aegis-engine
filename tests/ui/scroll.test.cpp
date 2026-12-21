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

void checkRect(const Rect& rect, float x, float y, float width, float height)
{
    CHECK(rect.position.x == doctest::Approx(x));
    CHECK(rect.position.y == doctest::Approx(y));
    CHECK(rect.size.x == doctest::Approx(width));
    CHECK(rect.size.y == doctest::Approx(height));
}

void checkOffset(const ScrollContainer& scroll, float x, float y)
{
    CHECK(scroll.scrollOffset().x == doctest::Approx(x));
    CHECK(scroll.scrollOffset().y == doctest::Approx(y));
}

auto move(float x, float y) -> InputFrame
{
    return { .cursor = math::Float2{ x, y } };
}

auto press(float x, float y) -> InputFrame
{
    return { .cursor = math::Float2{ x, y }, .primaryDown = true, .primaryPressed = true };
}

auto hold(float x, float y) -> InputFrame
{
    return { .cursor = math::Float2{ x, y }, .primaryDown = true };
}

auto release(float x, float y) -> InputFrame
{
    return { .cursor = math::Float2{ x, y }, .primaryReleased = true };
}

// The wheel turned by `steps` at (x, y): a negative y is towards the user, which scrolls down
auto wheel(float x, float y, math::Float2 steps, bool shift = false) -> InputFrame
{
    InputFrame frame = move(x, y);
    frame.wheel = steps;
    frame.shiftDown = shift;
    return frame;
}

auto tab(bool shift = false) -> InputFrame
{
    return { .keysPressed = InputKey::Tab, .shiftDown = shift };
}

auto ready(Theme theme) -> assets::AssetRef<Theme>
{
    static std::uint64_t next = 1;
    return assets::AssetRef<Theme>::ready(assets::AssetId{ next++ }, std::make_shared<Theme>(std::move(theme)));
}

auto defaultBar(std::string_view name) -> const StyleBox&
{
    return ControlTree::defaultTheme().find("ScrollBar")->properties[ControlState::Normal].styleBoxes.at(std::string{ name });
}

template<class Command>
auto as(const DrawCommand& command) -> const Command&
{
    REQUIRE(std::holds_alternative<Command>(command));
    return std::get<Command>(command);
}

// A tree whose UI units are pixels (times `scale` when it is laid out at one). Its root holds a ScrollContainer of
// 200 x 100 units at the top left, whose content is a Column of items 50 units wide and 40 high: Buttons with the
// control IDs 10, 11, 12 and so on.
struct Fixture
{
    ControlTree tree{ ScaleSettings{ .mode = ScaleMode::Dpi } };
    ScrollContainer& scroll;
    Column& column;

    explicit Fixture(int items = 0) :
        scroll{ tree.root().emplaceChild<ScrollContainer>() },
        column{ scroll.emplaceChild<Column>() }
    {
        scroll.setId(ControlId{ 2 });
        scroll.setOffsets({ 0.0f, 0.0f, 200.0f, 100.0f });
        for (int i = 0; i < items; ++i)
            item();
    }

    auto item(float height = 40.0f) -> Button&
    {
        auto& added = column.emplaceChild<Button>();
        added.setId(ControlId{ 10 + column.children().size() - 1 });
        added.setCustomMinimumSize({ 50.0f, height });
        return added;
    }

    auto button(std::size_t index) -> Control& { return *column.children()[index]; }

    void layout(float scale = 1.0f) { tree.layout({ 800.0f, 600.0f }, scale); }

    // Handles `frame`, then lays out, as a host's frame does
    auto input(const InputFrame& frame) -> InputResult
    {
        InputResult result = tree.handleInput(frame);
        layout();
        return result;
    }

    auto drawn() -> DrawList
    {
        DrawList list;
        tree.draw(list);
        return list;
    }
};

auto pressedEvent(std::uint64_t id) -> ControlEvent
{
    return { .control = ControlId{ id }, .kind = ControlEventKind::Pressed };
}

// A press and a release at (x, y), each followed by a layout: the events of both
auto click(Fixture& f, float x, float y) -> std::vector<ControlEvent>
{
    std::vector<ControlEvent> events = f.input(press(x, y)).events;
    std::ranges::copy(f.input(release(x, y)).events, std::back_inserter(events));
    return events;
}
}

TEST_SUITE("ui::ScrollBar")
{
    TEST_CASE("sizes its grabber by the viewport's share of the content and places it by the offset")
    {
        ScrollBar bar{ Orientation::Vertical };
        CHECK_FALSE(bar.shown());
        bar.setRange(400.0f, 100.0f);
        bar.show(Rect{ .position = { 192.0f, 10.0f }, .size = { 8.0f, 100.0f } });
        CHECK(bar.shown());
        CHECK(bar.maxOffset() == 300.0f);
        checkRect(bar.grabber(), 192.0f, 10.0f, 8.0f, 25.0f);

        bar.setOffset(150.0f);
        checkRect(bar.grabber(), 192.0f, 47.5f, 8.0f, 25.0f);
        bar.setOffset(300.0f);
        checkRect(bar.grabber(), 192.0f, 85.0f, 8.0f, 25.0f);

        // A horizontal bar runs along x
        ScrollBar across{ Orientation::Horizontal };
        across.setRange(200.0f, 100.0f);
        across.setOffset(100.0f);
        across.show(Rect{ .position = { 0.0f, 92.0f }, .size = { 100.0f, 8.0f } });
        checkRect(across.grabber(), 50.0f, 92.0f, 50.0f, 8.0f);
    }

    TEST_CASE("keeps its grabber at least as long as the bar is wide, and whole for content that fits")
    {
        ScrollBar bar{ Orientation::Vertical };
        bar.show(Rect{ .position = {}, .size = { 8.0f, 100.0f } });
        bar.setRange(100000.0f, 100.0f);
        CHECK(bar.grabber().size.y == doctest::Approx(8.0f));
        bar.setOffset(bar.maxOffset());
        CHECK(bar.grabber().bottom() == doctest::Approx(100.0f));

        bar.setRange(50.0f, 100.0f);
        CHECK(bar.maxOffset() == 0.0f);
        CHECK(bar.offset() == 0.0f);
        checkRect(bar.grabber(), 0.0f, 0.0f, 8.0f, 100.0f);
        // No content at all
        bar.setRange(0.0f, 0.0f);
        checkRect(bar.grabber(), 0.0f, 0.0f, 8.0f, 100.0f);
    }

    TEST_CASE("keeps an offset as it is set until the range brings it in")
    {
        ScrollBar bar{ Orientation::Vertical };
        bar.setOffset(250.0f);
        CHECK(bar.offset() == 250.0f);
        bar.setRange(300.0f, 100.0f);
        CHECK(bar.offset() == 200.0f);
        bar.setOffset(-5.0f);
        bar.setRange(300.0f, 100.0f);
        CHECK(bar.offset() == 0.0f);
    }

    TEST_CASE("scrolls by a distance within its range and says whether it moved")
    {
        ScrollBar bar{ Orientation::Vertical };
        bar.setRange(300.0f, 100.0f);
        CHECK(bar.scrollBy(150.0f));
        CHECK(bar.offset() == 150.0f);
        CHECK(bar.scrollBy(150.0f));
        CHECK(bar.offset() == 200.0f);
        CHECK_FALSE(bar.scrollBy(1.0f));
        CHECK(bar.scrollBy(-500.0f));
        CHECK(bar.offset() == 0.0f);
        CHECK_FALSE(bar.scrollBy(-1.0f));
    }

    TEST_CASE("takes the pointer only on its track while it is shown")
    {
        ScrollBar bar{ Orientation::Vertical };
        bar.setRange(300.0f, 100.0f);
        CHECK_FALSE(bar.contains({ 195.0f, 50.0f }));
        CHECK_FALSE(bar.pointerPressed({ 195.0f, 50.0f }));

        bar.show(Rect{ .position = { 192.0f, 0.0f }, .size = { 8.0f, 100.0f } });
        CHECK(bar.contains({ 195.0f, 50.0f }));
        CHECK_FALSE(bar.contains({ 191.0f, 50.0f }));
        CHECK_FALSE(bar.contains({ 195.0f, 100.0f }));

        bar.hide();
        CHECK_FALSE(bar.contains({ 195.0f, 50.0f }));
        // Hiding keeps the offset and the range
        CHECK(bar.maxOffset() == 200.0f);
    }

    TEST_CASE("reads its width and its wheel step from the ScrollBar theme type through its owner")
    {
        ControlTree tree;
        auto& owner = tree.root().emplaceChild<Control>();
        CHECK(ScrollBar::width(owner) == 8.0f);
        CHECK(ScrollBar::step(owner) == 48.0f);

        Theme theme;
        theme.entries["ScrollBar"].properties[ControlState::Normal].constants["scrollBarWidth"] = 12.0f;
        tree.root().setTheme(ready(std::move(theme)));
        CHECK(ScrollBar::width(owner) == 12.0f);
        // What the theme's entry lacks is the default theme's
        CHECK(ScrollBar::step(owner) == 48.0f);
    }
}

TEST_SUITE("ui::ScrollContainer layout")
{
    TEST_CASE("starts as a hit target that clips its children, scrolls both ways and follows the focus")
    {
        const ScrollContainer scroll;
        CHECK(scroll.mouseFilter() == MouseFilter::Stop);
        CHECK(scroll.focusMode() == FocusMode::None);
        CHECK(scroll.clipChildren());
        CHECK(scroll.placesChildren());
        CHECK(scroll.horizontalScrollMode() == ScrollMode::Auto);
        CHECK(scroll.verticalScrollMode() == ScrollMode::Auto);
        CHECK(scroll.followFocus());
        CHECK(scroll.themeType() == "ScrollContainer");
    }

    TEST_CASE("content less than half a pixel larger than the viewport fits: no bar and nothing to scroll")
    {
        Fixture f;
        f.item(100.3f);
        f.layout();
        CHECK_FALSE(f.scroll.verticalScrollBar().shown());
        CHECK(f.scroll.maxScrollOffset() == math::Float2{});
        checkRect(f.scroll.childClip(), 0.0f, 0.0f, 200.0f, 100.0f);
        f.tree.handleInput(wheel(50.0f, 50.0f, { 0.0f, -1.0f }));
        checkOffset(f.scroll, 0.0f, 0.0f);

        // A whole pixel more scrolls
        Fixture over;
        over.item(101.0f);
        over.layout();
        CHECK(over.scroll.verticalScrollBar().shown());
        CHECK(over.scroll.maxScrollOffset() == math::Float2{ 0.0f, 1.0f });
    }

    TEST_CASE("an Auto axis shows a bar while a Column taller than the container overflows")
    {
        Fixture f{ 5 };
        f.layout();
        // 200 units of content in 100: a bar 8 wide down the right edge, and the viewport beside it
        CHECK(f.scroll.verticalScrollBar().shown());
        CHECK_FALSE(f.scroll.horizontalScrollBar().shown());
        checkRect(f.scroll.verticalScrollBar().track(), 192.0f, 0.0f, 8.0f, 100.0f);
        checkRect(f.scroll.verticalScrollBar().grabber(), 192.0f, 0.0f, 8.0f, 50.0f);
        checkRect(f.scroll.childClip(), 0.0f, 0.0f, 192.0f, 100.0f);
        // The Column gets the viewport's width and its own minimum height
        checkRect(f.column.rect(), 0.0f, 0.0f, 192.0f, 200.0f);
        CHECK(f.scroll.maxScrollOffset() == math::Float2{ 0.0f, 100.0f });

        // Content that fits has no bar and the whole rectangle
        Fixture fits{ 2 };
        fits.layout();
        CHECK_FALSE(fits.scroll.verticalScrollBar().shown());
        checkRect(fits.scroll.childClip(), 0.0f, 0.0f, 200.0f, 100.0f);
        checkRect(fits.column.rect(), 0.0f, 0.0f, 200.0f, 100.0f);
        CHECK(fits.scroll.maxScrollOffset() == math::Float2{});
    }

    TEST_CASE("a ShowAlways axis shows its bar for content that fits too")
    {
        Fixture f{ 2 };
        f.scroll.setVerticalScrollMode(ScrollMode::ShowAlways);
        f.layout();
        CHECK(f.scroll.verticalScrollBar().shown());
        checkRect(f.scroll.verticalScrollBar().grabber(), 192.0f, 0.0f, 8.0f, 100.0f);
        checkRect(f.column.rect(), 0.0f, 0.0f, 192.0f, 100.0f);

        Fixture tall{ 5 };
        tall.scroll.setVerticalScrollMode(ScrollMode::ShowAlways);
        tall.layout();
        CHECK(tall.scroll.verticalScrollBar().shown());
        checkRect(tall.column.rect(), 0.0f, 0.0f, 192.0f, 200.0f);
    }

    TEST_CASE("a ShowNever axis scrolls with no bar")
    {
        Fixture f{ 5 };
        f.scroll.setVerticalScrollMode(ScrollMode::ShowNever);
        f.layout();
        CHECK_FALSE(f.scroll.verticalScrollBar().shown());
        checkRect(f.scroll.childClip(), 0.0f, 0.0f, 200.0f, 100.0f);
        checkRect(f.column.rect(), 0.0f, 0.0f, 200.0f, 200.0f);
        CHECK(f.scroll.maxScrollOffset() == math::Float2{ 0.0f, 100.0f });

        f.input(wheel(10.0f, 10.0f, { 0.0f, -1.0f }));
        checkOffset(f.scroll, 0.0f, 48.0f);
        checkRect(f.column.rect(), 0.0f, -48.0f, 200.0f, 200.0f);
    }

    TEST_CASE("a Disabled axis doesn't scroll and takes its children's minimum size")
    {
        Fixture f{ 5 };
        f.scroll.setVerticalScrollMode(ScrollMode::Disabled);
        f.scroll.setScrollOffset({ 0.0f, 30.0f });
        f.layout();
        // Anchored at 100 units high, it grows to the Column's 200
        CHECK(f.scroll.minimumSize() == math::Float2{ 0.0f, 200.0f });
        checkRect(f.scroll.rect(), 0.0f, 0.0f, 200.0f, 200.0f);
        CHECK_FALSE(f.scroll.verticalScrollBar().shown());
        checkRect(f.column.rect(), 0.0f, 0.0f, 200.0f, 200.0f);
        checkOffset(f.scroll, 0.0f, 0.0f);
        CHECK(f.scroll.maxScrollOffset() == math::Float2{});

        // The wheel is left to the controls above, and following the focus moves nothing
        f.input(wheel(10.0f, 10.0f, { 0.0f, -1.0f }));
        checkOffset(f.scroll, 0.0f, 0.0f);
        f.scroll.ensureVisible(f.button(4));
        checkOffset(f.scroll, 0.0f, 0.0f);

        // The other axis still scrolls: the children are as wide as the viewport or their minimum
        f.column.setCustomMinimumSize({ 300.0f, 0.0f });
        f.layout();
        CHECK(f.scroll.horizontalScrollBar().shown());
        checkRect(f.scroll.horizontalScrollBar().track(), 0.0f, 200.0f, 200.0f, 8.0f);
        CHECK(f.scroll.maxScrollOffset() == math::Float2{ 100.0f, 0.0f });
    }

    TEST_CASE("its minimum size on an axis that scrolls is only the width of the bar beside it")
    {
        Fixture f{ 5 };
        f.layout();
        // The vertical bar shows, and takes its 8 units from the width
        CHECK(f.scroll.minimumSize() == math::Float2{ 8.0f, 0.0f });

        f.scroll.setHorizontalScrollMode(ScrollMode::ShowAlways);
        f.layout();
        CHECK(f.scroll.minimumSize() == math::Float2{ 8.0f, 8.0f });

        f.scroll.setHorizontalScrollMode(ScrollMode::ShowNever);
        f.scroll.setVerticalScrollMode(ScrollMode::ShowNever);
        f.layout();
        CHECK(f.scroll.minimumSize() == math::Float2{});

        // A horizontally Disabled container is as wide as its content and the bar
        f.scroll.setHorizontalScrollMode(ScrollMode::Disabled);
        f.scroll.setVerticalScrollMode(ScrollMode::ShowAlways);
        f.layout();
        CHECK(f.scroll.minimumSize() == math::Float2{ 58.0f, 0.0f });
    }

    TEST_CASE("a bar that shows can make the other one show")
    {
        Fixture f{ 5 };
        // 196 units wide fits the 200 of the container, but not the 192 left beside the vertical bar
        f.column.setCustomMinimumSize({ 196.0f, 0.0f });
        f.layout();
        CHECK(f.scroll.verticalScrollBar().shown());
        CHECK(f.scroll.horizontalScrollBar().shown());
        checkRect(f.scroll.childClip(), 0.0f, 0.0f, 192.0f, 92.0f);
        // Each bar ends where the other begins
        checkRect(f.scroll.verticalScrollBar().track(), 192.0f, 0.0f, 8.0f, 92.0f);
        checkRect(f.scroll.horizontalScrollBar().track(), 0.0f, 92.0f, 192.0f, 8.0f);
        CHECK(f.scroll.maxScrollOffset() == math::Float2{ 4.0f, 108.0f });
    }

    TEST_CASE("places every visible child at the viewport's top left, less the scroll offset")
    {
        Fixture f{ 5 };
        auto& second = f.scroll.emplaceChild<Control>();
        second.setCustomMinimumSize({ 20.0f, 300.0f });
        second.setHorizontalSizeFlags({ .align = SizeAlign::End });
        auto& hidden = f.scroll.emplaceChild<Control>();
        hidden.setCustomMinimumSize({ 1000.0f, 1000.0f });
        hidden.setVisible(false);
        f.scroll.setScrollOffset({ 0.0f, 30.0f });
        f.layout();

        // The content is as large as its largest visible child; size flags are not asked
        CHECK(f.scroll.maxScrollOffset() == math::Float2{ 0.0f, 200.0f });
        checkRect(f.column.rect(), 0.0f, -30.0f, 192.0f, 200.0f);
        checkRect(second.rect(), 0.0f, -30.0f, 192.0f, 300.0f);
    }

    TEST_CASE("keeps an offset set before the first layout and brings it into the range")
    {
        Fixture f{ 5 };
        f.scroll.setScrollOffset({ 50.0f, 1000.0f });
        checkOffset(f.scroll, 50.0f, 1000.0f);
        f.layout();
        checkOffset(f.scroll, 0.0f, 100.0f);
        checkRect(f.column.rect(), 0.0f, -100.0f, 192.0f, 200.0f);
    }

    TEST_CASE("pulls the offset back when the content shrinks")
    {
        Fixture f{ 5 };
        f.scroll.setScrollOffset({ 0.0f, 100.0f });
        f.layout();
        checkOffset(f.scroll, 0.0f, 100.0f);

        // 200 units of content become 120
        f.button(4).setVisible(false);
        f.button(3).setVisible(false);
        f.layout();
        checkOffset(f.scroll, 0.0f, 20.0f);
        checkRect(f.column.rect(), 0.0f, -20.0f, 192.0f, 120.0f);

        // And fit: no bar, no offset
        f.button(2).setVisible(false);
        f.layout();
        checkOffset(f.scroll, 0.0f, 0.0f);
        CHECK_FALSE(f.scroll.verticalScrollBar().shown());
        checkRect(f.column.rect(), 0.0f, 0.0f, 200.0f, 100.0f);
    }

    TEST_CASE("keeps its offset in UI units when the scale changes")
    {
        Fixture f{ 5 };
        f.scroll.setScrollOffset({ 0.0f, 30.0f });
        f.layout(2.0f);
        checkOffset(f.scroll, 0.0f, 30.0f);
        CHECK(f.scroll.maxScrollOffset() == math::Float2{ 0.0f, 100.0f });
        // Twice the pixels: a bar of 16 beside a viewport of 384 x 200
        checkRect(f.scroll.verticalScrollBar().track(), 384.0f, 0.0f, 16.0f, 200.0f);
        checkRect(f.scroll.childClip(), 0.0f, 0.0f, 384.0f, 200.0f);
        checkRect(f.column.rect(), 0.0f, -60.0f, 384.0f, 400.0f);
    }
}

TEST_SUITE("ui::ScrollContainer input")
{
    TEST_CASE("a wheel step scrolls by the theme's scroll step, to the ends of the range")
    {
        Fixture f{ 5 };
        f.layout();
        const InputResult result = f.input(wheel(10.0f, 10.0f, { 0.0f, -1.0f }));
        CHECK(result.pointerConsumed);
        CHECK(result.events.empty());
        checkOffset(f.scroll, 0.0f, 48.0f);
        checkRect(f.column.rect(), 0.0f, -48.0f, 192.0f, 200.0f);

        f.input(wheel(10.0f, 10.0f, { 0.0f, -2.0f }));
        checkOffset(f.scroll, 0.0f, 100.0f);
        // Away from the user scrolls back up
        f.input(wheel(10.0f, 10.0f, { 0.0f, 1.0f }));
        checkOffset(f.scroll, 0.0f, 52.0f);
        f.input(wheel(10.0f, 10.0f, { 0.0f, 5.0f }));
        checkOffset(f.scroll, 0.0f, 0.0f);

        // Over the bar and over a child that is a hit target too
        f.input(wheel(195.0f, 50.0f, { 0.0f, -1.0f }));
        checkOffset(f.scroll, 0.0f, 48.0f);
    }

    TEST_CASE("the wheel scrolls sideways with Shift held and by its x")
    {
        Fixture f{ 5 };
        f.column.setCustomMinimumSize({ 400.0f, 0.0f });
        f.layout();
        CHECK(f.scroll.maxScrollOffset() == math::Float2{ 208.0f, 108.0f });

        f.input(wheel(10.0f, 10.0f, { 0.0f, -1.0f }, true));
        checkOffset(f.scroll, 48.0f, 0.0f);
        f.input(wheel(10.0f, 10.0f, { -1.0f, 0.0f }));
        checkOffset(f.scroll, 96.0f, 0.0f);
        // Both at once, each on its axis
        f.input(wheel(10.0f, 10.0f, { 1.0f, -1.0f }));
        checkOffset(f.scroll, 48.0f, 48.0f);
        checkRect(f.column.rect(), -48.0f, -48.0f, 400.0f, 200.0f);

        // A horizontally Disabled container keeps Shift's wheel from the vertical axis all the same
        f.scroll.setHorizontalScrollMode(ScrollMode::Disabled);
        f.layout();
        f.input(wheel(10.0f, 10.0f, { 0.0f, -1.0f }, true));
        checkOffset(f.scroll, 0.0f, 48.0f);
    }

    TEST_CASE("an inner container at its end hands the wheel to the outer one")
    {
        Fixture f;
        auto& inner = f.column.emplaceChild<ScrollContainer>();
        inner.setCustomMinimumSize({ 100.0f, 80.0f });
        inner.emplaceChild<Control>().setCustomMinimumSize({ 50.0f, 160.0f });
        f.column.emplaceChild<Control>().setCustomMinimumSize({ 50.0f, 200.0f });
        f.layout();
        CHECK(f.scroll.maxScrollOffset() == math::Float2{ 0.0f, 180.0f });
        CHECK(inner.maxScrollOffset() == math::Float2{ 0.0f, 80.0f });

        // The inner one scrolls while it can: 48, then the 32 left
        f.input(wheel(10.0f, 10.0f, { 0.0f, -1.0f }));
        checkOffset(inner, 0.0f, 48.0f);
        checkOffset(f.scroll, 0.0f, 0.0f);
        f.input(wheel(10.0f, 10.0f, { 0.0f, -1.0f }));
        checkOffset(inner, 0.0f, 80.0f);
        checkOffset(f.scroll, 0.0f, 0.0f);

        // At its end the step goes to the outer one
        f.input(wheel(10.0f, 10.0f, { 0.0f, -1.0f }));
        checkOffset(inner, 0.0f, 80.0f);
        checkOffset(f.scroll, 0.0f, 48.0f);

        // And back up: the inner one first again
        f.input(wheel(10.0f, 10.0f, { 0.0f, 1.0f }));
        checkOffset(inner, 0.0f, 32.0f);
        checkOffset(f.scroll, 0.0f, 48.0f);
    }

    TEST_CASE("dragging a bar's grabber moves the offset, keeping where the grabber was taken")
    {
        Fixture f{ 5 };
        f.layout();
        // The grabber is the track's upper half; taken 10 pixels below its top
        const InputResult taken = f.input(press(195.0f, 10.0f));
        CHECK(taken.pointerConsumed);
        CHECK(taken.events.empty());
        CHECK(f.scroll.isPressed());
        checkOffset(f.scroll, 0.0f, 0.0f);

        // 25 of the grabber's 50 pixels of travel: half of the 100 units
        f.input(hold(195.0f, 35.0f));
        checkOffset(f.scroll, 0.0f, 50.0f);
        checkRect(f.column.rect(), 0.0f, -50.0f, 192.0f, 200.0f);
        checkRect(f.scroll.verticalScrollBar().grabber(), 192.0f, 25.0f, 8.0f, 50.0f);

        // The pointer may leave the bar; the offset stops at the ends
        f.input(hold(400.0f, 500.0f));
        checkOffset(f.scroll, 0.0f, 100.0f);
        f.input(hold(400.0f, -500.0f));
        checkOffset(f.scroll, 0.0f, 0.0f);
        f.input(hold(195.0f, 20.0f));
        checkOffset(f.scroll, 0.0f, 20.0f);

        // After the release the pointer moves nothing
        f.input(release(195.0f, 20.0f));
        f.input(move(195.0f, 90.0f));
        checkOffset(f.scroll, 0.0f, 20.0f);
    }

    TEST_CASE("a press on a bar's track pages by the viewport's size towards the pointer")
    {
        Fixture f{ 10 };
        f.layout();
        // 400 units in 100: the grabber is 25 pixels of the track's 100
        CHECK(f.scroll.maxScrollOffset() == math::Float2{ 0.0f, 300.0f });
        f.input(press(195.0f, 90.0f));
        checkOffset(f.scroll, 0.0f, 100.0f);
        // Holding and moving after a page drags nothing
        f.input(hold(195.0f, 40.0f));
        checkOffset(f.scroll, 0.0f, 100.0f);
        f.input(release(195.0f, 40.0f));

        f.input(press(195.0f, 90.0f));
        f.input(release(195.0f, 90.0f));
        checkOffset(f.scroll, 0.0f, 200.0f);
        // Above the grabber, which is now at 50 to 75
        f.input(press(195.0f, 5.0f));
        f.input(release(195.0f, 5.0f));
        checkOffset(f.scroll, 0.0f, 100.0f);
        f.input(press(195.0f, 5.0f));
        f.input(release(195.0f, 5.0f));
        f.input(press(195.0f, 60.0f));
        f.input(release(195.0f, 60.0f));
        checkOffset(f.scroll, 0.0f, 100.0f);
    }

    TEST_CASE("a horizontal bar drags and pages along x")
    {
        Fixture f{ 1 };
        f.column.setCustomMinimumSize({ 400.0f, 0.0f });
        f.layout();
        // 400 units in 200: the grabber is the track's left half
        CHECK(f.scroll.horizontalScrollBar().shown());
        checkRect(f.scroll.horizontalScrollBar().grabber(), 0.0f, 92.0f, 100.0f, 8.0f);
        f.input(press(20.0f, 95.0f));
        f.input(hold(70.0f, 95.0f));
        checkOffset(f.scroll, 100.0f, 0.0f);
        f.input(release(70.0f, 95.0f));
        f.input(press(190.0f, 95.0f));
        checkOffset(f.scroll, 200.0f, 0.0f);
    }

    TEST_CASE("a press on a child scrolled out of the viewport hits nothing")
    {
        Fixture f{ 5 };
        f.scroll.setOffsets({ 0.0f, 100.0f, 200.0f, 200.0f });
        f.layout();
        // The fourth button is below the viewport, over the root
        checkRect(f.button(3).rect(), 0.0f, 220.0f, 192.0f, 40.0f);
        CHECK_FALSE(f.tree.handleInput(move(10.0f, 230.0f)).pointerConsumed);
        CHECK(click(f, 10.0f, 230.0f).empty());
        CHECK(click(f, 10.0f, 110.0f) == std::vector{ pressedEvent(10) });

        // Scrolled to the end, the first is above it and the fourth inside
        f.scroll.setScrollOffset({ 0.0f, 100.0f });
        f.layout();
        checkRect(f.button(0).rect(), 0.0f, 0.0f, 192.0f, 40.0f);
        CHECK_FALSE(f.tree.handleInput(move(10.0f, 20.0f)).pointerConsumed);
        CHECK(click(f, 10.0f, 20.0f).empty());
        CHECK(click(f, 10.0f, 130.0f) == std::vector{ pressedEvent(13) });
    }

    TEST_CASE("a press on a bar never hits a child below it")
    {
        Fixture f{ 5 };
        // A bar is laid beside the viewport, so only content that overflows sideways reaches under it
        f.scroll.setHorizontalScrollMode(ScrollMode::ShowNever);
        f.column.setCustomMinimumSize({ 300.0f, 0.0f });
        f.layout();
        checkRect(f.button(0).rect(), 0.0f, 0.0f, 300.0f, 40.0f);

        CHECK(click(f, 150.0f, 10.0f) == std::vector{ pressedEvent(10) });
        // On the bar, over the same button
        f.tree.handleInput(press(195.0f, 10.0f));
        CHECK(f.scroll.isPressed());
        CHECK_FALSE(f.button(0).isPressed());
        CHECK(f.tree.handleInput(release(195.0f, 10.0f)).events.empty());
        f.tree.handleInput(move(195.0f, 10.0f));
        CHECK(f.scroll.isHovered());
        CHECK_FALSE(f.button(0).isHovered());
    }
}

TEST_SUITE("ui::ScrollContainer follow focus")
{
    TEST_CASE("Tab to a control below the viewport scrolls it into view by the least distance")
    {
        Fixture f{ 5 };
        f.layout();
        // The first two are inside the 100 units
        f.input(tab());
        f.input(tab());
        CHECK(f.button(1).hasFocus());
        checkOffset(f.scroll, 0.0f, 0.0f);

        // The third reaches from 80 to 120: 20 brings its bottom to the viewport's
        f.input(tab());
        CHECK(f.button(2).hasFocus());
        checkOffset(f.scroll, 0.0f, 20.0f);
        checkRect(f.button(2).rect(), 0.0f, 60.0f, 192.0f, 40.0f);
        f.input(tab());
        checkOffset(f.scroll, 0.0f, 60.0f);

        // Back to the third, which is still inside: nothing moves
        f.input(tab(true));
        CHECK(f.button(2).hasFocus());
        checkOffset(f.scroll, 0.0f, 60.0f);
        // And up to the first, above the viewport: its top to the viewport's
        f.input(tab(true));
        f.input(tab(true));
        CHECK(f.button(0).hasFocus());
        checkOffset(f.scroll, 0.0f, 0.0f);
        // Wrapping around to the last
        f.input(tab(true));
        CHECK(f.button(4).hasFocus());
        checkOffset(f.scroll, 0.0f, 100.0f);
    }

    TEST_CASE("follows the focus from the last layout's rectangles when no layout came between")
    {
        Fixture f{ 5 };
        f.layout();
        f.tree.handleInput(tab());
        f.tree.handleInput(tab());
        f.tree.handleInput(tab());
        checkOffset(f.scroll, 0.0f, 20.0f);
        // The fourth's rectangle is still where the layout at offset 0 put it
        f.tree.handleInput(tab());
        CHECK(f.button(3).hasFocus());
        checkOffset(f.scroll, 0.0f, 60.0f);
    }

    TEST_CASE("with followFocus off the focus moves and nothing scrolls")
    {
        Fixture f{ 5 };
        f.scroll.setFollowFocus(false);
        f.layout();
        for (int i = 0; i < 5; ++i)
            f.input(tab());
        CHECK(f.button(4).hasFocus());
        checkOffset(f.scroll, 0.0f, 0.0f);

        // A script still scrolls to it
        f.scroll.ensureVisible(f.button(4));
        checkOffset(f.scroll, 0.0f, 100.0f);
    }

    TEST_CASE("a press on a control that is partly in view scrolls it in")
    {
        Fixture f{ 5 };
        f.layout();
        // The third button shows its upper half
        f.input(press(10.0f, 90.0f));
        CHECK(f.button(2).hasFocus());
        checkOffset(f.scroll, 0.0f, 20.0f);
    }

    TEST_CASE("ensureVisible leaves a control in view alone, covers the viewport with a larger one and ignores others")
    {
        Fixture f{ 2 };
        auto& tall = f.item(300.0f);
        f.item();
        f.layout();
        // 80 + 300 + 40 units of content
        CHECK(f.scroll.maxScrollOffset() == math::Float2{ 0.0f, 320.0f });

        f.scroll.ensureVisible(f.button(0));
        checkOffset(f.scroll, 0.0f, 0.0f);
        // The tall one, from 80 to 380, can't fit: its top comes to the viewport's
        f.scroll.ensureVisible(tall);
        checkOffset(f.scroll, 0.0f, 80.0f);
        f.layout();
        // From the end, its bottom to the viewport's
        f.scroll.setScrollOffset({ 0.0f, 320.0f });
        f.layout();
        f.scroll.ensureVisible(tall);
        checkOffset(f.scroll, 0.0f, 280.0f);
        // While it covers the viewport nothing moves
        f.scroll.setScrollOffset({ 0.0f, 200.0f });
        f.layout();
        f.scroll.ensureVisible(tall);
        checkOffset(f.scroll, 0.0f, 200.0f);

        // A control that is not below the container, and the container itself
        auto& outside = f.tree.root().emplaceChild<Control>();
        outside.setOffsets({ 0.0f, 500.0f, 10.0f, 510.0f });
        f.layout();
        f.scroll.ensureVisible(outside);
        f.scroll.ensureVisible(f.scroll);
        checkOffset(f.scroll, 0.0f, 200.0f);
    }

    TEST_CASE("ensureVisible before the first layout keeps the offset that was set")
    {
        Fixture f{ 5 };
        f.scroll.setScrollOffset({ 0.0f, 60.0f });
        f.scroll.ensureVisible(f.button(0));
        checkOffset(f.scroll, 0.0f, 60.0f);
    }

    TEST_CASE("ensureVisible waits for the layout that places a control added since the last")
    {
        Fixture f{ 5 };
        // Away from the tree's top, where an empty rectangle would lie above the viewport
        f.scroll.setOffsets({ 0.0f, 50.0f, 200.0f, 150.0f });
        f.scroll.setScrollOffset({ 0.0f, 60.0f });
        f.layout();
        auto& added = f.item();
        f.scroll.ensureVisible(added);
        checkOffset(f.scroll, 0.0f, 60.0f);
        f.layout();
        // 240 units of content now, the new one from 200 to 240
        f.scroll.ensureVisible(added);
        checkOffset(f.scroll, 0.0f, 140.0f);
    }

    TEST_CASE("nested containers each follow the focus")
    {
        Fixture f;
        f.column.emplaceChild<Control>().setCustomMinimumSize({ 50.0f, 150.0f });
        auto& inner = f.column.emplaceChild<ScrollContainer>();
        inner.setCustomMinimumSize({ 100.0f, 80.0f });
        auto& list = inner.emplaceChild<Column>();
        for (int i = 0; i < 4; ++i)
            list.emplaceChild<Button>().setCustomMinimumSize({ 50.0f, 40.0f });
        f.layout();

        // The first button is at 150 to 190 of the outer content: the outer one scrolls 90, the inner one not
        f.input(tab());
        CHECK(list.children()[0]->hasFocus());
        checkOffset(f.scroll, 0.0f, 90.0f);
        checkOffset(inner, 0.0f, 0.0f);
        // The third is below the inner viewport: the inner one scrolls 40, and the outer one to where the last
        // layout had it, 40 lower than the inner scroll leaves it
        f.input(tab());
        f.input(tab());
        CHECK(list.children()[2]->hasFocus());
        checkOffset(inner, 0.0f, 40.0f);
        checkOffset(f.scroll, 0.0f, 130.0f);
        // The rectangles settle at the next layout
        checkRect(list.children()[2]->rect(), 0.0f, 60.0f, 184.0f, 40.0f);
    }

    TEST_CASE("setFocus from a script does not scroll")
    {
        Fixture f{ 5 };
        f.layout();
        f.tree.setFocus(&f.button(4));
        f.input(InputFrame{});
        CHECK(f.button(4).hasFocus());
        checkOffset(f.scroll, 0.0f, 0.0f);
    }
}

TEST_SUITE("ui::ScrollContainer drawing")
{
    TEST_CASE("draws its panel, its children cut to the viewport, then its bars")
    {
        Fixture f;
        const StyleBox panel = FlatStyleBox{ .fillColor = { 0.1f, 0.2f, 0.3f, 1.0f } };
        f.scroll.themeOverrides()[ControlState::Normal].styleBoxes["panel"] = panel;
        auto& content = f.scroll.emplaceChild<Box>();
        content.setCustomMinimumSize({ 400.0f, 300.0f });
        f.column.setVisible(false);
        f.layout();

        const DrawList list = f.drawn();
        REQUIRE(list.commands().size() == 10);
        // The container's own clip and its panel, behind the viewport only
        checkRect(as<PushClip>(list.commands()[0]).rect, 0.0f, 0.0f, 200.0f, 100.0f);
        const auto& drawnPanel = as<DrawStyleBox>(list.commands()[1]);
        checkRect(drawnPanel.rect, 0.0f, 0.0f, 192.0f, 92.0f);
        CHECK(drawnPanel.box == panel);
        // The child, between the viewport's clip and its end
        checkRect(as<PushClip>(list.commands()[2]).rect, 0.0f, 0.0f, 192.0f, 92.0f);
        checkRect(as<DrawStyleBox>(list.commands()[3]).rect, 0.0f, 0.0f, 400.0f, 300.0f);
        as<PopClip>(list.commands()[4]);
        // The bars, outside that clip: the horizontal one's track and grabber, then the vertical one's
        const auto& horizontalTrack = as<DrawStyleBox>(list.commands()[5]);
        checkRect(horizontalTrack.rect, 0.0f, 92.0f, 192.0f, 8.0f);
        CHECK(horizontalTrack.box == defaultBar("scroll"));
        const auto& horizontalGrabber = as<DrawStyleBox>(list.commands()[6]);
        checkRect(horizontalGrabber.rect, 0.0f, 92.0f, 92.16f, 8.0f);
        CHECK(horizontalGrabber.box == defaultBar("grabber"));
        checkRect(as<DrawStyleBox>(list.commands()[7]).rect, 192.0f, 0.0f, 8.0f, 92.0f);
        checkRect(as<DrawStyleBox>(list.commands()[8]).rect, 192.0f, 0.0f, 8.0f, 28.213333f);
        as<PopClip>(list.commands()[9]);
    }

    TEST_CASE("draws no panel without one in a theme and no bar that doesn't show")
    {
        Fixture f{ 2 };
        f.layout();
        // Two Buttons of the default theme: a style box each, cut to the viewport, which is the whole rectangle
        const DrawList list = f.drawn();
        REQUIRE(list.commands().size() == 4);
        checkRect(as<PushClip>(list.commands()[0]).rect, 0.0f, 0.0f, 200.0f, 100.0f);
        as<DrawStyleBox>(list.commands()[1]);
        as<DrawStyleBox>(list.commands()[2]);
        as<PopClip>(list.commands()[3]);
    }

    TEST_CASE("highlights the grabber under the pointer and shows the one being dragged as pressed")
    {
        Fixture f{ 5 };
        f.column.setVisible(false);
        f.scroll.emplaceChild<Control>().setCustomMinimumSize({ 50.0f, 200.0f });
        f.layout();
        const auto grabberBox = [&] {
            // The container's clip, the viewport's and its end, the track, the grabber, the end
            const DrawList list = f.drawn();
            REQUIRE(list.commands().size() == 6);
            return as<DrawStyleBox>(list.commands()[4]).box;
        };
        CHECK(grabberBox() == defaultBar("grabber"));

        // Over the grabber, then over the track below it, then off the container
        f.input(move(195.0f, 10.0f));
        CHECK(grabberBox() == defaultBar("grabberHighlight"));
        f.input(move(195.0f, 80.0f));
        CHECK(grabberBox() == defaultBar("grabber"));
        f.input(move(195.0f, 10.0f));
        f.input(move(500.0f, 500.0f));
        CHECK(grabberBox() == defaultBar("grabber"));

        // Dragged, wherever the pointer goes, until the release
        f.input(press(195.0f, 10.0f));
        CHECK(grabberBox() == defaultBar("grabberPressed"));
        f.input(hold(500.0f, 30.0f));
        CHECK(grabberBox() == defaultBar("grabberPressed"));
        f.input(release(500.0f, 30.0f));
        CHECK(grabberBox() == defaultBar("grabber"));

        // A drag the tree ends without a release (the cursor left the target) is over too
        f.input(press(195.0f, 30.0f));
        CHECK(grabberBox() == defaultBar("grabberPressed"));
        f.input(InputFrame{});
        CHECK(grabberBox() == defaultBar("grabber"));
    }

    TEST_CASE("a game theme's ScrollBar entry restyles the bars, and what it lacks is the default theme's")
    {
        Fixture f{ 5 };
        f.column.setVisible(false);
        f.scroll.emplaceChild<Control>().setCustomMinimumSize({ 50.0f, 200.0f });
        const StyleBox track = FlatStyleBox{ .fillColor = { 1.0f, 0.0f, 0.0f, 1.0f } };
        const StyleBox grabber = FlatStyleBox{ .fillColor = { 0.0f, 1.0f, 0.0f, 1.0f } };
        Theme theme;
        ThemeProperties& bar = theme.entries["ScrollBar"].properties[ControlState::Normal];
        bar.styleBoxes["scroll"] = track;
        bar.styleBoxes["grabber"] = grabber;
        bar.constants["scrollBarWidth"] = 20.0f;
        bar.constants["scrollStep"] = 10.0f;
        // An entry for the container's own type styles the container, not its bars
        theme.entries["ScrollContainer"].properties[ControlState::Normal].styleBoxes["grabber"] = FlatStyleBox{};
        f.tree.root().setTheme(ready(std::move(theme)));
        f.layout();

        checkRect(f.scroll.verticalScrollBar().track(), 180.0f, 0.0f, 20.0f, 100.0f);
        checkRect(f.scroll.childClip(), 0.0f, 0.0f, 180.0f, 100.0f);
        DrawList list = f.drawn();
        // The container's clip, the viewport's and its end, the track, the grabber, the end
        REQUIRE(list.commands().size() == 6);
        CHECK(as<DrawStyleBox>(list.commands()[3]).box == track);
        CHECK(as<DrawStyleBox>(list.commands()[4]).box == grabber);

        f.input(wheel(10.0f, 10.0f, { 0.0f, -1.0f }));
        checkOffset(f.scroll, 0.0f, 10.0f);

        // The theme has no grabberHighlight: the lookup by type name falls back to the default theme's
        f.input(move(190.0f, 10.0f));
        list = f.drawn();
        CHECK(as<DrawStyleBox>(list.commands()[4]).box == defaultBar("grabberHighlight"));

        // An override on the container itself comes before both
        const StyleBox own = FlatStyleBox{ .fillColor = { 0.0f, 0.0f, 1.0f, 1.0f } };
        f.scroll.themeOverrides()[ControlState::Normal].styleBoxes["grabberHighlight"] = own;
        list = f.drawn();
        CHECK(as<DrawStyleBox>(list.commands()[4]).box == own);
    }
}

TEST_SUITE("ui::ScrollContainer registration")
{
    TEST_CASE("is created by name with its scroll modes and followFocus as fields")
    {
        reflect::TypeRegistry types;
        REQUIRE(registerControls(types).has_value());
        auto created = createControl(types, "ScrollContainer");
        REQUIRE(created.has_value());
        auto* scroll = dynamic_cast<ScrollContainer*>(created->get());
        REQUIRE(scroll != nullptr);
        CHECK(scroll->mouseFilter() == MouseFilter::Stop);
        CHECK(scroll->clipChildren());

        const reflect::TypeInfo* info = types.find("ScrollContainer");
        REQUIRE(info != nullptr);
        REQUIRE(info->setText(scroll, "horizontalScrollMode", "Disabled").has_value());
        REQUIRE(info->setText(scroll, "verticalScrollMode", "ShowAlways").has_value());
        REQUIRE(info->setText(scroll, "followFocus", "false").has_value());
        CHECK(scroll->horizontalScrollMode() == ScrollMode::Disabled);
        CHECK(scroll->verticalScrollMode() == ScrollMode::ShowAlways);
        CHECK_FALSE(scroll->followFocus());
        CHECK_FALSE(info->setText(scroll, "verticalScrollMode", "Sometimes").has_value());
        // The scroll offset is run-time state, not a field
        CHECK(info->findField("scrollOffset") == nullptr);
    }
}
