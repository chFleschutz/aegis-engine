module;

#include "aegis/core/flags.h"

export module aegis.ui:input;
import std;
import aegis.math;

export namespace aegis::ui
{
// The keys a control tree reacts to, as flags: those an InputFrame says went down this frame. Tab and Escape are the
// tree's own; the others go to the control with the focus when it reads them (Control::keysRead).
enum class InputKey : std::uint32_t
{
    None = 0,
    Tab = 1 << 0,   // Moves the focus; backwards with Shift held
    Enter = 1 << 1, // Presses the focused Button or CheckBox
    Space = 1 << 2, // Presses the focused Button or CheckBox
    Left = 1 << 3,  // Steps the focused Slider down
    Right = 1 << 4, // Steps the focused Slider up
    // Drops the focus of a control that takes text; otherwise a cancel event for the root while the tree is modal, and
    // the focus dropped in a tree that isn't
    Escape = 1 << 5,
    Up = 1 << 6,
    Down = 1 << 7,
    Home = 1 << 8,
    End = 1 << 9,
    PageUp = 1 << 10,
    PageDown = 1 << 11,
    Backspace = 1 << 12,
    Delete = 1 << 13,
    // Commands, not keys: the host maps them from its shortcuts (Ctrl+A, Ctrl+C, Ctrl+X)
    SelectAll = 1 << 14,
    Copy = 1 << 15,
    Cut = 1 << 16,
};
AEGIS_FLAGS(InputKey)

// What the host tells a control tree about one frame's input (ControlTree::handleInput). It is aegis.ui's own type: a
// game's host fills it from platform::InputState and the editor from its viewport, so aegis.ui needs no platform module.
struct InputFrame
{
    // The cursor in the tree's pixels, the space of Control::rect(); none when it is outside the tree's target.
    std::optional<math::Float2> cursor;
    // The primary (left) button: held at the end of the frame, went down this frame, went up this frame.
    bool primaryDown{ false };
    bool primaryPressed{ false };
    bool primaryReleased{ false };
    // The keys that went down this frame (a host that passes key repeats repeats their effect).
    InputKey keysPressed{ InputKey::None };
    bool shiftDown{ false };
    // The wheel's turn this frame in wheel steps, as GLFW reports it: positive y for a wheel turned away from the user
    // (up).
    math::Float2 wheel;
    // The text typed this frame, UTF-8.
    std::string text;
    // The clipboard's text, when the host's paste shortcut went down this frame; none otherwise, so a host reads its
    // clipboard on that shortcut only.
    std::optional<std::string> paste;
    // The host's clock in seconds, which must be monotonic: it tells a double click from two clicks. A host that
    // leaves it at 0 has every press count on from the last one on its control.
    double time{ 0.0 };
};

// The modifier keys held while an input happened: what ControlTree::handleInput passes with a press, a wheel step and
// a key (Control::pointerPressed, wheelMoved, keyPressed), from the frame's InputFrame.
struct InputModifiers
{
    bool shift{ false }; // InputFrame::shiftDown
    friend constexpr auto operator==(const InputModifiers&, const InputModifiers&) -> bool = default;
};

// Whether a control takes the pointer over its rectangle (the glossary's Mouse filter).
enum class MouseFilter : std::uint8_t
{
    Stop,   // A hit target: it takes the pointer, and the controls below it and the game don't see it
    Ignore, // The pointer passes to the controls below it, and past the UI to the game
};

// What gives a control the focus (the glossary's Focus mode), as Godot's Control.focus_mode.
enum class FocusMode : std::uint8_t
{
    None,  // Never takes the focus: a press presses it and leaves the focus where it was
    Click, // Takes the focus when the primary button goes down on it; Tab skips it
    All,   // Takes the focus by a click and by Tab
};
}
