module;

#include "aegis/core/flags.h"

export module aegis.ui:input;
import std;
import aegis.math;

export namespace aegis::ui
{
// The keys a control tree reacts to, as flags: those an InputFrame says went down this frame.
enum class InputKey : std::uint8_t
{
    None = 0,
    Tab = 1 << 0,    // Moves the focus; backwards with Shift held
    Enter = 1 << 1,  // Presses the focused Button or CheckBox
    Space = 1 << 2,  // Presses the focused Button or CheckBox
    Left = 1 << 3,   // Steps the focused Slider down
    Right = 1 << 4,  // Steps the focused Slider up
    Escape = 1 << 5, // A cancel event for the root while the tree is modal; drops the focus of a tree that isn't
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
