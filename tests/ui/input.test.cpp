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

auto pressAt(float x, float y, double time) -> InputFrame
{
    InputFrame frame = press(x, y);
    frame.time = time;
    return frame;
}

auto wheel(float x, float y, math::Float2 steps) -> InputFrame
{
    InputFrame frame = move(x, y);
    frame.wheel = steps;
    return frame;
}

auto textEvent(std::uint64_t id, std::string text) -> ControlEvent
{
    return { .control = ControlId{ id }, .kind = ControlEventKind::TextChanged, .text = std::move(text) };
}

// A hit target of focus mode All that records the input hooks it gets and answers them as it is told to
class Probe : public Control
{
public:
    Probe()
    {
        setMouseFilter(MouseFilter::Stop);
        setFocusMode(FocusMode::All);
    }

    // What the control answers
    InputKey reads{ InputKey::None };       // keysRead()
    bool text{ false };                     // takesText()
    bool scrolls{ false };                  // wheelMoved()
    std::optional<std::string> copies;      // The clipboard text of a Copy key
    std::optional<std::string> pressCopies; // The clipboard text of a press

    // What it got
    std::vector<std::uint32_t> clicks;
    std::vector<math::Float2> moves;
    std::vector<math::Float2> wheels;
    std::vector<InputKey> keys;
    std::string entered;
    std::string pasteGot;
    std::vector<InputModifiers> modifiersGot; // Of each press, wheel step and key, in the order they came

    [[nodiscard]] auto keysRead() const -> InputKey override { return reads; }
    [[nodiscard]] auto takesText() const -> bool override { return text; }

protected:
    void pointerPressed(math::Float2 /*position*/, std::uint32_t count, InputModifiers modifiers, InputResponse& response) override
    {
        clicks.push_back(count);
        modifiersGot.push_back(modifiers);
        if (pressCopies)
            response.clipboard = pressCopies;
    }
    void pointerMoved(math::Float2 position) override { moves.push_back(position); }
    auto wheelMoved(math::Float2 steps, InputModifiers modifiers) -> bool override
    {
        wheels.push_back(steps);
        modifiersGot.push_back(modifiers);
        return scrolls;
    }
    void keyPressed(InputKey key, InputModifiers modifiers, InputResponse& response) override
    {
        keys.push_back(key);
        modifiersGot.push_back(modifiers);
        if (key == InputKey::Copy && copies)
            response.clipboard = copies;
    }
    void textEntered(std::string_view typed, InputResponse& response) override
    {
        entered += typed;
        emit(response, ControlEventKind::TextChanged, entered);
    }
    void pasted(std::string_view clipboard, InputResponse& /*response*/) override { pasteGot += clipboard; }
};

// A hit target that cuts its children to its left half
class LeftHalf : public Control
{
public:
    LeftHalf() { setMouseFilter(MouseFilter::Stop); }
    [[nodiscard]] auto childClip() const -> Rect override { return { .position = rect().position, .size = { rect().size.x * 0.5f, rect().size.y } }; }
};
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

    TEST_CASE("a Button of action mode Press is pressed by the press and not again by the release")
    {
        ControlTree tree = makeTree();
        auto& button = placed(tree.root().emplaceChild<Button>("Play"), 2, 10.0f, 10.0f, 100.0f, 40.0f);
        CHECK(button.actionMode() == ActionMode::Release);
        button.setActionMode(ActionMode::Press);
        layout(tree);

        CHECK(tree.handleInput(press(50.0f, 30.0f)).events == std::vector{ pressedEvent(2) });
        CHECK(button.isPressed());
        CHECK(tree.handleInput(hold(52.0f, 30.0f)).events.empty());
        CHECK(tree.handleInput(release(52.0f, 30.0f)).events.empty());

        // Enter and Space press it as they do any button
        CHECK(tree.handleInput(keys(InputKey::Space)).events == std::vector{ pressedEvent(2) });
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

    TEST_CASE("a press outside a control's child clip hits the control and never a child")
    {
        ControlTree tree = makeTree();
        auto& half = placed(tree.root().emplaceChild<LeftHalf>(), 2, 0.0f, 0.0f, 100.0f, 100.0f);
        half.setClipChildren(true);
        auto& child = placed(half.emplaceChild<Button>("Wide"), 3, 0.0f, 0.0f, 100.0f, 40.0f);
        layout(tree);

        CHECK(click(tree, 25.0f, 20.0f) == std::vector{ pressedEvent(3) });
        // Inside the control's rectangle and the child's, but outside the clip
        CHECK(click(tree, 75.0f, 20.0f).empty());
        tree.handleInput(move(75.0f, 20.0f));
        CHECK(half.isHovered());
        CHECK_FALSE(child.isHovered());

        // The clip only counts while the control clips its children
        half.setClipChildren(false);
        CHECK(click(tree, 75.0f, 20.0f) == std::vector{ pressedEvent(3) });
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

    TEST_CASE("a focused tree that is not modal consumes Tab and the keys its focused control reads")
    {
        ControlTree tree = makeTree();
        auto& button = placed(tree.root().emplaceChild<Button>("Jump"), 2, 10.0f, 10.0f, 100.0f, 40.0f);
        auto& slider = placed(tree.root().emplaceChild<Slider>(), 3, 10.0f, 60.0f, 100.0f, 20.0f);
        layout(tree);

        // A Button reads Enter and Space: the arrows stay the game's
        const InputResult onButton = tree.handleInput(keys(InputKey::Tab));
        REQUIRE(tree.focused() == &button);
        CHECK_FALSE(onButton.keyboardConsumed); // Not the whole keyboard: W, say, stays the game's
        CHECK_FALSE(onButton.textFocus);
        CHECK(consumes(onButton, InputKey::Enter));
        CHECK(consumes(onButton, InputKey::Space));
        CHECK_FALSE(consumes(onButton, InputKey::Left));
        CHECK(onButton.keysConsumed == (InputKey::Tab | InputKey::Enter | InputKey::Space));
        // Without a key down this frame, it still keeps them while it has the focus
        CHECK(tree.handleInput(InputFrame{}).keysConsumed == (InputKey::Tab | InputKey::Enter | InputKey::Space));

        // A Slider reads Left and Right: the frame that moves the focus to it already reports its keys
        const InputResult onSlider = tree.handleInput(keys(InputKey::Tab));
        REQUIRE(tree.focused() == &slider);
        CHECK(consumes(onSlider, InputKey::Left));
        CHECK(consumes(onSlider, InputKey::Right));
        CHECK_FALSE(consumes(onSlider, InputKey::Enter));
        CHECK(onSlider.keysConsumed == (InputKey::Tab | InputKey::Left | InputKey::Right));
    }

    TEST_CASE("a focused control gets the keys it reads and no others")
    {
        ControlTree tree = makeTree();
        auto& probe = placed(tree.root().emplaceChild<Probe>(), 2, 10.0f, 10.0f, 100.0f, 40.0f);
        // Tab and Escape are the tree's, whatever a control says
        probe.reads = InputKey::Up | InputKey::Delete | InputKey::Copy | InputKey::Tab | InputKey::Escape;
        layout(tree);
        tree.setFocus(&probe);

        const InputKey down = InputKey::Copy | InputKey::Enter | InputKey::Up | InputKey::Left | InputKey::Delete;
        const InputResult result = tree.handleInput(keys(down));
        CHECK(probe.keys == std::vector{ InputKey::Up, InputKey::Delete, InputKey::Copy }); // In InputKey's order
        CHECK(result.keysConsumed == (InputKey::Tab | InputKey::Up | InputKey::Delete | InputKey::Copy));

        probe.keys.clear();
        static_cast<void>(tree.handleInput(keys(InputKey::Escape)));
        CHECK(probe.keys.empty());
        CHECK(tree.focused() == nullptr);
        static_cast<void>(tree.handleInput(keys(InputKey::Up))); // Not focused
        CHECK(probe.keys.empty());
    }

    TEST_CASE("a focused control that takes text has the text focus until Escape drops it")
    {
        ControlTree tree = makeTree();
        auto& field = placed(tree.root().emplaceChild<Probe>(), 2, 10.0f, 10.0f, 100.0f, 40.0f);
        field.text = true;
        layout(tree);
        CHECK_FALSE(tree.handleInput(InputFrame{}).textFocus);
        tree.setFocus(&field);

        // Every key is the UI's, but not through keyboardConsumed, which would take the gamepad too
        const InputResult held = tree.handleInput(InputFrame{});
        CHECK(held.textFocus);
        CHECK_FALSE(held.keyboardConsumed);
        for (const InputKey key : { InputKey::Tab, InputKey::Enter, InputKey::Left, InputKey::Escape, InputKey::Backspace, InputKey::Cut })
            CHECK(consumes(held, key));

        // Escape drops the focus and is consumed, with the frame's other keys
        const InputResult escaped = tree.handleInput(keys(InputKey::Escape));
        CHECK(tree.focused() == nullptr);
        CHECK(escaped.textFocus);
        CHECK(consumes(escaped, InputKey::Escape));
        CHECK(escaped.events.empty());
        const InputResult after = tree.handleInput(InputFrame{});
        CHECK_FALSE(after.textFocus);
        CHECK(after.keysConsumed == InputKey::None);

        SUBCASE("in a modal tree Escape goes to the text field first, and the next one cancels")
        {
            tree.setModal(true);
            tree.setFocus(&field);
            const InputResult first = tree.handleInput(keys(InputKey::Escape));
            CHECK(first.events.empty());
            CHECK(first.textFocus);
            CHECK(tree.focused() == nullptr);
            const InputResult second = tree.handleInput(keys(InputKey::Escape));
            CHECK(second.events == std::vector{ cancelEvent() });
            CHECK_FALSE(second.textFocus);
        }
        SUBCASE("a control that takes no text keeps Escape for the game")
        {
            field.text = false;
            tree.setFocus(&field);
            const InputResult dropped = tree.handleInput(keys(InputKey::Escape));
            CHECK(tree.focused() == nullptr);
            CHECK_FALSE(dropped.textFocus);
            CHECK_FALSE(consumes(dropped, InputKey::Escape));
        }
    }

    TEST_CASE("typed and pasted text reach only the focused control")
    {
        ControlTree tree = makeTree();
        auto& field = placed(tree.root().emplaceChild<Probe>(), 2, 10.0f, 10.0f, 100.0f, 40.0f);
        auto& other = placed(tree.root().emplaceChild<Probe>(), 3, 10.0f, 60.0f, 100.0f, 40.0f);
        field.text = true;
        other.text = true;
        layout(tree);
        const InputFrame typed{ .text = "ab", .paste = "cd" };

        // Without the focus the text goes nowhere
        CHECK(tree.handleInput(typed).events.empty());
        CHECK(field.entered.empty());
        CHECK(other.pasteGot.empty());

        tree.setFocus(&field);
        CHECK(tree.handleInput(typed).events == std::vector{ textEvent(2, "ab") });
        CHECK(field.entered == "ab");
        CHECK(field.pasteGot == "cd");
        CHECK(other.entered.empty());
        CHECK(other.pasteGot.empty());

        // Typing without a paste, and an empty clipboard
        static_cast<void>(tree.handleInput(InputFrame{ .text = "e", .paste = "" }));
        CHECK(field.entered == "abe");
        CHECK(field.pasteGot == "cd");

        // A focused control that takes no text gets none: the text is the game's
        tree.setFocus(&other);
        other.text = false;
        const InputResult ignored = tree.handleInput(typed);
        CHECK(ignored.events.empty());
        CHECK_FALSE(ignored.textFocus);
        CHECK(other.entered.empty());
        CHECK(other.pasteGot.empty());
        CHECK(field.entered == "abe");
    }

    TEST_CASE("a wheel step goes to the hit target and then up its ancestors until one scrolls")
    {
        ControlTree tree = makeTree();
        auto& outer = placed(tree.root().emplaceChild<Probe>(), 2, 0.0f, 0.0f, 400.0f, 400.0f);
        auto& inner = placed(outer.emplaceChild<Probe>(), 3, 50.0f, 50.0f, 200.0f, 200.0f);
        outer.scrolls = true;
        inner.scrolls = true;
        layout(tree);
        const math::Float2 down{ 0.0f, -1.0f };

        static_cast<void>(tree.handleInput(wheel(100.0f, 100.0f, down)));
        CHECK(inner.wheels == std::vector{ down });
        CHECK(outer.wheels.empty());

        // At the end of its range the inner one hands the wheel on
        inner.scrolls = false;
        static_cast<void>(tree.handleInput(wheel(100.0f, 100.0f, { 0.5f, 2.0f })));
        CHECK(inner.wheels.size() == 2);
        CHECK(outer.wheels == std::vector{ math::Float2{ 0.5f, 2.0f } });

        // Over the outer one alone
        static_cast<void>(tree.handleInput(wheel(300.0f, 300.0f, down)));
        CHECK(inner.wheels.size() == 2);
        CHECK(outer.wheels.size() == 2);

        // A disabled control is passed over, on the way to its ancestors
        inner.setDisabled(true);
        static_cast<void>(tree.handleInput(wheel(100.0f, 100.0f, down)));
        CHECK(inner.wheels.size() == 2);
        CHECK(outer.wheels.size() == 3);

        // Over no hit target the steps go nowhere, and a frame without steps calls nothing
        static_cast<void>(tree.handleInput(wheel(600.0f, 500.0f, down)));
        static_cast<void>(tree.handleInput(move(300.0f, 300.0f)));
        InputFrame noCursor;
        noCursor.wheel = down;
        static_cast<void>(tree.handleInput(noCursor));
        CHECK(inner.wheels.size() == 2);
        CHECK(outer.wheels.size() == 3);
    }

    TEST_CASE("presses on one control close in time and place count up as clicks")
    {
        ControlTree tree = makeTree();
        auto& first = placed(tree.root().emplaceChild<Probe>(), 2, 10.0f, 10.0f, 100.0f, 40.0f);
        auto& second = placed(tree.root().emplaceChild<Probe>(), 3, 110.0f, 10.0f, 100.0f, 40.0f); // Adjoins the first
        layout(tree);

        SUBCASE("0.3 seconds apart: a double click, and a triple click after it")
        {
            static_cast<void>(tree.handleInput(pressAt(50.0f, 30.0f, 10.0)));
            static_cast<void>(tree.handleInput(release(50.0f, 30.0f)));
            static_cast<void>(tree.handleInput(pressAt(50.0f, 30.0f, 10.3)));
            static_cast<void>(tree.handleInput(pressAt(50.0f, 30.0f, 10.6))); // Each counts from the last, not the first
            CHECK(first.clicks == std::vector<std::uint32_t>{ 1, 2, 3 });
        }
        SUBCASE("0.5 seconds apart: two single clicks")
        {
            static_cast<void>(tree.handleInput(pressAt(50.0f, 30.0f, 10.0)));
            static_cast<void>(tree.handleInput(pressAt(50.0f, 30.0f, 10.5)));
            CHECK(first.clicks == std::vector<std::uint32_t>{ 1, 1 });
        }
        SUBCASE("on two controls: single clicks, also back on the first")
        {
            // Two pixels apart, across the edge between them
            static_cast<void>(tree.handleInput(pressAt(109.0f, 30.0f, 10.0)));
            static_cast<void>(tree.handleInput(pressAt(111.0f, 30.0f, 10.1)));
            static_cast<void>(tree.handleInput(pressAt(109.0f, 30.0f, 10.2)));
            CHECK(first.clicks == std::vector<std::uint32_t>{ 1, 1 });
            CHECK(second.clicks == std::vector<std::uint32_t>{ 1 });
        }
        SUBCASE("more than 4 pixels from the last press: a single click")
        {
            static_cast<void>(tree.handleInput(pressAt(50.0f, 30.0f, 10.0)));
            static_cast<void>(tree.handleInput(pressAt(53.0f, 30.0f, 10.1))); // Within them
            static_cast<void>(tree.handleInput(pressAt(58.0f, 30.0f, 10.2)));
            CHECK(first.clicks == std::vector<std::uint32_t>{ 1, 2, 1 });
        }
        SUBCASE("a press on no control between them: single clicks")
        {
            static_cast<void>(tree.handleInput(pressAt(50.0f, 30.0f, 10.0)));
            static_cast<void>(tree.handleInput(pressAt(500.0f, 500.0f, 10.1)));
            static_cast<void>(tree.handleInput(pressAt(50.0f, 30.0f, 10.2)));
            CHECK(first.clicks == std::vector<std::uint32_t>{ 1, 1 });
        }
        SUBCASE("a clock that runs backwards: a single click")
        {
            static_cast<void>(tree.handleInput(pressAt(50.0f, 30.0f, 10.0)));
            static_cast<void>(tree.handleInput(pressAt(50.0f, 30.0f, 9.9)));
            CHECK(first.clicks == std::vector<std::uint32_t>{ 1, 1 });
        }
    }

    TEST_CASE("the hovered control learns where the pointer is while no press is held")
    {
        ControlTree tree = makeTree();
        auto& probe = placed(tree.root().emplaceChild<Probe>(), 2, 10.0f, 10.0f, 100.0f, 40.0f);
        layout(tree);

        static_cast<void>(tree.handleInput(move(50.0f, 30.0f)));
        static_cast<void>(tree.handleInput(move(50.0f, 30.0f))); // Every frame, moved or not
        static_cast<void>(tree.handleInput(move(60.0f, 20.0f)));
        CHECK(probe.moves == std::vector{ math::Float2{ 50.0f, 30.0f }, math::Float2{ 50.0f, 30.0f }, math::Float2{ 60.0f, 20.0f } });

        // Not while a press is held (pointerDragged says it then), nor off the control
        probe.moves.clear();
        static_cast<void>(tree.handleInput(press(50.0f, 30.0f)));
        static_cast<void>(tree.handleInput(hold(55.0f, 30.0f)));
        CHECK(probe.moves.empty());
        static_cast<void>(tree.handleInput(release(55.0f, 30.0f)));
        CHECK(probe.moves == std::vector{ math::Float2{ 55.0f, 30.0f } });
        static_cast<void>(tree.handleInput(move(300.0f, 300.0f)));
        static_cast<void>(tree.handleInput(InputFrame{}));
        probe.setDisabled(true);
        static_cast<void>(tree.handleInput(move(50.0f, 30.0f)));
        CHECK(probe.moves.size() == 1);
    }

    TEST_CASE("setFocus gives a control the focus unless it can't take it")
    {
        ControlTree tree = makeTree();
        auto& first = placed(tree.root().emplaceChild<Button>("A"), 2, 10.0f, 10.0f, 100.0f, 40.0f);
        auto& second = placed(tree.root().emplaceChild<Button>("B"), 3, 10.0f, 60.0f, 100.0f, 40.0f);
        auto& panel = placed(tree.root().emplaceChild<Control>(), 4, 200.0f, 0.0f, 200.0f, 200.0f);
        auto& inside = placed(panel.emplaceChild<Slider>(), 5, 0.0f, 0.0f, 100.0f, 20.0f);
        inside.setFocusMode(FocusMode::Click); // A script may focus what Tab skips
        auto& label = placed(tree.root().emplaceChild<Label>("Focus mode None"), 6, 10.0f, 110.0f, 100.0f, 20.0f);
        layout(tree);

        tree.setFocus(&first);
        CHECK(tree.focused() == &first);
        CHECK(first.hasFocus());
        // The keys go to it from the next frame on
        CHECK(tree.handleInput(keys(InputKey::Enter)).events == std::vector{ pressedEvent(2) });
        tree.setFocus(&inside);
        CHECK(tree.focused() == &inside);
        CHECK_FALSE(first.hasFocus());
        tree.setFocus(nullptr);
        CHECK(tree.focused() == nullptr);
        CHECK_FALSE(inside.hasFocus());

        // A control that can't take it leaves the focus where it was
        tree.setFocus(&second);
        SUBCASE("focus mode None")
        {
            tree.setFocus(&label);
            CHECK_FALSE(label.hasFocus());
        }
        SUBCASE("disabled")
        {
            first.setDisabled(true);
            tree.setFocus(&first);
            CHECK_FALSE(first.hasFocus());
        }
        SUBCASE("invisible")
        {
            first.setVisible(false);
            tree.setFocus(&first);
            CHECK_FALSE(first.hasFocus());
        }
        SUBCASE("below an invisible control")
        {
            panel.setVisible(false);
            tree.setFocus(&inside);
            CHECK_FALSE(inside.hasFocus());
        }
        SUBCASE("not in this tree")
        {
            Button stray{ "Stray" };
            tree.setFocus(&stray);
            CHECK_FALSE(stray.hasFocus());
        }
        CHECK(tree.focused() == &second);
        CHECK(second.hasFocus());
        CHECK(tree.handleInput(InputFrame{}).keysConsumed == (InputKey::Tab | InputKey::Enter | InputKey::Space));
    }

    TEST_CASE("the clipboard text a control hands over reaches the result")
    {
        ControlTree tree = makeTree();
        auto& field = placed(tree.root().emplaceChild<Probe>(), 2, 10.0f, 10.0f, 100.0f, 40.0f);
        field.reads = InputKey::Copy;
        field.copies = "copied";
        auto& other = placed(tree.root().emplaceChild<Probe>(), 3, 10.0f, 60.0f, 100.0f, 40.0f);
        other.setFocusMode(FocusMode::None);
        layout(tree);
        tree.setFocus(&field);

        CHECK(tree.handleInput(keys(InputKey::Copy)).clipboard == std::optional<std::string>{ "copied" });
        // No control set one
        CHECK_FALSE(tree.handleInput(InputFrame{}).clipboard.has_value());
        CHECK_FALSE(tree.handleInput(keys(InputKey::Enter)).clipboard.has_value());

        // Two controls in one frame: the last one set stays
        other.pressCopies = "pressed";
        InputFrame both = press(50.0f, 80.0f);
        CHECK(tree.handleInput(both).clipboard == std::optional<std::string>{ "pressed" });
        both.keysPressed = InputKey::Copy;
        CHECK(tree.handleInput(both).clipboard == std::optional<std::string>{ "copied" });
    }

    TEST_CASE("a press, a wheel step and a key carry whether Shift is held")
    {
        ControlTree tree = makeTree();
        auto& probe = placed(tree.root().emplaceChild<Probe>(), 2, 10.0f, 10.0f, 100.0f, 40.0f);
        probe.reads = InputKey::Left;
        layout(tree);

        InputFrame frame = press(50.0f, 30.0f);
        frame.wheel = { 0.0f, 1.0f };
        frame.keysPressed = InputKey::Left;
        tree.handleInput(frame);
        frame.shiftDown = true;
        tree.handleInput(frame);

        const InputModifiers none{};
        const InputModifiers shift{ .shift = true };
        CHECK(probe.modifiersGot == std::vector{ none, none, none, shift, shift, shift });
        CHECK(probe.clicks.size() == 2);
        CHECK(probe.wheels.size() == 2);
        CHECK(probe.keys.size() == 2);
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
