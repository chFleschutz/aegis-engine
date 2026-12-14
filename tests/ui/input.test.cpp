#include <doctest/doctest.h>

import std;
import aegis.math;
import aegis.ui;

namespace
{
using namespace aegis;
using namespace aegis::ui;

constexpr ControlId rootId{ 1 };

// A tree whose UI units are pixels, its root with a control ID
auto makeTree() -> ControlTree
{
    ControlTree tree{ ScaleSettings{ .mode = ScaleMode::Dpi } };
    tree.root().setId(rootId);
    return tree;
}

// Places `control` at (x, y) with a size of (width, height), below the root's top left corner, and gives it `id`
template<std::derived_from<Control> T>
auto placed(T& control, std::uint64_t id, float x, float y, float width, float height) -> T&
{
    control.setId(ControlId{ id });
    control.setOffsets({ x, y, x + width, y + height });
    return control;
}

void layout(ControlTree& tree)
{
    tree.layout({ 800.0f, 600.0f });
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

auto pressedEvent(std::uint64_t id) -> ControlEvent
{
    return { .control = ControlId{ id }, .kind = ControlEventKind::Pressed };
}

auto valueEvent(std::uint64_t id, float value) -> ControlEvent
{
    return { .control = ControlId{ id }, .kind = ControlEventKind::ValueChanged, .value = value };
}

// Whether 'result' keeps 'key' from the host's game (InputResult::keysConsumed)
auto consumes(const InputResult& result, InputKey key) -> bool
{
    return (result.keysConsumed & key) == key;
}

auto cancelEvent() -> ControlEvent
{
    return { .control = rootId, .kind = ControlEventKind::Cancel };
}

// Presses and releases the primary button at (x, y), returning the release's events after the press's
auto click(ControlTree& tree, float x, float y) -> std::vector<ControlEvent>
{
    std::vector<ControlEvent> events = tree.handleInput(press(x, y)).events;
    std::ranges::copy(tree.handleInput(release(x, y)).events, std::back_inserter(events));
    return events;
}

// A slider 216 pixels wide whose 16 pixel grabber travels 200 pixels, from 8 to 208: x = 8 + 2 * value
auto makeSlider(ControlTree& tree) -> Slider&
{
    auto& slider = placed(tree.root().emplaceChild<Slider>(), 7, 0.0f, 100.0f, 216.0f, 20.0f);
    slider.themeOverrides()[ControlState::Normal].constants["grabberSize"] = 16.0f;
    return slider;
}
}

TEST_SUITE("ui::ControlTree input")
{
    TEST_CASE("a Button is hovered while the pointer is over it")
    {
        ControlTree tree = makeTree();
        auto& button = placed(tree.root().emplaceChild<Button>("Play"), 2, 10.0f, 10.0f, 100.0f, 40.0f);
        layout(tree);

        const InputResult over = tree.handleInput(move(50.0f, 30.0f));
        CHECK(button.isHovered());
        CHECK(button.themeState() == ControlState::Hover);
        CHECK(over.pointerConsumed);
        CHECK(over.events.empty());

        const InputResult off = tree.handleInput(move(200.0f, 30.0f));
        CHECK_FALSE(button.isHovered());
        CHECK(button.themeState() == ControlState::Normal);
        CHECK_FALSE(off.pointerConsumed);
    }

    TEST_CASE("a Button is pressed by press and release over it")
    {
        ControlTree tree = makeTree();
        auto& button = placed(tree.root().emplaceChild<Button>("Play"), 2, 10.0f, 10.0f, 100.0f, 40.0f);
        layout(tree);

        CHECK(tree.handleInput(press(50.0f, 30.0f)).events.empty());
        CHECK(button.isPressed());
        CHECK(button.themeState() == ControlState::Pressed);
        CHECK(tree.handleInput(hold(52.0f, 30.0f)).events.empty());

        const InputResult released = tree.handleInput(release(52.0f, 30.0f));
        CHECK(released.events == std::vector{ pressedEvent(2) });
        CHECK_FALSE(button.isPressed());
        CHECK(button.themeState() == ControlState::Hover);
    }

    TEST_CASE("a press and release in one frame presses a Button")
    {
        ControlTree tree = makeTree();
        placed(tree.root().emplaceChild<Button>("Play"), 2, 10.0f, 10.0f, 100.0f, 40.0f);
        layout(tree);
        const InputFrame frame{ .cursor = math::Float2{ 50.0f, 30.0f }, .primaryPressed = true, .primaryReleased = true };
        CHECK(tree.handleInput(frame).events == std::vector{ pressedEvent(2) });
    }

    TEST_CASE("dragging off a Button cancels its press unless it comes back before the release")
    {
        ControlTree tree = makeTree();
        auto& button = placed(tree.root().emplaceChild<Button>("Play"), 2, 10.0f, 10.0f, 100.0f, 40.0f);
        layout(tree);

        static_cast<void>(tree.handleInput(press(50.0f, 30.0f)));
        const InputResult dragged = tree.handleInput(hold(300.0f, 30.0f));
        CHECK(dragged.pointerConsumed); // The press holds the pointer
        CHECK(button.isPressed());
        CHECK_FALSE(button.isHovered());
        CHECK(button.themeState() == ControlState::Focused); // Not drawn pressed while the pointer is off it
        CHECK(tree.handleInput(release(300.0f, 30.0f)).events.empty());
        CHECK_FALSE(button.isPressed());

        static_cast<void>(tree.handleInput(press(50.0f, 30.0f)));
        static_cast<void>(tree.handleInput(hold(300.0f, 30.0f)));
        static_cast<void>(tree.handleInput(hold(60.0f, 30.0f)));
        CHECK(button.themeState() == ControlState::Pressed);
        CHECK(tree.handleInput(release(60.0f, 30.0f)).events == std::vector{ pressedEvent(2) });
    }

    TEST_CASE("the cursor leaving the tree cancels a press")
    {
        ControlTree tree = makeTree();
        auto& button = placed(tree.root().emplaceChild<Button>("Play"), 2, 10.0f, 10.0f, 100.0f, 40.0f);
        layout(tree);

        static_cast<void>(tree.handleInput(press(50.0f, 30.0f)));
        const InputResult gone = tree.handleInput(InputFrame{ .primaryDown = true });
        CHECK_FALSE(button.isPressed());
        CHECK_FALSE(button.isHovered());
        CHECK_FALSE(gone.pointerConsumed);
        CHECK(tree.handleInput(release(50.0f, 30.0f)).events.empty());
    }

    TEST_CASE("a disabled Button takes the pointer but no hover, press or focus")
    {
        ControlTree tree = makeTree();
        auto& button = placed(tree.root().emplaceChild<Button>("Play"), 2, 10.0f, 10.0f, 100.0f, 40.0f);
        button.setDisabled(true);
        layout(tree);

        CHECK(tree.handleInput(move(50.0f, 30.0f)).pointerConsumed);
        CHECK_FALSE(button.isHovered());
        CHECK(click(tree, 50.0f, 30.0f).empty());
        CHECK_FALSE(button.hasFocus());
        CHECK(button.themeState() == ControlState::Disabled);
    }

    TEST_CASE("a CheckBox toggles when pressed and emits its value")
    {
        ControlTree tree = makeTree();
        auto& box = placed(tree.root().emplaceChild<CheckBox>("Music"), 3, 10.0f, 10.0f, 100.0f, 20.0f);
        layout(tree);

        CHECK(click(tree, 20.0f, 20.0f) == std::vector{ valueEvent(3, 1.0f) });
        CHECK(box.checked());
        CHECK(box.hasFocus());
        CHECK(tree.handleInput(keys(InputKey::Space)).events == std::vector{ valueEvent(3, 0.0f) });
        CHECK_FALSE(box.checked());
    }

    TEST_CASE("pressing a Slider's track jumps its value to the pointer")
    {
        ControlTree tree = makeTree();
        auto& slider = makeSlider(tree);
        layout(tree);

        CHECK(click(tree, 108.0f, 110.0f) == std::vector{ valueEvent(7, 50.0f) });
        CHECK(slider.value() == doctest::Approx(50.0f));
        // Past the end clamps to the maximum, and the steps round the value
        CHECK(click(tree, 214.0f, 110.0f) == std::vector{ valueEvent(7, 100.0f) });
        CHECK(click(tree, 33.4f, 110.0f) == std::vector{ valueEvent(7, 13.0f) });
    }

    TEST_CASE("dragging a Slider's grabber moves its value by the drag")
    {
        ControlTree tree = makeTree();
        auto& slider = makeSlider(tree);
        slider.setValue(50.0f);
        layout(tree);

        // Taken 3 pixels right of the grabber's center (108): no jump
        CHECK(tree.handleInput(press(111.0f, 110.0f)).events.empty());
        CHECK(tree.handleInput(hold(151.0f, 110.0f)).events == std::vector{ valueEvent(7, 70.0f) });
        // Dragging keeps going past the slider's rectangle
        CHECK(tree.handleInput(hold(151.0f, 300.0f)).events.empty());
        CHECK(tree.handleInput(hold(91.0f, 300.0f)).events == std::vector{ valueEvent(7, 40.0f) });
        CHECK(tree.handleInput(release(91.0f, 300.0f)).events.empty());
        CHECK(slider.value() == doctest::Approx(40.0f));
        CHECK(tree.handleInput(hold(151.0f, 110.0f)).events.empty()); // The press is over
    }

    TEST_CASE("taking a Slider's grabber without moving it keeps its value")
    {
        ControlTree tree = makeTree();
        auto& slider = makeSlider(tree);
        slider.setValue(50.3f); // Off the steps, set in code
        layout(tree);

        CHECK(click(tree, 109.0f, 110.0f).empty());
        CHECK(slider.value() == 50.3f);
        static_cast<void>(tree.handleInput(press(109.0f, 110.0f)));
        CHECK(tree.handleInput(hold(110.0f, 110.0f)).events == std::vector{ valueEvent(7, 51.0f) });
    }

    TEST_CASE("a press ends with no release when a frame has the button neither down nor released")
    {
        ControlTree tree = makeTree();
        auto& button = placed(tree.root().emplaceChild<Button>("Play"), 2, 10.0f, 10.0f, 100.0f, 40.0f);
        layout(tree);
        static_cast<void>(tree.handleInput(press(50.0f, 30.0f)));
        CHECK(tree.handleInput(move(50.0f, 30.0f)).events.empty());
        CHECK_FALSE(button.isPressed());
        CHECK(tree.handleInput(release(50.0f, 30.0f)).events.empty());
    }

    TEST_CASE("Left and Right step a focused Slider within its range")
    {
        ControlTree tree = makeTree();
        auto& slider = makeSlider(tree);
        slider.setStep(10.0f);
        slider.setValue(90.0f);
        layout(tree);

        CHECK(tree.handleInput(keys(InputKey::Right)).events.empty()); // Not focused
        static_cast<void>(tree.handleInput(keys(InputKey::Tab)));
        REQUIRE(slider.hasFocus());
        CHECK(tree.handleInput(keys(InputKey::Right)).events == std::vector{ valueEvent(7, 100.0f) });
        CHECK(tree.handleInput(keys(InputKey::Right)).events.empty());
        CHECK(tree.handleInput(keys(InputKey::Left)).events == std::vector{ valueEvent(7, 90.0f) });
    }

    TEST_CASE("Tab and Shift+Tab move the focus in tree order and wrap around")
    {
        ControlTree tree = makeTree();
        Control& root = tree.root();
        auto& first = placed(root.emplaceChild<Button>("A"), 2, 0.0f, 0.0f, 50.0f, 20.0f);
        placed(root.emplaceChild<Label>("Focus mode None"), 9, 0.0f, 30.0f, 50.0f, 20.0f);
        auto& column = root.emplaceChild<Column>();
        auto& second = column.emplaceChild<Slider>();
        auto& disabled = column.emplaceChild<Button>("Disabled");
        disabled.setDisabled(true);
        auto& hidden = root.emplaceChild<Button>("Hidden");
        hidden.setVisible(false);
        auto& third = placed(root.emplaceChild<CheckBox>("C"), 4, 0.0f, 90.0f, 50.0f, 20.0f);
        layout(tree);

        const InputResult tabbed = tree.handleInput(keys(InputKey::Tab));
        CHECK(tree.focused() == &first);
        CHECK(first.hasFocus());
        CHECK(first.themeState() == ControlState::Focused);
        CHECK(consumes(tabbed, InputKey::Tab));
        static_cast<void>(tree.handleInput(keys(InputKey::Tab)));
        CHECK(tree.focused() == &second);
        CHECK_FALSE(first.hasFocus());
        static_cast<void>(tree.handleInput(keys(InputKey::Tab)));
        CHECK(tree.focused() == &third);
        static_cast<void>(tree.handleInput(keys(InputKey::Tab)));
        CHECK(tree.focused() == &first);

        static_cast<void>(tree.handleInput(keys(InputKey::Tab, true)));
        CHECK(tree.focused() == &third);
        static_cast<void>(tree.handleInput(keys(InputKey::Tab, true)));
        CHECK(tree.focused() == &second);
    }

    TEST_CASE("Shift+Tab with no focus focuses the last control of focus mode All")
    {
        ControlTree tree = makeTree();
        placed(tree.root().emplaceChild<Button>("A"), 2, 0.0f, 0.0f, 50.0f, 20.0f);
        auto& last = placed(tree.root().emplaceChild<Button>("B"), 3, 0.0f, 30.0f, 50.0f, 20.0f);
        layout(tree);
        static_cast<void>(tree.handleInput(keys(InputKey::Tab, true)));
        CHECK(tree.focused() == &last);
    }

    TEST_CASE("Tab with no control of focus mode All leaves the keyboard to the game")
    {
        ControlTree tree = makeTree();
        placed(tree.root().emplaceChild<Label>("Score"), 2, 0.0f, 0.0f, 50.0f, 20.0f);
        layout(tree);
        const InputResult result = tree.handleInput(keys(InputKey::Tab));
        CHECK(tree.focused() == nullptr);
        CHECK_FALSE(result.keyboardConsumed);
        CHECK(result.keysConsumed == InputKey::None);
    }

    TEST_CASE("Enter and Space press the focused Button")
    {
        ControlTree tree = makeTree();
        placed(tree.root().emplaceChild<Button>("Play"), 2, 10.0f, 10.0f, 100.0f, 40.0f);
        layout(tree);

        const InputResult unfocused = tree.handleInput(keys(InputKey::Enter));
        CHECK(unfocused.events.empty());
        CHECK(unfocused.keysConsumed == InputKey::None);

        static_cast<void>(tree.handleInput(keys(InputKey::Tab)));
        const InputResult enter = tree.handleInput(keys(InputKey::Enter));
        CHECK(enter.events == std::vector{ pressedEvent(2) });
        CHECK(consumes(enter, InputKey::Enter));
        CHECK(tree.handleInput(keys(InputKey::Space)).events == std::vector{ pressedEvent(2) });
    }

    TEST_CASE("a click focuses a control of focus mode All and a click on no hit target clears the focus")
    {
        ControlTree tree = makeTree();
        auto& button = placed(tree.root().emplaceChild<Button>("Play"), 2, 10.0f, 10.0f, 100.0f, 40.0f);
        auto& backdrop = placed(tree.root().emplaceChild<Box>(), 3, 200.0f, 0.0f, 100.0f, 100.0f);
        backdrop.setMouseFilter(MouseFilter::Stop);
        layout(tree);

        static_cast<void>(click(tree, 50.0f, 30.0f));
        CHECK(button.hasFocus());
        static_cast<void>(click(tree, 250.0f, 30.0f)); // A hit target of focus mode None keeps the focus where it was
        CHECK(button.hasFocus());
        static_cast<void>(click(tree, 500.0f, 500.0f)); // Nothing
        CHECK(tree.focused() == nullptr);
    }

    TEST_CASE("a Button of focus mode None is pressed by a click without taking the focus")
    {
        ControlTree tree = makeTree();
        auto& button = placed(tree.root().emplaceChild<Button>("Jump"), 2, 10.0f, 10.0f, 100.0f, 40.0f);
        CHECK(button.focusMode() == FocusMode::All);
        button.setFocusMode(FocusMode::None);
        layout(tree);

        const InputResult pressed = tree.handleInput(press(50.0f, 30.0f));
        CHECK(pressed.pointerConsumed);
        CHECK_FALSE(pressed.keyboardConsumed);
        const InputResult released = tree.handleInput(release(50.0f, 30.0f));
        CHECK(released.events == std::vector{ pressedEvent(2) });
        CHECK_FALSE(released.keyboardConsumed);
        CHECK(tree.focused() == nullptr);
        // The tree leaves the keyboard to the game: no Tab stop, Enter presses nothing, Escape is no Cancel
        const InputResult typed = tree.handleInput(keys(InputKey::Tab | InputKey::Enter | InputKey::Escape));
        CHECK(typed.events.empty());
        CHECK_FALSE(typed.keyboardConsumed);
        CHECK(tree.focused() == nullptr);
    }

    TEST_CASE("a control of focus mode Click takes the focus by a click and Tab skips it")
    {
        ControlTree tree = makeTree();
        auto& first = placed(tree.root().emplaceChild<Button>("A"), 2, 0.0f, 0.0f, 50.0f, 20.0f);
        auto& clicked = placed(tree.root().emplaceChild<Slider>(), 3, 0.0f, 30.0f, 50.0f, 20.0f);
        clicked.setFocusMode(FocusMode::Click);
        auto& last = placed(tree.root().emplaceChild<CheckBox>("C"), 4, 0.0f, 60.0f, 50.0f, 20.0f);
        layout(tree);

        static_cast<void>(tree.handleInput(keys(InputKey::Tab)));
        CHECK(tree.focused() == &first);
        static_cast<void>(tree.handleInput(keys(InputKey::Tab)));
        CHECK(tree.focused() == &last);

        static_cast<void>(click(tree, 25.0f, 40.0f));
        CHECK(tree.focused() == &clicked);
        CHECK(consumes(tree.handleInput(keys(InputKey::Right)), InputKey::Right));
        // Tab moves on from it in tree order, and Shift+Tab back
        static_cast<void>(tree.handleInput(keys(InputKey::Tab)));
        CHECK(tree.focused() == &last);
        static_cast<void>(click(tree, 25.0f, 40.0f));
        static_cast<void>(tree.handleInput(keys(InputKey::Tab, true)));
        CHECK(tree.focused() == &first);
    }

    TEST_CASE("Tab cycles only the controls of focus mode All")
    {
        ControlTree tree = makeTree();
        Control& root = tree.root();
        auto& first = placed(root.emplaceChild<Button>("A"), 2, 0.0f, 0.0f, 50.0f, 20.0f);
        placed(root.emplaceChild<Button>("None"), 3, 0.0f, 30.0f, 50.0f, 20.0f).setFocusMode(FocusMode::None);
        placed(root.emplaceChild<Slider>(), 4, 0.0f, 60.0f, 50.0f, 20.0f).setFocusMode(FocusMode::Click);
        auto& panel = placed(root.emplaceChild<Box>(), 5, 0.0f, 90.0f, 50.0f, 20.0f);
        panel.setFocusMode(FocusMode::All); // Any control takes the focus by its mode
        layout(tree);

        static_cast<void>(tree.handleInput(keys(InputKey::Tab)));
        CHECK(tree.focused() == &first);
        static_cast<void>(tree.handleInput(keys(InputKey::Tab)));
        CHECK(tree.focused() == &panel);
        static_cast<void>(tree.handleInput(keys(InputKey::Tab)));
        CHECK(tree.focused() == &first);
    }

    TEST_CASE("a focused control whose focus mode becomes None loses the focus")
    {
        ControlTree tree = makeTree();
        auto& button = placed(tree.root().emplaceChild<Button>("A"), 2, 0.0f, 0.0f, 50.0f, 20.0f);
        layout(tree);
        static_cast<void>(tree.handleInput(keys(InputKey::Tab)));
        REQUIRE(button.hasFocus());
        button.setFocusMode(FocusMode::None);
        CHECK_FALSE(tree.handleInput(InputFrame{}).keyboardConsumed);
        CHECK_FALSE(button.hasFocus());
    }

    TEST_CASE("Stop controls take the pointer and Ignore controls let it through")
    {
        ControlTree tree = makeTree();
        auto& panel = placed(tree.root().emplaceChild<Box>(), 2, 0.0f, 0.0f, 200.0f, 200.0f);
        auto& button = placed(panel.emplaceChild<Button>("Under"), 3, 10.0f, 10.0f, 100.0f, 40.0f);
        auto& label = placed(panel.emplaceChild<Label>("Over"), 4, 10.0f, 10.0f, 100.0f, 40.0f);
        layout(tree);

        CHECK(panel.mouseFilter() == MouseFilter::Ignore);
        CHECK(label.mouseFilter() == MouseFilter::Ignore);
        CHECK(button.mouseFilter() == MouseFilter::Stop);
        // Over the button, below the label that ignores the pointer
        CHECK(tree.handleInput(move(50.0f, 30.0f)).pointerConsumed);
        CHECK(button.isHovered());
        CHECK_FALSE(label.isHovered());
        // Over the panel alone, which ignores it: past the UI to the game
        const InputResult throughPanel = tree.handleInput(move(150.0f, 150.0f));
        CHECK_FALSE(throughPanel.pointerConsumed);
        CHECK_FALSE(panel.isHovered());

        // A Stop label on top takes the pointer from the button below it
        label.setMouseFilter(MouseFilter::Stop);
        CHECK(tree.handleInput(move(50.0f, 30.0f)).pointerConsumed);
        CHECK(label.isHovered());
        CHECK_FALSE(button.isHovered());
        CHECK(click(tree, 50.0f, 30.0f).empty());
    }

    TEST_CASE("the topmost of overlapping Buttons takes the pointer")
    {
        ControlTree tree = makeTree();
        auto& below = placed(tree.root().emplaceChild<Button>("Below"), 2, 0.0f, 0.0f, 100.0f, 40.0f);
        auto& above = placed(tree.root().emplaceChild<Button>("Above"), 3, 50.0f, 0.0f, 100.0f, 40.0f);
        layout(tree);
        CHECK(click(tree, 75.0f, 20.0f) == std::vector{ pressedEvent(3) });
        CHECK(above.isHovered());
        CHECK_FALSE(below.isHovered());
        CHECK(click(tree, 25.0f, 20.0f) == std::vector{ pressedEvent(2) });
    }

    TEST_CASE("a control clipped out by an ancestor and an invisible one are no hit targets")
    {
        ControlTree tree = makeTree();
        auto& clip = placed(tree.root().emplaceChild<Control>(), 2, 0.0f, 0.0f, 100.0f, 100.0f);
        clip.setClipChildren(true);
        placed(clip.emplaceChild<Button>("Half out"), 3, 50.0f, 0.0f, 100.0f, 40.0f);
        auto& hidden = placed(tree.root().emplaceChild<Button>("Hidden"), 4, 300.0f, 0.0f, 100.0f, 40.0f);
        hidden.setVisible(false);
        layout(tree);

        CHECK(click(tree, 75.0f, 20.0f) == std::vector{ pressedEvent(3) });
        CHECK_FALSE(tree.handleInput(move(125.0f, 20.0f)).pointerConsumed);
        CHECK(click(tree, 125.0f, 20.0f).empty());
        CHECK(click(tree, 350.0f, 20.0f).empty());
    }

    TEST_CASE("a modal tree takes the pointer everywhere and the keyboard always")
    {
        ControlTree tree = makeTree();
        placed(tree.root().emplaceChild<Button>("Resume"), 2, 10.0f, 10.0f, 100.0f, 40.0f);
        layout(tree);

        const InputResult before = tree.handleInput(move(500.0f, 500.0f));
        CHECK_FALSE(before.pointerConsumed);
        CHECK_FALSE(before.keyboardConsumed);

        tree.setModal(true);
        const InputResult outside = tree.handleInput(move(500.0f, 500.0f));
        CHECK(outside.pointerConsumed);
        CHECK(outside.keyboardConsumed);
        CHECK(tree.focused() == nullptr);
        const InputResult noCursor = tree.handleInput(keys(InputKey::Enter));
        CHECK(noCursor.pointerConsumed);
        CHECK(noCursor.keyboardConsumed);
        CHECK(click(tree, 50.0f, 30.0f) == std::vector{ pressedEvent(2) });
    }

    TEST_CASE("a focused tree that is not modal consumes the keys it reads and leaves the others")
    {
        ControlTree tree = makeTree();
        placed(tree.root().emplaceChild<Button>("Jump"), 2, 10.0f, 10.0f, 100.0f, 40.0f);
        layout(tree);

        const InputResult tabbed = tree.handleInput(keys(InputKey::Tab));
        REQUIRE(tree.focused() != nullptr);
        CHECK_FALSE(tabbed.keyboardConsumed); // Not the whole keyboard: W, say, stays the game's
        CHECK(tabbed.keysConsumed == (InputKey::Tab | InputKey::Enter | InputKey::Space | InputKey::Left | InputKey::Right));
        CHECK_FALSE(consumes(tabbed, InputKey::Escape));
        // Without a key down this frame, it still keeps them while it has the focus
        CHECK(consumes(tree.handleInput(InputFrame{}), InputKey::Enter));
    }

    TEST_CASE("Escape drops the focus of a tree that is not modal, with no Cancel, and cancels a modal tree")
    {
        ControlTree tree = makeTree();
        placed(tree.root().emplaceChild<Button>("Resume"), 2, 10.0f, 10.0f, 100.0f, 40.0f);
        layout(tree);

        const InputResult ignored = tree.handleInput(keys(InputKey::Escape));
        CHECK(ignored.events.empty());
        CHECK_FALSE(ignored.keyboardConsumed);

        static_cast<void>(tree.handleInput(keys(InputKey::Tab)));
        REQUIRE(tree.focused() != nullptr);
        const InputResult dropped = tree.handleInput(keys(InputKey::Escape));
        CHECK(tree.focused() == nullptr);
        CHECK(dropped.events.empty());
        CHECK_FALSE(dropped.keyboardConsumed);
        CHECK(dropped.keysConsumed == InputKey::None);

        tree.setModal(true);
        CHECK(tree.handleInput(keys(InputKey::Escape)).events == std::vector{ cancelEvent() });
        // A modal tree with the focus cancels too, and keeps it
        static_cast<void>(tree.handleInput(keys(InputKey::Tab)));
        REQUIRE(tree.focused() != nullptr);
        const InputResult modal = tree.handleInput(keys(InputKey::Escape));
        CHECK(modal.events == std::vector{ cancelEvent() });
        CHECK(modal.keyboardConsumed);
        CHECK(tree.focused() != nullptr);
    }

    TEST_CASE("a control that becomes invisible, disabled or removed loses its focus and press")
    {
        ControlTree tree = makeTree();
        auto& panel = placed(tree.root().emplaceChild<Control>(), 5, 0.0f, 0.0f, 300.0f, 300.0f);
        auto& button = placed(panel.emplaceChild<Button>("Play"), 2, 10.0f, 10.0f, 100.0f, 40.0f);
        layout(tree);

        SUBCASE("an ancestor becomes invisible")
        {
            static_cast<void>(tree.handleInput(press(50.0f, 30.0f)));
            REQUIRE(button.hasFocus());
            panel.setVisible(false);
            static_cast<void>(tree.handleInput(hold(50.0f, 30.0f)));
            CHECK_FALSE(button.hasFocus());
            CHECK_FALSE(button.isPressed());
            CHECK(tree.focused() == nullptr);
            panel.setVisible(true);
            CHECK(tree.handleInput(release(50.0f, 30.0f)).events.empty());
        }
        SUBCASE("it becomes disabled")
        {
            static_cast<void>(tree.handleInput(press(50.0f, 30.0f)));
            button.setDisabled(true);
            CHECK(tree.handleInput(release(50.0f, 30.0f)).events.empty());
            CHECK_FALSE(button.hasFocus());
            CHECK_FALSE(button.isPressed());
        }
        SUBCASE("it is removed")
        {
            static_cast<void>(tree.handleInput(press(50.0f, 30.0f)));
            std::unique_ptr<Control> removed = panel.removeChild(button);
            CHECK_FALSE(removed->hasFocus());
            CHECK_FALSE(removed->isPressed());
            CHECK(tree.focused() == nullptr);
            CHECK(tree.handleInput(release(50.0f, 30.0f)).events.empty());
        }
        SUBCASE("a move within the tree keeps the focus")
        {
            static_cast<void>(click(tree, 50.0f, 30.0f));
            REQUIRE(tree.moveControl(button, tree.root()).has_value());
            CHECK(button.hasFocus());
            CHECK(tree.focused() == &button);
        }
    }
}
