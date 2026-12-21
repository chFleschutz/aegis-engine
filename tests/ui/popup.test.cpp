#include <doctest/doctest.h>

import std;
import aegis.math;
import aegis.ui;

namespace
{
using namespace aegis;
using namespace aegis::ui;

constexpr ControlId rootId{ 1 };
constexpr math::Float2 targetSize{ 800.0f, 600.0f };

// A tree whose UI units are pixels, its root with a control ID
auto makeTree() -> ControlTree
{
    ControlTree tree{ ScaleSettings{ .mode = ScaleMode::Dpi } };
    tree.root().setId(rootId);
    return tree;
}

// Places `control` at (x, y) with a size of (width, height), below its parent's top left corner, and gives it `id`
template<std::derived_from<Control> T>
auto placed(T& control, std::uint64_t id, float x, float y, float width, float height) -> T&
{
    control.setId(ControlId{ id });
    control.setOffsets({ x, y, x + width, y + height });
    return control;
}

void layout(ControlTree& tree)
{
    tree.layout(targetSize);
}

auto rect(float x, float y, float width, float height) -> Rect
{
    return Rect{ .position = { x, y }, .size = { width, height } };
}

void checkRect(const Rect& actual, float x, float y, float width, float height)
{
    CHECK(actual.position.x == doctest::Approx(x));
    CHECK(actual.position.y == doctest::Approx(y));
    CHECK(actual.size.x == doctest::Approx(width));
    CHECK(actual.size.y == doctest::Approx(height));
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

auto keys(InputKey pressed, bool shift = false) -> InputFrame
{
    return { .keysPressed = pressed, .shiftDown = shift };
}

auto wheel(float x, float y, math::Float2 steps) -> InputFrame
{
    InputFrame frame = move(x, y);
    frame.wheel = steps;
    return frame;
}

// Presses and releases the primary button at (x, y), returning the release's events after the press's
auto click(ControlTree& tree, float x, float y) -> std::vector<ControlEvent>
{
    std::vector<ControlEvent> events = tree.handleInput(press(x, y)).events;
    std::ranges::copy(tree.handleInput(release(x, y)).events, std::back_inserter(events));
    return events;
}

auto pressedEvent(std::uint64_t id) -> ControlEvent
{
    return { .control = ControlId{ id }, .kind = ControlEventKind::Pressed };
}

template<class Command>
auto as(const DrawCommand& command) -> const Command&
{
    REQUIRE(std::holds_alternative<Command>(command));
    return std::get<Command>(command);
}

// A hit target of focus mode All that records the pointer hooks it gets, and runs `onPress` on a press
class Probe : public Control
{
public:
    Probe()
    {
        setMouseFilter(MouseFilter::Stop);
        setFocusMode(FocusMode::All);
    }

    bool text{ false }; // takesText()
    std::function<void()> onPress;

    std::uint32_t presses{ 0 };
    std::vector<math::Float2> drags;
    std::vector<bool> releases; // Whether the pointer was over it, per release

    [[nodiscard]] auto takesText() const -> bool override { return text; }

protected:
    void pointerPressed(math::Float2 /*position*/, std::uint32_t /*clicks*/, InputModifiers /*modifiers*/, InputResponse& /*response*/) override
    {
        ++presses;
        if (onPress)
            onPress();
    }
    void pointerDragged(math::Float2 position, InputResponse& /*response*/) override { drags.push_back(position); }
    void pointerReleased(bool over, InputResponse& /*response*/) override { releases.push_back(over); }
};

// A control that keeps the events its internal children send it
class Owner : public Control
{
public:
    std::vector<ControlEvent> received;

protected:
    void internalEvent(const ControlEvent& event, InputResponse& /*response*/) override { received.push_back(event); }
};

// A tree with a Button (ID 2, at 10, 30, 100 x 120) under where its popup opens: the popup (ID 3) is a child of the
// root, 100 x 60 with two Probes (IDs 4 and 5) side by side, and opens below the anchor (10, 10, 100 x 20), over the
// Button's top half
struct Fixture
{
    ControlTree tree = makeTree();
    Button& below;
    Popup& popup;
    Probe& first;
    Probe& second;

    Fixture() :
        below{ placed(tree.root().emplaceChild<Button>("Below"), 2, 10.0f, 30.0f, 100.0f, 120.0f) },
        popup{ tree.root().emplaceChild<Popup>() },
        first{ popup.emplaceChild<Probe>() },
        second{ popup.emplaceChild<Probe>() }
    {
        popup.setId(ControlId{ 3 });
        popup.setCustomMinimumSize({ 100.0f, 60.0f });
        placed(first, 4, 0.0f, 0.0f, 50.0f, 60.0f);
        placed(second, 5, 50.0f, 0.0f, 50.0f, 60.0f);
        layout(tree);
    }

    void open()
    {
        popup.open(anchor());
        layout(tree);
    }

    static auto anchor() -> Rect { return rect(10.0f, 10.0f, 100.0f, 20.0f); }
};
}

TEST_SUITE("ui::popupRect")
{
    const Rect bounds = rect(0.0f, 0.0f, 800.0f, 600.0f);

    TEST_CASE("puts a popup below its anchor with their left edges aligned")
    {
        checkRect(popupRect(rect(100.0f, 50.0f, 80.0f, 20.0f), { 120.0f, 200.0f }, bounds), 100.0f, 70.0f, 120.0f, 200.0f);
    }

    TEST_CASE("puts a popup that doesn't fit below above its anchor")
    {
        checkRect(popupRect(rect(100.0f, 500.0f, 80.0f, 20.0f), { 120.0f, 200.0f }, bounds), 100.0f, 300.0f, 120.0f, 200.0f);
    }

    TEST_CASE("cuts a popup that fits neither below nor above to the side with more room")
    {
        // 380 below, 200 above
        checkRect(popupRect(rect(100.0f, 200.0f, 80.0f, 20.0f), { 120.0f, 500.0f }, bounds), 100.0f, 220.0f, 120.0f, 380.0f);
        // 180 below, 400 above
        checkRect(popupRect(rect(100.0f, 400.0f, 80.0f, 20.0f), { 120.0f, 500.0f }, bounds), 100.0f, 0.0f, 120.0f, 400.0f);
    }

    TEST_CASE("keeps a popup inside the bounds at both sides")
    {
        checkRect(popupRect(rect(-30.0f, 50.0f, 80.0f, 20.0f), { 120.0f, 100.0f }, bounds), 0.0f, 70.0f, 120.0f, 100.0f);
        checkRect(popupRect(rect(750.0f, 50.0f, 80.0f, 20.0f), { 120.0f, 100.0f }, bounds), 680.0f, 70.0f, 120.0f, 100.0f);
        // Wider than the bounds: their width
        checkRect(popupRect(rect(300.0f, 50.0f, 80.0f, 20.0f), { 900.0f, 100.0f }, bounds), 0.0f, 70.0f, 800.0f, 100.0f);
    }
}

TEST_SUITE("ui::Popup")
{
    TEST_CASE("an open popup is laid out at its anchor, as wide as it at least")
    {
        Fixture fixture;
        CHECK_FALSE(fixture.popup.isOpen());
        fixture.popup.open(rect(10.0f, 10.0f, 300.0f, 20.0f));
        CHECK(fixture.popup.isOpen());
        layout(fixture.tree);
        checkRect(fixture.popup.rect(), 10.0f, 30.0f, 300.0f, 60.0f);
        // Its children by their anchors and offsets, within it
        checkRect(fixture.second.rect(), 60.0f, 30.0f, 50.0f, 60.0f);

        // Its minimum size is its largest child's without a custom one
        fixture.popup.setCustomMinimumSize({});
        fixture.first.setCustomMinimumSize({ 40.0f, 90.0f });
        fixture.popup.open(rect(10.0f, 10.0f, 20.0f, 20.0f));
        layout(fixture.tree);
        checkRect(fixture.popup.rect(), 10.0f, 30.0f, 40.0f, 90.0f);
    }

    TEST_CASE("an invisible popup doesn't open")
    {
        Fixture fixture;
        fixture.popup.setVisible(false);
        fixture.popup.open(Fixture::anchor());
        CHECK_FALSE(fixture.popup.isOpen());
    }

    TEST_CASE("a popup takes no space in a Column, open or closed")
    {
        ControlTree tree = makeTree();
        auto& column = tree.root().emplaceChild<Column>();
        column.emplaceChild<Box>().setCustomMinimumSize({ 50.0f, 20.0f });
        auto& popup = column.emplaceChild<Popup>();
        popup.setCustomMinimumSize({ 200.0f, 100.0f });
        auto& after = column.emplaceChild<Box>();
        after.setCustomMinimumSize({ 50.0f, 20.0f });
        layout(tree);
        CHECK(column.minimumSize() == math::Float2{ 50.0f, 40.0f });
        checkRect(after.rect(), 0.0f, 20.0f, 50.0f, 20.0f);

        popup.open(rect(0.0f, 0.0f, 50.0f, 20.0f));
        layout(tree);
        CHECK(column.minimumSize() == math::Float2{ 50.0f, 40.0f });
        checkRect(after.rect(), 0.0f, 20.0f, 50.0f, 20.0f);
        checkRect(popup.rect(), 0.0f, 20.0f, 200.0f, 100.0f);
    }

    TEST_CASE("a closed popup is neither drawn nor hit")
    {
        Fixture fixture;
        DrawList list;
        fixture.tree.draw(list);
        // The Button's alone: no popup's clip
        CHECK(std::ranges::none_of(list.commands(), [](const DrawCommand& command) { return std::holds_alternative<PushClip>(command); }));
        CHECK(click(fixture.tree, 30.0f, 50.0f) == std::vector{ pressedEvent(2) });
        CHECK(fixture.first.presses == 0);
    }

    TEST_CASE("an open popup in a clipping ScrollContainer draws unclipped after the whole tree")
    {
        ControlTree tree = makeTree();
        auto& scroll = tree.root().emplaceChild<ScrollContainer>();
        scroll.setOffsets({ 0.0f, 0.0f, 200.0f, 100.0f });
        auto& content = scroll.emplaceChild<Column>();
        auto& opener = content.emplaceChild<Probe>();
        opener.setCustomMinimumSize({ 200.0f, 400.0f });
        auto& popup = content.emplaceChild<Popup>();
        popup.setCustomMinimumSize({ 300.0f, 250.0f });
        auto& inside = popup.emplaceChild<Box>();
        inside.setAnchors(AnchorPreset::FullRect);
        auto& after = tree.root().emplaceChild<Box>();
        placed(after, 9, 400.0f, 400.0f, 10.0f, 10.0f);
        layout(tree);

        popup.open(rect(0.0f, 80.0f, 200.0f, 20.0f));
        layout(tree);
        checkRect(popup.rect(), 0.0f, 100.0f, 300.0f, 250.0f);
        checkRect(inside.rect(), 0.0f, 100.0f, 300.0f, 250.0f);

        DrawList list;
        tree.draw(list);
        const auto commands = list.commands();
        // The ScrollContainer's clip, the Box after it, then the popup cut to its own rectangle alone
        REQUIRE(commands.size() >= 5);
        const std::size_t last = commands.size();
        checkRect(as<PushClip>(commands[last - 4]).rect, 0.0f, 100.0f, 300.0f, 250.0f);
        checkRect(as<DrawStyleBox>(commands[last - 3]).rect, 0.0f, 100.0f, 300.0f, 250.0f); // Its panel
        checkRect(as<DrawStyleBox>(commands[last - 2]).rect, 0.0f, 100.0f, 300.0f, 250.0f); // The Box in it
        static_cast<void>(as<PopClip>(commands[last - 1]));
        checkRect(as<DrawStyleBox>(commands[last - 5]).rect, 400.0f, 400.0f, 10.0f, 10.0f);
        // Within the ScrollContainer's clip nothing of the popup's
        const auto clipEnd = std::ranges::find_if(commands, [](const DrawCommand& command) { return std::holds_alternative<PopClip>(command); });
        CHECK(std::count_if(commands.begin(), clipEnd, [](const DrawCommand& command) { return std::holds_alternative<DrawStyleBox>(command); }) == 0);

        // It is hit where the ScrollContainer's viewport doesn't reach
        static_cast<void>(tree.handleInput(move(250.0f, 300.0f)));
        CHECK(popup.isHovered());
    }

    TEST_CASE("a popup in a ScrollContainer takes the focus and the wheel without scrolling it")
    {
        ControlTree tree = makeTree();
        auto& scroll = tree.root().emplaceChild<ScrollContainer>();
        scroll.setOffsets({ 0.0f, 0.0f, 200.0f, 100.0f });
        auto& content = scroll.emplaceChild<Column>();
        content.emplaceChild<Box>().setCustomMinimumSize({ 200.0f, 400.0f });
        auto& popup = content.emplaceChild<Popup>();
        auto& probe = popup.emplaceChild<Probe>();
        probe.setCustomMinimumSize({ 100.0f, 100.0f });
        layout(tree);

        popup.open(rect(0.0f, 300.0f, 100.0f, 20.0f));
        layout(tree);
        CHECK(probe.hasFocus());
        // Tab tells the focused control's ancestors up to the popup, not the ScrollContainer
        tree.setFocus(nullptr);
        static_cast<void>(tree.handleInput(keys(InputKey::Tab)));
        CHECK(probe.hasFocus());
        static_cast<void>(tree.handleInput(wheel(50.0f, 350.0f, { 0.0f, -1.0f })));
        layout(tree);
        CHECK(scroll.scrollOffset() == math::Float2{});
    }

    TEST_CASE("a press outside a popup closes it and presses nothing")
    {
        Fixture fixture;
        fixture.open();
        CHECK(fixture.first.hasFocus());

        // Over the Button, below the popup
        const InputResult pressed = fixture.tree.handleInput(press(60.0f, 120.0f));
        CHECK(pressed.pointerConsumed);
        CHECK(pressed.events.empty());
        CHECK_FALSE(fixture.popup.isOpen());
        CHECK_FALSE(fixture.below.isPressed());
        CHECK(fixture.tree.handleInput(release(60.0f, 120.0f)).events.empty());
        CHECK(fixture.first.presses == 0);

        // Closed, it lets the Button be pressed again
        CHECK(click(fixture.tree, 60.0f, 120.0f) == std::vector{ pressedEvent(2) });
    }

    TEST_CASE("a press inside a popup presses its control and leaves it open")
    {
        Fixture fixture;
        fixture.open();
        static_cast<void>(click(fixture.tree, 80.0f, 50.0f));
        CHECK(fixture.second.presses == 1);
        CHECK(fixture.second.hasFocus());
        CHECK(fixture.popup.isOpen());
        // Over the Button but inside the popup: the popup's
        CHECK_FALSE(fixture.below.isHovered());
    }

    TEST_CASE("a press outside two popups but inside the lower closes only the topmost")
    {
        Fixture fixture;
        auto& top = fixture.tree.root().emplaceChild<Popup>();
        top.setCustomMinimumSize({ 100.0f, 100.0f });
        fixture.open();
        top.open(rect(400.0f, 10.0f, 100.0f, 20.0f));
        layout(fixture.tree);

        CHECK(fixture.tree.handleInput(press(30.0f, 50.0f)).events.empty());
        CHECK(fixture.popup.isOpen());
        CHECK_FALSE(top.isOpen());
        CHECK(fixture.first.presses == 0);

        // Outside both
        static_cast<void>(fixture.tree.handleInput(release(30.0f, 50.0f)));
        top.open(rect(400.0f, 10.0f, 100.0f, 20.0f));
        layout(fixture.tree);
        static_cast<void>(fixture.tree.handleInput(press(700.0f, 500.0f)));
        CHECK_FALSE(fixture.popup.isOpen());
        CHECK_FALSE(top.isOpen());
    }

    TEST_CASE("Escape closes only the topmost of two open popups, with no Cancel")
    {
        Fixture fixture;
        fixture.tree.setModal(true);
        auto& top = fixture.tree.root().emplaceChild<Popup>();
        top.setCustomMinimumSize({ 100.0f, 100.0f });
        fixture.open();
        top.open(rect(400.0f, 10.0f, 100.0f, 20.0f));
        layout(fixture.tree);

        const InputResult first = fixture.tree.handleInput(keys(InputKey::Escape));
        CHECK(first.events.empty());
        CHECK(first.keyboardConsumed);
        CHECK_FALSE(top.isOpen());
        CHECK(fixture.popup.isOpen());

        CHECK(fixture.tree.handleInput(keys(InputKey::Escape)).events.empty());
        CHECK_FALSE(fixture.popup.isOpen());
        // With none open, the modal tree cancels
        CHECK(fixture.tree.handleInput(keys(InputKey::Escape)).events == std::vector{ ControlEvent{ .control = rootId, .kind = ControlEventKind::Cancel } });
    }

    TEST_CASE("an open popup takes the pointer and the keyboard of a tree that isn't modal")
    {
        Fixture fixture;
        CHECK_FALSE(fixture.tree.handleInput(move(700.0f, 500.0f)).pointerConsumed);
        fixture.open();
        const InputResult result = fixture.tree.handleInput(move(700.0f, 500.0f));
        CHECK(result.pointerConsumed);
        CHECK(result.keyboardConsumed);
        // Escape closes it and is consumed
        CHECK(fixture.tree.handleInput(keys(InputKey::Escape)).keyboardConsumed);
        CHECK_FALSE(fixture.popup.isOpen());
    }

    TEST_CASE("opening a popup moves the focus into it and closing gives it back")
    {
        Fixture fixture;
        fixture.below.setFocusMode(FocusMode::All);
        fixture.tree.setFocus(&fixture.below);
        fixture.first.setFocusMode(FocusMode::Click); // Not focused on opening: the first of focus mode All is
        fixture.open();
        CHECK(fixture.second.hasFocus());
        CHECK_FALSE(fixture.below.hasFocus());

        fixture.popup.close();
        layout(fixture.tree);
        CHECK(fixture.below.hasFocus());
        CHECK(fixture.tree.focused() == &fixture.below);
    }

    TEST_CASE("a popup without a control of focus mode All leaves the focus where it was")
    {
        Fixture fixture;
        fixture.below.setFocusMode(FocusMode::All);
        fixture.tree.setFocus(&fixture.below);
        fixture.first.setFocusMode(FocusMode::None);
        fixture.second.setFocusMode(FocusMode::None);
        fixture.open();
        CHECK(fixture.below.hasFocus());
        static_cast<void>(fixture.tree.handleInput(keys(InputKey::Escape)));
        CHECK(fixture.below.hasFocus());
    }

    TEST_CASE("the focus goes back to nothing when the control that had it can't take it")
    {
        Fixture fixture;
        fixture.below.setFocusMode(FocusMode::All);
        fixture.tree.setFocus(&fixture.below);
        fixture.open();
        fixture.below.setDisabled(true);
        static_cast<void>(fixture.tree.handleInput(press(700.0f, 500.0f)));
        CHECK(fixture.tree.focused() == nullptr);
    }

    TEST_CASE("Tab cycles within the topmost popup")
    {
        Fixture fixture;
        fixture.below.setFocusMode(FocusMode::All);
        fixture.open();
        CHECK(fixture.first.hasFocus());
        static_cast<void>(fixture.tree.handleInput(keys(InputKey::Tab)));
        CHECK(fixture.second.hasFocus());
        static_cast<void>(fixture.tree.handleInput(keys(InputKey::Tab)));
        CHECK(fixture.first.hasFocus());
        static_cast<void>(fixture.tree.handleInput(keys(InputKey::Tab, true)));
        CHECK(fixture.second.hasFocus());
        CHECK_FALSE(fixture.below.hasFocus());
    }

    TEST_CASE("Escape drops a text field's focus in the popup before it closes the popup")
    {
        Fixture fixture;
        fixture.first.text = true;
        fixture.open();
        CHECK(fixture.first.hasFocus());

        CHECK(fixture.tree.handleInput(keys(InputKey::Escape)).textFocus);
        CHECK(fixture.popup.isOpen());
        CHECK(fixture.tree.focused() == nullptr);
        static_cast<void>(fixture.tree.handleInput(keys(InputKey::Escape)));
        CHECK_FALSE(fixture.popup.isOpen());
    }

    TEST_CASE("Escape closes a popup over a text field that keeps its focus")
    {
        Fixture fixture;
        auto& field = placed(fixture.tree.root().emplaceChild<Probe>(), 6, 300.0f, 300.0f, 100.0f, 20.0f);
        field.text = true;
        fixture.first.setFocusMode(FocusMode::None);
        fixture.second.setFocusMode(FocusMode::None);
        fixture.tree.setFocus(&field);
        fixture.open();

        CHECK(fixture.tree.handleInput(keys(InputKey::Escape)).textFocus);
        CHECK_FALSE(fixture.popup.isOpen());
        CHECK(field.hasFocus());
    }

    TEST_CASE("a press held when a popup opens keeps its drags and its release")
    {
        Fixture fixture;
        auto& opener = placed(fixture.tree.root().emplaceChild<Probe>(), 6, 10.0f, 10.0f, 100.0f, 20.0f);
        opener.onPress = [&fixture] { fixture.popup.open(Fixture::anchor()); };
        layout(fixture.tree);

        static_cast<void>(fixture.tree.handleInput(press(20.0f, 20.0f)));
        CHECK(fixture.popup.isOpen());
        layout(fixture.tree);
        // Over the popup's first Probe
        const InputResult dragged = fixture.tree.handleInput(hold(20.0f, 50.0f));
        CHECK(dragged.pointerConsumed);
        CHECK(opener.isPressed());
        static_cast<void>(fixture.tree.handleInput(release(20.0f, 50.0f)));
        CHECK(opener.drags.size() == 3); // The press's frame, the drag's and the release's
        CHECK(opener.drags.back() == math::Float2{ 20.0f, 50.0f });
        CHECK(opener.releases == std::vector{ false });
        CHECK(fixture.first.presses == 0);
        CHECK(fixture.first.releases.empty());
        CHECK(fixture.popup.isOpen());
    }

    TEST_CASE("an open popup closes when it or an ancestor is hidden, disabled or removed")
    {
        SUBCASE("hidden")
        {
            Fixture fixture;
            fixture.open();
            fixture.popup.setVisible(false);
            layout(fixture.tree);
            CHECK_FALSE(fixture.popup.isOpen());
        }
        SUBCASE("its parent disabled")
        {
            Fixture fixture;
            fixture.open();
            fixture.tree.root().setDisabled(true);
            static_cast<void>(fixture.tree.handleInput(move(0.0f, 0.0f)));
            CHECK_FALSE(fixture.popup.isOpen());
        }
        SUBCASE("removed")
        {
            Fixture fixture;
            fixture.below.setFocusMode(FocusMode::All);
            fixture.tree.setFocus(&fixture.below);
            fixture.open();
            CHECK(fixture.first.hasFocus());
            std::unique_ptr<Control> removed = fixture.tree.root().removeChild(fixture.popup);
            CHECK_FALSE(fixture.popup.isOpen());
            layout(fixture.tree);
            // The focus was in it: it goes back
            CHECK(fixture.below.hasFocus());
            // And a press now presses the Button below
            CHECK(click(fixture.tree, 60.0f, 50.0f) == std::vector{ pressedEvent(2) });
        }
    }

    TEST_CASE("a popup opened since the last layout is hit where it shows")
    {
        Fixture fixture;
        fixture.popup.open(Fixture::anchor());
        static_cast<void>(click(fixture.tree, 30.0f, 50.0f));
        CHECK(fixture.popup.isOpen());
        CHECK(fixture.first.presses == 1);
        checkRect(fixture.popup.rect(), 10.0f, 30.0f, 100.0f, 60.0f);
    }

    TEST_CASE("Escape after a hook removed the topmost popup closes the one below")
    {
        Fixture fixture;
        auto& top = fixture.tree.root().emplaceChild<Popup>();
        auto& remover = top.emplaceChild<Probe>();
        remover.setCustomMinimumSize({ 100.0f, 100.0f });
        std::unique_ptr<Control> removed;
        remover.onPress = [&] { removed = fixture.tree.root().removeChild(top); };
        fixture.open();
        top.open(rect(400.0f, 10.0f, 100.0f, 20.0f));
        layout(fixture.tree);

        InputFrame frame = press(450.0f, 50.0f);
        frame.keysPressed = InputKey::Escape;
        static_cast<void>(fixture.tree.handleInput(frame));
        REQUIRE(removed != nullptr);
        CHECK(remover.presses == 1);
        CHECK_FALSE(top.isOpen());
        CHECK_FALSE(fixture.popup.isOpen());
    }

    TEST_CASE("open popups draw in the order the tree saw them open")
    {
        Fixture fixture;
        auto& earlier = fixture.tree.root().emplaceChild<Popup>(); // After the fixture's in tree order
        earlier.setCustomMinimumSize({ 30.0f, 30.0f });
        earlier.open(rect(500.0f, 10.0f, 30.0f, 20.0f));
        layout(fixture.tree);
        fixture.open();

        DrawList list;
        fixture.tree.draw(list);
        std::vector<Rect> clips;
        for (const DrawCommand& command : list.commands())
        {
            if (const auto* clip = std::get_if<PushClip>(&command))
                clips.push_back(clip->rect);
        }
        REQUIRE(clips.size() == 2);
        checkRect(clips[0], 500.0f, 30.0f, 30.0f, 30.0f);
        checkRect(clips[1], 10.0f, 30.0f, 100.0f, 60.0f);
    }
}

TEST_SUITE("ui::Control internal children")
{
    TEST_CASE("an internal child is laid out, drawn, hit and focused like a child, but no child")
    {
        ControlTree tree = makeTree();
        auto& owner = placed(tree.root().emplaceChild<Owner>(), 2, 100.0f, 100.0f, 200.0f, 100.0f);
        owner.setName("Owner");
        auto& child = placed(owner.emplaceChild<Box>(), 3, 0.0f, 0.0f, 50.0f, 50.0f);
        auto& internal = placed(owner.addInternalChild(std::make_unique<Probe>()), 4, 10.0f, 10.0f, 50.0f, 50.0f);
        internal.setName("Part");
        layout(tree);

        CHECK(internal.parent() == &owner);
        CHECK(internal.isInternal());
        CHECK_FALSE(child.isInternal());
        CHECK(owner.children().size() == 1);
        REQUIRE(owner.internalChildren().size() == 1);
        CHECK(owner.internalChildren()[0].get() == &internal);
        CHECK(tree.find(ControlId{ 4 }) == nullptr);
        CHECK(tree.find("Owner/Part") == nullptr);
        CHECK(tree.find("Owner") == &owner);

        // Laid out by its anchors and offsets in its owner
        checkRect(internal.rect(), 110.0f, 110.0f, 50.0f, 50.0f);
        // Drawn after its owner's children, so on top: an internal Box beside the Probe draws after the child Box
        auto& drawn = placed(owner.addInternalChild(std::make_unique<Box>()), 5, 150.0f, 0.0f, 40.0f, 40.0f);
        static_cast<void>(drawn);
        layout(tree);
        DrawList list;
        tree.draw(list);
        REQUIRE(list.commands().size() == 2);
        checkRect(as<DrawStyleBox>(list.commands()[0]).rect, 100.0f, 100.0f, 50.0f, 50.0f);
        checkRect(as<DrawStyleBox>(list.commands()[1]).rect, 250.0f, 100.0f, 40.0f, 40.0f);
        // Hit over the Box, as it is drawn last, and focused by the press
        static_cast<void>(tree.handleInput(press(120.0f, 120.0f)));
        CHECK(internal.presses == 1);
        CHECK(internal.hasFocus());
        CHECK(tree.focused() == &internal);
        static_cast<void>(tree.handleInput(release(120.0f, 120.0f)));
        // Tab finds it; setFocus takes it
        tree.setFocus(nullptr);
        static_cast<void>(tree.handleInput(keys(InputKey::Tab)));
        CHECK(internal.hasFocus());
        tree.setFocus(nullptr);
        tree.setFocus(&internal);
        CHECK(internal.hasFocus());
        // Hidden, it loses the focus as a child does
        internal.setVisible(false);
        static_cast<void>(tree.handleInput(move(0.0f, 0.0f)));
        CHECK_FALSE(internal.hasFocus());
    }

    TEST_CASE("the events of an internal child and its subtree reach only its owner")
    {
        ControlTree tree = makeTree();
        auto& owner = placed(tree.root().emplaceChild<Owner>(), 2, 0.0f, 0.0f, 400.0f, 400.0f);
        auto& internal = placed(owner.addInternalChild(std::make_unique<Button>("Part")), 3, 0.0f, 0.0f, 100.0f, 40.0f);
        auto& below = placed(owner.internalChildren()[0]->emplaceChild<Button>("Below"), 4, 0.0f, 50.0f, 100.0f, 40.0f);
        layout(tree);
        static_cast<void>(internal);
        static_cast<void>(below);

        CHECK(click(tree, 20.0f, 20.0f).empty());
        CHECK(click(tree, 20.0f, 70.0f).empty());
        CHECK(owner.received == std::vector{ pressedEvent(3), pressedEvent(4) });
    }

    TEST_CASE("a Column sizes and places a control's internal children after its children")
    {
        ControlTree tree = makeTree();
        auto& column = tree.root().emplaceChild<Column>();
        column.setSeparation(5.0f);
        auto& child = column.emplaceChild<Box>();
        child.setCustomMinimumSize({ 50.0f, 20.0f });
        auto& internal = column.addInternalChild(std::make_unique<Box>());
        internal.setCustomMinimumSize({ 80.0f, 30.0f });
        layout(tree);
        CHECK(column.minimumSize() == math::Float2{ 80.0f, 55.0f });
        checkRect(child.rect(), 0.0f, 0.0f, 80.0f, 20.0f);
        checkRect(internal.rect(), 0.0f, 25.0f, 80.0f, 30.0f);
    }

    TEST_CASE("moveControl refuses an internal child and a control below one")
    {
        ControlTree tree = makeTree();
        auto& owner = tree.root().emplaceChild<Control>();
        auto& other = tree.root().emplaceChild<Control>();
        auto& internal = owner.addInternalChild(std::make_unique<Control>());
        auto& below = internal.emplaceChild<Control>();

        auto moved = tree.moveControl(internal, other);
        REQUIRE_FALSE(moved.has_value());
        CHECK(moved.error().code == ErrorCode::NotInTree);
        auto movedBelow = tree.moveControl(below, other);
        REQUIRE_FALSE(movedBelow.has_value());
        CHECK(movedBelow.error().code == ErrorCode::NotInTree);
        auto into = tree.moveControl(other, internal);
        REQUIRE_FALSE(into.has_value());
        CHECK(into.error().code == ErrorCode::NotInTree);
        CHECK(internal.parent() == &owner);
        CHECK(other.parent() == &tree.root());
    }
}
