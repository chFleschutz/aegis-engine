#include <doctest/doctest.h>

import std;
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
        REQUIRE(map.addAxis("Move", { AxisPair{ Key::A, Key::D }, GamepadAxis::LeftX }));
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
}
