module;
#include <GLFW/glfw3.h>

export module aegis.platform:input_state;
import std;
import aegis.math;
import :key;
import :input_map;

export namespace aegis::platform
{
/// @brief In screen coordinates, relative to the window's top-left corner.
struct CursorPosition
{
    double x{ 0.0 };
    double y{ 0.0 };
};

struct KeyEvent
{
    Key key{ Key::Unknown };
    KeyAction action{ KeyAction::Release };
    Modifiers modifiers{ Modifiers::None };
};

struct MouseButtonEvent
{
    MouseButton button{ MouseButton::Left };
    KeyAction action{ KeyAction::Release };
    Modifiers modifiers{ Modifiers::None };
};

/// @brief The cursor moved to a position, in the units of CursorPosition.
struct CursorEvent
{
    double x{ 0.0 };
    double y{ 0.0 };
};

struct ScrollEvent
{
    double x{ 0.0 };
    double y{ 0.0 };
};

inline constexpr std::size_t GAMEPAD_BUTTON_COUNT = GLFW_GAMEPAD_BUTTON_LAST + 1;
inline constexpr std::size_t GAMEPAD_AXIS_COUNT = GLFW_GAMEPAD_AXIS_LAST + 1;

/// @brief The whole state of the gamepad, polled once a frame (gamepads send no events). Indexed by GamepadButton and
///        GamepadAxis; the axes in InputState's ranges (triggers from 0 to 1, see GamepadAxis). A gamepad that is not
///        connected has nothing down and every axis at 0.
struct GamepadEvent
{
    bool connected{ false };
    std::array<bool, GAMEPAD_BUTTON_COUNT> buttons{};
    std::array<float, GAMEPAD_AXIS_COUNT> axes{};
};

/// @brief A character was typed: one Unicode code point, as the keyboard layout made it from the keys (dead keys and
///        an input method's committed text included). Control keys type none: Enter, Backspace and Ctrl+A are key events
///        only.
struct CharEvent
{
    char32_t codepoint{ U'\0' };
};

using InputEvent = std::variant<KeyEvent, MouseButtonEvent, CursorEvent, ScrollEvent, GamepadEvent, CharEvent>;

/// @brief An input action this frame: down while any of its inputs is; pressed in the frame it went down, released in
///        the frame it went up (both for an input tapped within one frame). Another input going down while the
///        action is already down is no new press. A step input's action reads the same from fixed step to fixed step.
class ActionState
{
public:
    ActionState() = default;
    ActionState(bool down, bool pressed, bool released) :
        m_down{ down },
        m_pressed{ pressed },
        m_released{ released }
    {
    }

    [[nodiscard]] auto down() const -> bool { return m_down; }
    [[nodiscard]] auto pressed() const -> bool { return m_pressed; }
    [[nodiscard]] auto released() const -> bool { return m_released; }

private:
    bool m_down{ false };
    bool m_pressed{ false };
    bool m_released{ false };
};

/// @brief What the keyboard, mouse and gamepad did, as a plain value built from events: no window, no GLFW.
///
/// Call beginFrame once per frame, then apply the frame's events. Keys and buttons are "down" while held;
/// "pressed", "repeated" and "released" are true only for the frame in which they happened. While captured (e.g. by
/// a modal UI) the keyboard or mouse queries report nothing, so game code sees no input; the
/// cursor position stays readable. The raw state is still tracked, so releasing the capture
/// does not lose a key that is held. The gamepad counts as captured with the whole keyboard (a UI navigates with it).
/// Single keys can be captured instead (e.g. the keys a focused HUD reads): those read as up, and the other keys and
/// the gamepad are unaffected. The text capture (e.g. a focused text field) hides the typing: every key reads as up and
/// no text was typed, while the gamepad stays readable.
///
/// The input actions and axes of its InputMap are read by name (action, axis, axis2), computed from the same state and
/// capture: an input of a captured device, or a captured key, counts as up.
///
/// firstPressed alone reads past the capture: an options menu that asks for a key is what captures the keyboard.
///
/// A second InputState can gather the frames between two fixed steps into the step input: accumulate takes each frame
/// and endStep ends the step, in place of apply and beginFrame. Its "this frame" is then "since the last step".
class InputState
{
public:
    /// @brief Starts a frame: forgets what only lasted one frame (pressed, released, cursor delta, scroll, typed text).
    auto beginFrame() -> void
    {
        m_keysDownBefore = m_keysDown;
        m_buttonsDownBefore = m_buttonsDown;
        m_gamepadBefore = m_gamepad;
        m_gamepadPressed.reset();
        m_gamepadReleased.reset();
        m_axesPressed.reset();
        m_axesReleased.reset();
        m_keysPressed.reset();
        m_keysRepeated.reset();
        m_keysReleased.reset();
        m_buttonsPressed.reset();
        m_buttonsReleased.reset();
        m_cursorDelta = {};
        m_scroll = {};
        m_text.clear();
    }

    auto apply(const InputEvent& event) -> void
    {
        std::visit([this](const auto& e) { applyEvent(e); }, event);
    }

    /// @brief Adds a frame to this step input: takes what is down in 'frame', its gamepad, cursor, map and capture, and
    ///        adds what happened in it (the edges, the repeats, the cursor delta, the scroll and the typed text) to what
    ///        happened since the last endStep. What the frame's capture hides did not happen.
    auto accumulate(const InputState& frame) -> void;

    /// @brief Ends the step of this step input: forgets what happened since the last one, so the next step sees a press
    ///        only of what goes down after this.
    auto endStep() -> void { beginFrame(); }

    /// @brief Puts the cursor at 'position' without a delta (a start position, not a movement)
    auto placeCursor(CursorPosition position) -> void
    {
        m_cursor = position;
        m_hasCursor = true;
    }

    /// @brief Captures the whole keyboard (the gamepad with it), the mouse, the single 'keys' (replacing the last
    ///        call's; none by default) and the typing ('text': every key and the typed text, without the gamepad).
    auto setCaptured(bool keyboard, bool mouse, std::span<const Key> keys = {}, bool text = false) -> void
    {
        m_keyboardCaptured = keyboard;
        m_mouseCaptured = mouse;
        m_textCaptured = text;
        m_keysCaptured.reset();
        for (const Key key : keys)
        {
            if (const auto i = index<KEY_COUNT>(static_cast<int>(key)))
                m_keysCaptured.set(*i);
        }
    }

    /// @brief The input actions and axes that action and axis read.
    auto setMap(InputMap map) -> void { m_map = std::make_shared<const InputMap>(std::move(map)); }
    [[nodiscard]] auto map() const -> const InputMap& { return *m_map; }

    [[nodiscard]] auto keyboardCaptured() const -> bool { return m_keyboardCaptured; }
    [[nodiscard]] auto mouseCaptured() const -> bool { return m_mouseCaptured; }
    /// @brief True while the typing is captured by itself (setCaptured's 'text'), whatever the whole keyboard's capture.
    [[nodiscard]] auto textCaptured() const -> bool { return m_textCaptured; }
    /// @brief True while 'key' reads as up for the capture: the whole keyboard, the typing or the key alone is captured.
    [[nodiscard]] auto keyCaptured(Key key) const -> bool
    {
        const auto i = index<KEY_COUNT>(static_cast<int>(key));
        return m_keyboardCaptured || m_textCaptured || (i && m_keysCaptured[*i]);
    }

    /// @brief True while 'key' is held. Key::Unknown and keys the backend does not know are never down.
    [[nodiscard]] auto keyDown(Key key) const -> bool { return keyboardBit(m_keysDown, key); }
    /// @brief True in the frame 'key' went down (a repeat does not count: keyRepeated)
    [[nodiscard]] auto keyPressed(Key key) const -> bool { return keyboardBit(m_keysPressed, key); }
    /// @brief True in a frame in which held 'key' sent a repeat, at the platform's repeat rate (none in the frame it
    ///        went down)
    [[nodiscard]] auto keyRepeated(Key key) const -> bool { return keyboardBit(m_keysRepeated, key); }
    /// @brief True in the frame 'key' went up
    [[nodiscard]] auto keyReleased(Key key) const -> bool { return keyboardBit(m_keysReleased, key); }

    [[nodiscard]] auto mouseDown(MouseButton button) const -> bool { return mouseBit(m_buttonsDown, button); }
    [[nodiscard]] auto mousePressed(MouseButton button) const -> bool { return mouseBit(m_buttonsPressed, button); }
    [[nodiscard]] auto mouseReleased(MouseButton button) const -> bool { return mouseBit(m_buttonsReleased, button); }

    /// @brief True while a gamepad is connected, captured or not.
    [[nodiscard]] auto gamepadConnected() const -> bool { return m_gamepad.connected; }
    [[nodiscard]] auto gamepadDown(GamepadButton button) const -> bool { return !m_keyboardCaptured && gamepadBit(m_gamepad, button); }
    [[nodiscard]] auto gamepadPressed(GamepadButton button) const -> bool
    {
        const auto i = index<GAMEPAD_BUTTON_COUNT>(static_cast<int>(button));
        return !m_keyboardCaptured && i && m_gamepadPressed[*i];
    }
    [[nodiscard]] auto gamepadReleased(GamepadButton button) const -> bool
    {
        const auto i = index<GAMEPAD_BUTTON_COUNT>(static_cast<int>(button));
        return !m_keyboardCaptured && i && m_gamepadReleased[*i];
    }
    /// @brief The axis's value, without the map's dead zone (0 while the keyboard is captured)
    [[nodiscard]] auto gamepadAxis(GamepadAxis axis) const -> float { return m_keyboardCaptured ? 0.0f : gamepadValue(m_gamepad, axis); }

    /// @brief The input action 'name' of the map. An unknown name is an action that is never down, and logs a warning
    ///        the first time.
    [[nodiscard]] auto action(std::string_view name) const -> ActionState;
    /// @brief The value of the input axis 'name' of the map, from -1 to 1. An unknown name reads 0, and logs a warning
    ///        the first time.
    [[nodiscard]] auto axis(std::string_view name) const -> float;
    /// @brief The values of the input axes 'x' and 'y', as axis reads each, scaled down together to a length of 1 if they
    ///        are longer: two keys at once move no faster than one, and a stick pushed half-way stays half.
    [[nodiscard]] auto axis2(std::string_view x, std::string_view y) const -> math::Float2;

    /// @brief The input that went down this frame, for "press a key": a key, mouse button or gamepad button, or a
    ///        gamepad axis that crossed the value from which an action reads it as down. Captured inputs count too, so
    ///        it works under a menu that keeps the keyboard from scripts. Of several the first: keys, then mouse
    ///        buttons, gamepad buttons and gamepad axes, each in enum order. None without a press; a key without a name
    ///        (inputSourceName) is none.
    /// @note Ask in onUpdate: a step input never got the presses a capture hid (accumulate).
    [[nodiscard]] auto firstPressed() const -> std::optional<InputSource>;

    /// @brief Where the cursor is. Not affected by the capture.
    [[nodiscard]] auto cursor() const -> CursorPosition { return m_cursor; }
    /// @brief True once the cursor has a position: placeCursor or a CursorEvent gave one. Before, cursor() is the origin.
    [[nodiscard]] auto hasCursor() const -> bool { return m_hasCursor; }
    /// @brief How far the cursor moved this frame (zero while the mouse is captured)
    [[nodiscard]] auto cursorDelta() const -> CursorPosition { return m_mouseCaptured ? CursorPosition{} : m_cursorDelta; }
    /// @brief How far the wheel scrolled this frame (zero while the mouse is captured)
    [[nodiscard]] auto scroll() const -> CursorPosition { return m_mouseCaptured ? CursorPosition{} : m_scroll; }
    /// @brief The modifiers of the last key or button event (zero while the keyboard or the typing is captured)
    [[nodiscard]] auto modifiers() const -> Modifiers { return m_keyboardCaptured || m_textCaptured ? Modifiers::None : m_modifiers; }
    /// @brief The text typed this frame, UTF-8, in the order it was typed (empty while the keyboard or the typing is
    ///        captured). Valid until the next beginFrame or apply.
    [[nodiscard]] auto text() const -> std::string_view { return m_keyboardCaptured || m_textCaptured ? std::string_view{} : std::string_view{ m_text }; }

private:
    static constexpr std::size_t KEY_COUNT = GLFW_KEY_LAST + 1;
    static constexpr std::size_t BUTTON_COUNT = GLFW_MOUSE_BUTTON_LAST + 1;

    /// @brief One input as an action reads it: down now and at the frame's start, and whether it went down or up this
    ///        frame. All false while its device is captured.
    struct SourceState
    {
        bool down{ false };
        bool downBefore{ false };
        bool pressed{ false };
        bool released{ false };
    };

    [[nodiscard]] auto sourceState(const InputSource& source) const -> SourceState;
    [[nodiscard]] auto bindingValue(const AxisBinding& binding) const -> float;
    auto warnUnknown(std::string_view kind, std::string_view name) const -> void;

    [[nodiscard]] static auto gamepadBit(const GamepadEvent& gamepad, GamepadButton button) -> bool
    {
        const auto i = index<GAMEPAD_BUTTON_COUNT>(static_cast<int>(button));
        return i && gamepad.buttons[*i];
    }

    [[nodiscard]] static auto gamepadValue(const GamepadEvent& gamepad, GamepadAxis axis) -> float
    {
        const auto i = index<GAMEPAD_AXIS_COUNT>(static_cast<int>(axis));
        return i ? gamepad.axes[*i] : 0.0f;
    }

    template<std::size_t N>
    [[nodiscard]] static auto index(int value) -> std::optional<std::size_t>
    {
        if (value < 0 || static_cast<std::size_t>(value) >= N)
            return std::nullopt;
        return static_cast<std::size_t>(value);
    }

    [[nodiscard]] auto keyboardBit(const std::bitset<KEY_COUNT>& bits, Key key) const -> bool
    {
        const auto i = index<KEY_COUNT>(static_cast<int>(key));
        return !m_keyboardCaptured && !m_textCaptured && i && !m_keysCaptured[*i] && bits[*i];
    }

    [[nodiscard]] auto mouseBit(const std::bitset<BUTTON_COUNT>& bits, MouseButton button) const -> bool
    {
        const auto i = index<BUTTON_COUNT>(static_cast<int>(button));
        return !m_mouseCaptured && i && bits[*i];
    }

    auto applyEvent(const KeyEvent& e) -> void
    {
        m_modifiers = e.modifiers;
        const auto i = index<KEY_COUNT>(static_cast<int>(e.key));
        if (!i)
            return;
        if (e.action == KeyAction::Press)
        {
            m_keysDown.set(*i);
            m_keysPressed.set(*i);
        }
        else if (e.action == KeyAction::Repeat)
        {
            m_keysRepeated.set(*i);
        }
        else if (e.action == KeyAction::Release)
        {
            m_keysDown.reset(*i);
            m_keysReleased.set(*i);
        }
    }

    auto applyEvent(const MouseButtonEvent& e) -> void
    {
        m_modifiers = e.modifiers;
        const auto i = index<BUTTON_COUNT>(static_cast<int>(e.button));
        if (!i)
            return;
        if (e.action == KeyAction::Press)
        {
            m_buttonsDown.set(*i);
            m_buttonsPressed.set(*i);
        }
        else if (e.action == KeyAction::Release)
        {
            m_buttonsDown.reset(*i);
            m_buttonsReleased.set(*i);
        }
    }

    auto applyEvent(const CursorEvent& e) -> void
    {
        if (m_hasCursor)
        {
            m_cursorDelta.x += e.x - m_cursor.x;
            m_cursorDelta.y += e.y - m_cursor.y;
        }
        m_cursor = { e.x, e.y };
        m_hasCursor = true; // The first position is a start, not a movement
    }

    auto applyEvent(const ScrollEvent& e) -> void
    {
        m_scroll.x += e.x;
        m_scroll.y += e.y;
    }

    auto applyEvent(const GamepadEvent& e) -> void;

    // Appends the code point's UTF-8; one that is no Unicode scalar value (a lone surrogate, past U+10FFFF) types nothing
    auto applyEvent(const CharEvent& e) -> void;

    std::bitset<KEY_COUNT> m_keysDown;
    std::bitset<KEY_COUNT> m_keysDownBefore; // As the frame started, for the input actions' edges
    std::bitset<KEY_COUNT> m_keysPressed;
    std::bitset<KEY_COUNT> m_keysRepeated;
    std::bitset<KEY_COUNT> m_keysReleased;
    std::bitset<KEY_COUNT> m_keysCaptured; // Read as up, beside the whole keyboard's capture
    std::bitset<BUTTON_COUNT> m_buttonsDown;
    std::bitset<BUTTON_COUNT> m_buttonsDownBefore;
    std::bitset<BUTTON_COUNT> m_buttonsPressed;
    std::bitset<BUTTON_COUNT> m_buttonsReleased;
    GamepadEvent m_gamepad;
    GamepadEvent m_gamepadBefore;
    std::bitset<GAMEPAD_BUTTON_COUNT> m_gamepadPressed;
    std::bitset<GAMEPAD_BUTTON_COUNT> m_gamepadReleased;
    std::bitset<GAMEPAD_AXIS_COUNT> m_axesPressed; // The axes read as buttons
    std::bitset<GAMEPAD_AXIS_COUNT> m_axesReleased;
    std::shared_ptr<const InputMap> m_map{ std::make_shared<const InputMap>() }; // Shared, so accumulate copies no map
    mutable std::set<std::string, std::less<>> m_warnedNames;                    // Unknown names already warned about, as "kind:name"
    CursorPosition m_cursor;
    CursorPosition m_cursorDelta;
    CursorPosition m_scroll;
    std::string m_text; // Typed this frame, UTF-8
    Modifiers m_modifiers{ Modifiers::None };
    bool m_hasCursor{ false };
    bool m_keyboardCaptured{ false };
    bool m_mouseCaptured{ false };
    bool m_textCaptured{ false };
};
}
