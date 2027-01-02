#include <doctest/doctest.h>

import std;
import aegis.math;
import aegis.platform;

namespace
{
using namespace aegis::platform;

auto down(Key key, Modifiers mods = Modifiers::None) -> InputEvent
{
    return KeyEvent{ key, KeyAction::Press, mods };
}
auto up(Key key) -> InputEvent
{
    return KeyEvent{ key, KeyAction::Release, Modifiers::None };
}
auto repeat(Key key) -> InputEvent
{
    return KeyEvent{ key, KeyAction::Repeat, Modifiers::None };
}
auto click(MouseButton button) -> InputEvent
{
    return MouseButtonEvent{ button, KeyAction::Press, Modifiers::None };
}
auto unclick(MouseButton button) -> InputEvent
{
    return MouseButtonEvent{ button, KeyAction::Release, Modifiers::None };
}
auto moveTo(double x, double y) -> InputEvent
{
    return CursorEvent{ x, y };
}
auto gamepadWith(std::initializer_list<GamepadButton> buttons, float rightTrigger = 0.0f) -> InputEvent
{
    GamepadEvent gamepad{ .connected = true };
    for (const auto button : buttons)
        gamepad.buttons[static_cast<std::size_t>(button)] = true;
    gamepad.axes[static_cast<std::size_t>(GamepadAxis::RightTrigger)] = rightTrigger;
    return gamepad;
}

// A frame's input and the step input that gathers it, as the ScriptSystem keeps them
struct StepInput
{
    // One frame in which the events happen, with 'captured' keys
    void play(std::initializer_list<InputEvent> events, std::span<const Key> captured = {})
    {
        frame.beginFrame();
        for (const auto& event : events)
            frame.apply(event);
        frame.setCaptured(false, false, captured);
        step.accumulate(frame);
    }

    InputState frame;
    InputState step;
};
}

TEST_SUITE("platform::InputState")
{
    TEST_CASE("starts with nothing down")
    {
        InputState state;
        CHECK_FALSE(state.keyDown(Key::W));
        CHECK_FALSE(state.mouseDown(MouseButton::Left));
        CHECK(state.cursorDelta().x == 0.0);
        CHECK(state.scroll().y == 0.0);
        CHECK(state.modifiers() == Modifiers::None);
    }

    TEST_CASE("reports a key as down and pressed in the frame it went down")
    {
        InputState state;
        state.beginFrame();
        state.apply(down(Key::W));

        CHECK(state.keyDown(Key::W));
        CHECK(state.keyPressed(Key::W));
        CHECK_FALSE(state.keyReleased(Key::W));
        CHECK_FALSE(state.keyDown(Key::S));
    }

    TEST_CASE("keeps a held key down but no longer pressed in the next frame")
    {
        InputState state;
        state.beginFrame();
        state.apply(down(Key::W));
        state.beginFrame();

        CHECK(state.keyDown(Key::W));
        CHECK_FALSE(state.keyPressed(Key::W));
    }

    TEST_CASE("reports a key as released in the frame it went up")
    {
        InputState state;
        state.beginFrame();
        state.apply(down(Key::W));
        state.beginFrame();
        state.apply(up(Key::W));

        CHECK_FALSE(state.keyDown(Key::W));
        CHECK(state.keyReleased(Key::W));

        state.beginFrame();
        CHECK_FALSE(state.keyReleased(Key::W));
    }

    TEST_CASE("counts a key repeat as a repeat, not as a press")
    {
        InputState state;
        state.beginFrame();
        state.apply(down(Key::W));
        state.beginFrame();
        state.apply(repeat(Key::W));

        CHECK(state.keyDown(Key::W));
        CHECK_FALSE(state.keyPressed(Key::W));
        CHECK(state.keyRepeated(Key::W));
    }

    TEST_CASE("reports a key repeat only in the frame it came")
    {
        InputState state;
        state.beginFrame();
        state.apply(down(Key::W));
        CHECK_FALSE(state.keyRepeated(Key::W));

        state.beginFrame();
        state.apply(repeat(Key::W));
        CHECK(state.keyRepeated(Key::W));
        CHECK_FALSE(state.keyRepeated(Key::S));

        state.beginFrame();
        CHECK(state.keyDown(Key::W));
        CHECK_FALSE(state.keyRepeated(Key::W));
    }

    TEST_CASE("reports no key repeat while the keyboard is captured")
    {
        InputState state;
        state.beginFrame();
        state.apply(down(Key::W));
        state.beginFrame();
        state.apply(repeat(Key::W));
        state.setCaptured(true, false);

        CHECK_FALSE(state.keyRepeated(Key::W));
        state.setCaptured(false, false);
        CHECK(state.keyRepeated(Key::W));
    }

    TEST_CASE("sees a key pressed and released within one frame")
    {
        InputState state;
        state.beginFrame();
        state.apply(down(Key::W));
        state.apply(up(Key::W));

        CHECK_FALSE(state.keyDown(Key::W));
        CHECK(state.keyPressed(Key::W));
        CHECK(state.keyReleased(Key::W));
    }

    TEST_CASE("ignores Key::Unknown and out of range keys")
    {
        InputState state;
        state.beginFrame();
        state.apply(down(Key::Unknown));
        state.apply(down(static_cast<Key>(100000)));

        CHECK_FALSE(state.keyDown(Key::Unknown));
        CHECK_FALSE(state.keyPressed(Key::Unknown));
        CHECK_FALSE(state.keyDown(static_cast<Key>(100000)));
    }

    TEST_CASE("tracks mouse buttons like keys")
    {
        InputState state;
        state.beginFrame();
        state.apply(click(MouseButton::Right));
        CHECK(state.mouseDown(MouseButton::Right));
        CHECK(state.mousePressed(MouseButton::Right));
        CHECK_FALSE(state.mouseDown(MouseButton::Left));

        state.beginFrame();
        CHECK(state.mouseDown(MouseButton::Right));
        CHECK_FALSE(state.mousePressed(MouseButton::Right));

        state.apply(unclick(MouseButton::Right));
        CHECK_FALSE(state.mouseDown(MouseButton::Right));
        CHECK(state.mouseReleased(MouseButton::Right));
    }

    TEST_CASE("takes the first cursor position as a start and not a movement")
    {
        InputState state;
        state.beginFrame();
        state.apply(moveTo(100.0, 50.0));

        CHECK(state.cursor().x == 100.0);
        CHECK(state.cursor().y == 50.0);
        CHECK(state.cursorDelta().x == 0.0);
        CHECK(state.cursorDelta().y == 0.0);
    }

    TEST_CASE("sums the cursor movement of a frame and clears it for the next")
    {
        InputState state;
        state.placeCursor({ 10.0, 10.0 });
        state.beginFrame();
        state.apply(moveTo(14.0, 10.0));
        state.apply(moveTo(15.0, 7.0));

        CHECK(state.cursorDelta().x == 5.0);
        CHECK(state.cursorDelta().y == -3.0);
        CHECK(state.cursor().x == 15.0);

        state.beginFrame();
        CHECK(state.cursorDelta().x == 0.0);
        CHECK(state.cursor().x == 15.0);
    }

    TEST_CASE("sums the scroll of a frame and clears it for the next")
    {
        InputState state;
        state.beginFrame();
        state.apply(ScrollEvent{ 0.0, 1.0 });
        state.apply(ScrollEvent{ 0.5, 2.0 });

        CHECK(state.scroll().x == 0.5);
        CHECK(state.scroll().y == 3.0);

        state.beginFrame();
        CHECK(state.scroll().y == 0.0);
    }

    TEST_CASE("takes the modifiers from the last key event")
    {
        InputState state;
        state.beginFrame();
        state.apply(down(Key::A, Modifiers::Control | Modifiers::Shift));
        CHECK(state.modifiers() == (Modifiers::Control | Modifiers::Shift));

        state.apply(up(Key::A));
        CHECK(state.modifiers() == Modifiers::None);
    }

    TEST_CASE("reports no keyboard input while the keyboard is captured")
    {
        InputState state;
        state.beginFrame();
        state.apply(down(Key::W, Modifiers::Shift));
        state.setCaptured(true, false);

        CHECK(state.keyboardCaptured());
        CHECK_FALSE(state.keyDown(Key::W));
        CHECK_FALSE(state.keyPressed(Key::W));
        CHECK(state.modifiers() == Modifiers::None);

        state.setCaptured(false, false);
        CHECK(state.keyDown(Key::W)); // Still held underneath
    }

    TEST_CASE("a captured key reads as up while the other keys still read")
    {
        InputState state;
        state.beginFrame();
        state.apply(down(Key::Space));
        state.apply(down(Key::W));
        const std::array captured{ Key::Space };
        state.setCaptured(false, false, captured);

        CHECK_FALSE(state.keyboardCaptured());
        CHECK(state.keyCaptured(Key::Space));
        CHECK_FALSE(state.keyCaptured(Key::W));
        CHECK_FALSE(state.keyDown(Key::Space));
        CHECK_FALSE(state.keyPressed(Key::Space));
        CHECK(state.keyDown(Key::W));
        CHECK(state.keyPressed(Key::W));

        state.beginFrame();
        state.apply(up(Key::Space));
        state.setCaptured(false, false, captured);
        CHECK_FALSE(state.keyReleased(Key::Space));

        state.beginFrame();
        state.apply(down(Key::Space));
        state.apply(repeat(Key::Space));
        state.setCaptured(false, false, captured);
        CHECK_FALSE(state.keyRepeated(Key::Space));
        // A capture without the keys releases them
        state.setCaptured(false, false);
        CHECK(state.keyDown(Key::Space));
        CHECK(state.keyRepeated(Key::Space));
    }

    TEST_CASE("typed characters become the frame's text as UTF-8 until the next frame")
    {
        InputState state;
        CHECK(state.text().empty());
        state.beginFrame();
        // One, two, three and four bytes: a, e acute, the euro sign and an emoji
        for (const char32_t codepoint : { U'a', U'\u00E9', U'\u20AC', U'\U0001F600' })
            state.apply(CharEvent{ codepoint });
        CHECK(state.text() == "a\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80");

        // A key types nothing by itself: the platform sends the character beside it
        state.apply(down(Key::B));
        CHECK(state.text() == "a\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80");

        state.beginFrame();
        CHECK(state.text().empty());
        state.apply(CharEvent{ U'z' });
        CHECK(state.text() == "z");
    }

    TEST_CASE("a code point that is no Unicode scalar value types nothing")
    {
        InputState state;
        state.beginFrame();
        state.apply(CharEvent{ static_cast<char32_t>(0xD800) }); // A lone surrogate
        state.apply(CharEvent{ static_cast<char32_t>(0xDFFF) });
        state.apply(CharEvent{ static_cast<char32_t>(0x110000) }); // Past the last code point
        CHECK(state.text().empty());
        state.apply(CharEvent{ U'\uD7FF' });
        state.apply(CharEvent{ U'\uE000' });
        state.apply(CharEvent{ U'\U0010FFFF' });
        CHECK(state.text() == "\xED\x9F\xBF\xEE\x80\x80\xF4\x8F\xBF\xBF");
    }

    TEST_CASE("reports no typed text while the keyboard or the text is captured")
    {
        InputState state;
        state.beginFrame();
        state.apply(CharEvent{ U'q' });

        state.setCaptured(true, false);
        CHECK(state.text().empty());
        state.setCaptured(false, false, {}, true);
        CHECK(state.textCaptured());
        CHECK(state.text().empty());
        // The mouse's capture and a single key's leave the text
        const std::array captured{ Key::Q };
        state.setCaptured(false, true, captured);
        CHECK_FALSE(state.textCaptured());
        CHECK(state.text() == "q");
        state.setCaptured(false, false);
        CHECK(state.text() == "q"); // Still this frame's underneath
    }

    TEST_CASE("the text capture hides every key and leaves the gamepad readable")
    {
        InputMap map;
        REQUIRE(map.addAction("Jump", { Key::Space, GamepadButton::A }));
        REQUIRE(map.addAxis("Move", { { .source = AxisPair{ Key::A, Key::D } }, { .source = GamepadAxis::LeftX } }));
        InputState state;
        state.setMap(std::move(map));
        state.beginFrame();
        state.apply(down(Key::Space, Modifiers::Shift));
        state.apply(down(Key::D));
        state.apply(repeat(Key::D));
        GamepadEvent gamepad{ .connected = true };
        gamepad.buttons[static_cast<std::size_t>(GamepadButton::B)] = true;
        gamepad.axes[static_cast<std::size_t>(GamepadAxis::LeftY)] = -0.75f;
        state.apply(gamepad);
        state.setCaptured(false, false, {}, true);

        CHECK_FALSE(state.keyboardCaptured());
        CHECK(state.keyCaptured(Key::Space));
        CHECK(state.keyCaptured(Key::F5)); // Every key, not a list
        CHECK_FALSE(state.keyDown(Key::Space));
        CHECK_FALSE(state.keyPressed(Key::Space));
        CHECK_FALSE(state.keyDown(Key::D));
        CHECK_FALSE(state.keyRepeated(Key::D));
        CHECK(state.modifiers() == Modifiers::None);
        // The keys' halves of the map read as up, and the gamepad's don't
        CHECK_FALSE(state.action("Jump").down());
        CHECK(state.axis("Move") == 0.0f);
        CHECK(state.gamepadDown(GamepadButton::B));
        CHECK(state.gamepadPressed(GamepadButton::B));
        CHECK(state.gamepadAxis(GamepadAxis::LeftY) == -0.75f);

        state.beginFrame();
        gamepad.buttons[static_cast<std::size_t>(GamepadButton::A)] = true;
        gamepad.axes[static_cast<std::size_t>(GamepadAxis::LeftX)] = 1.0f;
        state.apply(gamepad);
        state.setCaptured(false, false, {}, true);
        CHECK(state.action("Jump").pressed());
        CHECK(state.axis("Move") == 1.0f);

        // The whole keyboard's capture still takes the gamepad with it
        state.setCaptured(true, false, {}, true);
        CHECK_FALSE(state.gamepadDown(GamepadButton::B));
        CHECK_FALSE(state.action("Jump").down());

        state.setCaptured(false, false);
        CHECK(state.keyDown(Key::Space)); // Still held underneath
        CHECK(state.keyDown(Key::D));
    }

    TEST_CASE("a binding's scale multiplies a gamepad axis after its dead zone, and a pair")
    {
        const AxisPair keys{ Key::A, Key::D };
        InputMap map; // With the default dead zone of 0.15, where 0.575 reads 0.5
        REQUIRE(map.addAxis("StickInverted", { { .source = GamepadAxis::LeftX, .scale = -1.0f } }));
        REQUIRE(map.addAxis("StickHalved", { { .source = GamepadAxis::LeftX, .scale = 0.5f } }));
        REQUIRE(map.addAxis("StickTripled", { { .source = GamepadAxis::LeftX, .scale = 3.0f } }));
        REQUIRE(map.addAxis("KeysInverted", { { .source = keys, .scale = -1.0f } }));
        REQUIRE(map.addAxis("KeysHalved", { { .source = keys, .scale = 0.5f } }));
        REQUIRE(map.addAxis("KeysTripled", { { .source = keys, .scale = 3.0f } }));
        InputState state;
        state.setMap(std::move(map));
        state.beginFrame();
        GamepadEvent gamepad{ .connected = true };
        auto& stick = gamepad.axes[static_cast<std::size_t>(GamepadAxis::LeftX)];

        stick = 0.575f;
        state.apply(gamepad);
        state.apply(down(Key::D));
        CHECK(state.axis("StickInverted") == doctest::Approx(-0.5f));
        CHECK(state.axis("StickHalved") == doctest::Approx(0.25f));
        CHECK(state.axis("StickTripled") == 1.0f); // Clamped
        CHECK(state.axis("KeysInverted") == -1.0f);
        CHECK(state.axis("KeysHalved") == 0.5f);
        CHECK(state.axis("KeysTripled") == 1.0f);

        stick = -0.575f;
        state.apply(gamepad);
        CHECK(state.axis("StickInverted") == doctest::Approx(0.5f));
        CHECK(state.axis("StickTripled") == -1.0f);

        stick = 0.1f; // Inside the dead zone, which a scale doesn't lift it out of
        state.apply(gamepad);
        CHECK(state.axis("StickTripled") == 0.0f);
    }

    TEST_CASE("the binding with the largest magnitude wins after scaling")
    {
        InputMap map;
        REQUIRE(map.addAxis("Move", { { .source = AxisPair{ Key::A, Key::D }, .scale = 0.25f }, { .source = GamepadAxis::LeftX, .scale = -1.0f } }));
        InputState state;
        state.setMap(std::move(map));
        state.beginFrame();
        GamepadEvent gamepad{ .connected = true };
        gamepad.axes[static_cast<std::size_t>(GamepadAxis::LeftX)] = 0.575f;
        state.apply(gamepad);
        state.apply(down(Key::D));
        // The keys' 1 is the larger one unscaled, and reads 0.25 against the stick's -0.5
        CHECK(state.axis("Move") == doctest::Approx(-0.5f));

        gamepad.axes[static_cast<std::size_t>(GamepadAxis::LeftX)] = 0.2f;
        state.apply(gamepad);
        CHECK(state.axis("Move") == 0.25f);
    }

    TEST_CASE("axis2 reads two axes as a vector at most 1 long")
    {
        InputMap map;
        REQUIRE(map.addAxis("MoveX", { { .source = AxisPair{ Key::A, Key::D } }, { .source = GamepadAxis::LeftX } }));
        REQUIRE(map.addAxis("MoveY", { { .source = AxisPair{ Key::S, Key::W } }, { .source = GamepadAxis::LeftY } }));
        map.setDeadZone(0.0f);
        InputState state;
        state.setMap(std::move(map));
        CHECK(state.axis2("MoveX", "MoveY") == aegis::math::Float2{ 0.0f, 0.0f });

        // One key: the axes as they are, in the order asked for
        state.beginFrame();
        state.apply(down(Key::A));
        CHECK(state.axis2("MoveX", "MoveY") == aegis::math::Float2{ -1.0f, 0.0f });
        CHECK(state.axis2("MoveY", "MoveX") == aegis::math::Float2{ 0.0f, -1.0f });

        // Two keys: the diagonal is no longer than one key's
        state.beginFrame();
        state.apply(down(Key::W));
        const auto diagonal = state.axis2("MoveX", "MoveY");
        CHECK(diagonal.x == doctest::Approx(-std::sqrt(0.5f)));
        CHECK(diagonal.y == doctest::Approx(std::sqrt(0.5f)));

        // A stick pushed half-way stays half, and one pushed into the corner of its square is shortened
        const auto stick = [](float x, float y) {
            GamepadEvent gamepad{ .connected = true };
            gamepad.axes[static_cast<std::size_t>(GamepadAxis::LeftX)] = x;
            gamepad.axes[static_cast<std::size_t>(GamepadAxis::LeftY)] = y;
            return gamepad;
        };
        state.beginFrame();
        state.apply(up(Key::A));
        state.apply(up(Key::W));
        state.apply(stick(0.5f, 0.25f));
        CHECK(state.axis2("MoveX", "MoveY") == aegis::math::Float2{ 0.5f, 0.25f });
        state.beginFrame();
        state.apply(stick(1.0f, 0.75f));
        const auto corner = state.axis2("MoveX", "MoveY");
        CHECK(corner.x == doctest::Approx(0.8f));
        CHECK(corner.y == doctest::Approx(0.6f));
    }

    TEST_CASE("the cursor has no position until one is placed or moved to")
    {
        InputState placed;
        CHECK_FALSE(placed.hasCursor());
        placed.placeCursor({ 4.0, 5.0 });
        CHECK(placed.hasCursor());

        InputState moved;
        moved.beginFrame();
        moved.apply(down(Key::W));
        CHECK_FALSE(moved.hasCursor());
        moved.apply(moveTo(1.0, 2.0));
        CHECK(moved.hasCursor());
        moved.beginFrame();
        CHECK(moved.hasCursor()); // It stays where it was
    }

    TEST_CASE("reports no mouse input while the mouse is captured but keeps the cursor position")
    {
        InputState state;
        state.placeCursor({ 0.0, 0.0 });
        state.beginFrame();
        state.apply(click(MouseButton::Left));
        state.apply(moveTo(8.0, 9.0));
        state.apply(ScrollEvent{ 0.0, 1.0 });
        state.apply(down(Key::W));
        state.setCaptured(false, true);

        CHECK(state.mouseCaptured());
        CHECK_FALSE(state.mouseDown(MouseButton::Left));
        CHECK(state.cursorDelta().x == 0.0);
        CHECK(state.scroll().y == 0.0);
        CHECK(state.cursor().x == 8.0);
        CHECK(state.keyDown(Key::W)); // The keyboard is not captured
    }

    TEST_CASE("firstPressed gives a key pressed this frame, captured or not")
    {
        InputState state;
        state.beginFrame();
        CHECK_FALSE(state.firstPressed().has_value());
        state.apply(down(Key::W));
        CHECK(state.firstPressed() == InputSource{ Key::W });
        state.setCaptured(true, true);
        CHECK_FALSE(state.keyPressed(Key::W));
        CHECK(state.firstPressed() == InputSource{ Key::W });
        const std::array captured{ Key::W };
        state.setCaptured(false, false, captured);
        CHECK(state.firstPressed() == InputSource{ Key::W });
        state.setCaptured(false, false, {}, true);
        CHECK(state.firstPressed() == InputSource{ Key::W });
    }

    TEST_CASE("firstPressed gives nothing in a frame without a press")
    {
        InputState state;
        state.beginFrame();
        state.apply(down(Key::W));
        state.apply(click(MouseButton::Left));
        state.apply(gamepadWith({ GamepadButton::Start }, 1.0f));

        state.beginFrame(); // All still held
        state.apply(repeat(Key::W));
        state.apply(gamepadWith({ GamepadButton::Start }, 1.0f));
        state.apply(moveTo(5.0, 5.0));
        state.apply(ScrollEvent{ 0.0, 1.0 });
        CHECK_FALSE(state.firstPressed().has_value());

        state.beginFrame();
        state.apply(up(Key::W));
        state.apply(gamepadWith({}));
        CHECK_FALSE(state.firstPressed().has_value());
    }

    TEST_CASE("firstPressed takes keys before mouse buttons, gamepad buttons and axes, each in enum order")
    {
        InputState state;
        state.beginFrame();
        state.apply(gamepadWith({}, 0.4f)); // Not past half way
        CHECK_FALSE(state.firstPressed().has_value());
        state.apply(gamepadWith({}, 1.0f));
        CHECK(state.firstPressed() == InputSource{ GamepadAxis::RightTrigger });
        state.apply(gamepadWith({ GamepadButton::Start, GamepadButton::B }, 1.0f));
        CHECK(state.firstPressed() == InputSource{ GamepadButton::B });
        state.apply(click(MouseButton::Right));
        CHECK(state.firstPressed() == InputSource{ MouseButton::Right });
        state.apply(down(Key::Escape));
        state.apply(down(Key::Space));
        CHECK(state.firstPressed() == InputSource{ Key::Space });
    }

    TEST_CASE("firstPressed passes over a key code without a name")
    {
        InputState state;
        state.beginFrame();
        state.apply(down(static_cast<Key>(33))); // No key of the enum
        CHECK_FALSE(state.firstPressed().has_value());
        state.apply(down(Key::W));
        CHECK(state.firstPressed() == InputSource{ Key::W });
    }

    TEST_CASE("a step input gathers the edges of the frames since the last step")
    {
        StepInput input;
        input.play({ down(Key::W), click(MouseButton::Left) });
        input.play({ down(Key::S), repeat(Key::W) });

        CHECK(input.step.keyDown(Key::W));
        CHECK(input.step.keyPressed(Key::W));
        CHECK(input.step.keyRepeated(Key::W));
        CHECK(input.step.keyPressed(Key::S));
        CHECK(input.step.mouseDown(MouseButton::Left));
        CHECK(input.step.mousePressed(MouseButton::Left));
        CHECK_FALSE(input.step.keyReleased(Key::W));

        input.step.endStep();
        CHECK(input.step.keyDown(Key::W));
        CHECK(input.step.mouseDown(MouseButton::Left));
        CHECK_FALSE(input.step.keyPressed(Key::W));
        CHECK_FALSE(input.step.keyRepeated(Key::W));
        CHECK_FALSE(input.step.mousePressed(MouseButton::Left));

        input.play({ up(Key::W), unclick(MouseButton::Left) });
        input.play({});
        CHECK_FALSE(input.step.keyDown(Key::W));
        CHECK(input.step.keyReleased(Key::W));
        CHECK(input.step.mouseReleased(MouseButton::Left));
    }

    TEST_CASE("a step input sees a key tapped between two steps as pressed and released")
    {
        InputMap map;
        REQUIRE(map.addAction("Jump", { Key::Space }));
        StepInput input;
        input.frame.setMap(std::move(map));
        input.play({ down(Key::Space) });
        input.play({ up(Key::Space) });
        input.play({});

        CHECK_FALSE(input.step.keyDown(Key::Space));
        CHECK(input.step.keyPressed(Key::Space));
        CHECK(input.step.keyReleased(Key::Space));
        CHECK_FALSE(input.step.action("Jump").down());
        CHECK(input.step.action("Jump").pressed());
        CHECK(input.step.action("Jump").released());

        input.step.endStep();
        CHECK_FALSE(input.step.action("Jump").pressed());
        CHECK_FALSE(input.step.action("Jump").released());
    }

    TEST_CASE("a step input's action is no new press while one of its inputs was down at the last step")
    {
        InputMap map;
        REQUIRE(map.addAction("Jump", { Key::Space, GamepadButton::A }));
        StepInput input;
        input.frame.setMap(std::move(map));
        input.play({ down(Key::Space) });
        CHECK(input.step.action("Jump").pressed());
        input.step.endStep();

        input.play({ gamepadWith({ GamepadButton::A }) });
        input.play({ up(Key::Space) });
        CHECK(input.step.gamepadPressed(GamepadButton::A));
        CHECK(input.step.action("Jump").down());
        CHECK_FALSE(input.step.action("Jump").pressed());
        CHECK_FALSE(input.step.action("Jump").released());
    }

    TEST_CASE("a step input leaves out a captured key's press, also once the capture ends")
    {
        InputMap map;
        REQUIRE(map.addAction("Pause", { Key::Escape }));
        StepInput input;
        input.frame.setMap(std::move(map));
        const std::array captured{ Key::Escape };
        input.play({ down(Key::Escape), down(Key::W) }, captured);
        input.play({}); // Before the step, and the key is still held

        CHECK(input.step.keyDown(Key::Escape));
        CHECK_FALSE(input.step.keyPressed(Key::Escape));
        CHECK_FALSE(input.step.action("Pause").pressed());
        CHECK(input.step.keyPressed(Key::W));
    }

    TEST_CASE("a step input leaves out what a captured keyboard, gamepad and mouse did")
    {
        InputMap map;
        REQUIRE(map.addAction("Pause", { GamepadButton::Start, GamepadAxis::RightTrigger }));
        StepInput input;
        input.frame.setMap(std::move(map));
        input.frame.placeCursor({ 1.0, 1.0 });
        input.frame.beginFrame();
        input.frame.apply(down(Key::S));
        input.frame.apply(gamepadWith({ GamepadButton::Start }, 1.0f));
        input.frame.apply(click(MouseButton::Left));
        input.frame.apply(moveTo(5.0, 5.0));
        input.frame.apply(ScrollEvent{ 0.0, 1.0 });
        input.frame.apply(CharEvent{ U's' });
        input.frame.setCaptured(true, true);
        input.step.accumulate(input.frame);
        CHECK_FALSE(input.step.keyDown(Key::S)); // The step has the capture too
        CHECK_FALSE(input.step.mouseDown(MouseButton::Left));

        input.play({}); // The capture ends, with everything still held
        CHECK(input.step.keyDown(Key::S));
        CHECK(input.step.gamepadDown(GamepadButton::Start));
        CHECK(input.step.mouseDown(MouseButton::Left));
        CHECK(input.step.action("Pause").down());
        CHECK_FALSE(input.step.keyPressed(Key::S));
        CHECK_FALSE(input.step.gamepadPressed(GamepadButton::Start));
        CHECK_FALSE(input.step.mousePressed(MouseButton::Left));
        CHECK_FALSE(input.step.action("Pause").pressed());
        CHECK(input.step.cursorDelta().x == 0.0);
        CHECK(input.step.scroll().y == 0.0);
        CHECK(input.step.text().empty());
    }

    TEST_CASE("a step input sees a gamepad button and trigger tapped between two steps")
    {
        InputMap map;
        REQUIRE(map.addAction("Jump", { GamepadButton::A }));
        REQUIRE(map.addAction("Fire", { GamepadAxis::RightTrigger }));
        StepInput input;
        input.frame.setMap(std::move(map));
        input.play({ gamepadWith({}) });
        input.step.endStep();
        input.play({ gamepadWith({ GamepadButton::A }, 1.0f) });
        input.play({ gamepadWith({}) });

        CHECK_FALSE(input.step.gamepadDown(GamepadButton::A));
        CHECK(input.step.gamepadPressed(GamepadButton::A));
        CHECK(input.step.gamepadReleased(GamepadButton::A));
        for (const std::string_view action : { "Jump", "Fire" })
        {
            CAPTURE(action);
            CHECK_FALSE(input.step.action(action).down());
            CHECK(input.step.action(action).pressed());
            CHECK(input.step.action(action).released());
        }

        input.step.endStep();
        CHECK_FALSE(input.step.gamepadPressed(GamepadButton::A));
        CHECK_FALSE(input.step.action("Fire").pressed());

        // Held over a step: pressed in it alone
        input.play({ gamepadWith({ GamepadButton::A }, 1.0f) });
        CHECK(input.step.gamepadPressed(GamepadButton::A));
        input.step.endStep();
        input.play({ gamepadWith({ GamepadButton::A }, 1.0f) });
        CHECK(input.step.gamepadDown(GamepadButton::A));
        CHECK(input.step.action("Fire").down());
        CHECK_FALSE(input.step.gamepadPressed(GamepadButton::A));
        CHECK_FALSE(input.step.action("Fire").pressed());
    }

    TEST_CASE("a step input sums the cursor movement, the scroll and the text since the last step")
    {
        StepInput input;
        input.frame.placeCursor({ 10.0, 10.0 });
        input.play({ moveTo(12.0, 11.0), ScrollEvent{ 0.0, 1.0 }, CharEvent{ U'a' } });
        input.play({ moveTo(15.0, 15.0), ScrollEvent{ 0.5, 2.0 }, CharEvent{ U'b' } });

        CHECK(input.step.cursor().x == 15.0);
        CHECK(input.step.cursorDelta().x == 5.0);
        CHECK(input.step.cursorDelta().y == 5.0);
        CHECK(input.step.scroll().x == 0.5);
        CHECK(input.step.scroll().y == 3.0);
        CHECK(input.step.text() == "ab");

        input.step.endStep();
        CHECK(input.step.cursor().x == 15.0);
        CHECK(input.step.cursorDelta().x == 0.0);
        CHECK(input.step.scroll().y == 0.0);
        CHECK(input.step.text().empty());
    }
}
