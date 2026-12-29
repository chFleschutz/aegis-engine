module aegis.engine;

import std;
import aegis.core;
import aegis.math;
import aegis.platform;
import aegis.rhi;
import aegis.ui;

namespace aegis
{
namespace
{
// The platform keys of the canvases' keys
struct CanvasKey
{
    platform::Key key;
    ui::InputKey uiKey;
    bool repeats; // Its repeats count as presses: holding it keeps stepping (the focus, a Slider)
};
constexpr std::array<CanvasKey, 15> CANVAS_KEYS{ {
    { platform::Key::Tab, ui::InputKey::Tab, true },
    { platform::Key::Enter, ui::InputKey::Enter, false },
    { platform::Key::KeyPadEnter, ui::InputKey::Enter, false },
    { platform::Key::Space, ui::InputKey::Space, false },
    { platform::Key::Left, ui::InputKey::Left, true },
    { platform::Key::Right, ui::InputKey::Right, true },
    { platform::Key::Escape, ui::InputKey::Escape, false },
    { platform::Key::Up, ui::InputKey::Up, true },
    { platform::Key::Down, ui::InputKey::Down, true },
    { platform::Key::Home, ui::InputKey::Home, false },
    { platform::Key::End, ui::InputKey::End, false },
    { platform::Key::PageUp, ui::InputKey::PageUp, true },
    { platform::Key::PageDown, ui::InputKey::PageDown, true },
    { platform::Key::Backspace, ui::InputKey::Backspace, true },
    { platform::Key::Delete, ui::InputKey::Delete, true },
} };

// The letter key of a canvas command, which counts with a Control key held and no Alt key (commandHeld). By GLFW's key
// code, which names the key's US position: the platform's keys stay positional for games' bindings.
struct CanvasCommand
{
    platform::Key key;
    ui::InputKey command;
};
constexpr std::array<CanvasCommand, 3> CANVAS_COMMANDS{ {
    { platform::Key::A, ui::InputKey::SelectAll },
    { platform::Key::C, ui::InputKey::Copy },
    { platform::Key::X, ui::InputKey::Cut },
} };
constexpr platform::Key PASTE_KEY{ platform::Key::V };

// Whether a letter key going down is a command: Control without Alt. AltGr arrives as Control with Alt on Windows, and
// types a character on some layouts (the Polish AltGr+A), which must not also be a command.
auto commandHeld(const platform::InputState& state) -> bool
{
    using platform::Key;
    return (state.keyDown(Key::LeftControl) || state.keyDown(Key::RightControl)) && !state.keyDown(Key::LeftAlt) && !state.keyDown(Key::RightAlt);
}
}

auto withCanvasCapture(InputCapture shell, const CanvasInputResult& canvases) -> InputCapture
{
    InputCapture capture{
        .keyboard = shell.keyboard || canvases.keyboardConsumed,
        .mouse = shell.mouse || canvases.pointerConsumed,
        .keys = std::move(shell.keys),
        .text = shell.text || canvases.textFocus,
    };
    // The text capture hides every key by one flag: no list of them is built
    if (canvases.textFocus)
        return capture;
    for (const auto& [key, uiKey, repeats] : CANVAS_KEYS)
    {
        if (core::hasFlag(canvases.keysConsumed, uiKey))
            capture.keys.push_back(key);
    }
    // Shift+Tab moves the focus back
    if (core::hasFlag(canvases.keysConsumed, ui::InputKey::Tab))
        capture.keys.insert(capture.keys.end(), { platform::Key::LeftShift, platform::Key::RightShift });
    bool command = false;
    for (const auto& [key, uiKey] : CANVAS_COMMANDS)
    {
        if (core::hasFlag(canvases.keysConsumed, uiKey))
        {
            capture.keys.push_back(key);
            command = true;
        }
    }
    if (command)
        capture.keys.insert(capture.keys.end(), { platform::Key::LeftControl, platform::Key::RightControl });
    return capture;
}

auto canvasInputFrame(const platform::InputState& state, std::optional<math::Float2> cursor, double time, const std::function<std::string()>& clipboard)
    -> ui::InputFrame
{
    using platform::Key;
    const auto scroll = state.scroll();
    ui::InputFrame frame{
        .cursor = cursor,
        .primaryDown = state.mouseDown(platform::MouseButton::Left),
        .primaryPressed = state.mousePressed(platform::MouseButton::Left),
        .primaryReleased = state.mouseReleased(platform::MouseButton::Left),
        .shiftDown = state.keyDown(Key::LeftShift) || state.keyDown(Key::RightShift),
        .wheel = { static_cast<float>(scroll.x), static_cast<float>(scroll.y) },
        .text = std::string{ state.text() },
        .time = time,
    };
    for (const auto& [key, uiKey, repeats] : CANVAS_KEYS)
    {
        if (state.keyPressed(key) || (repeats && state.keyRepeated(key)))
            frame.keysPressed |= uiKey;
    }
    if (commandHeld(state))
    {
        for (const auto& [key, uiKey] : CANVAS_COMMANDS)
        {
            if (state.keyPressed(key))
                frame.keysPressed |= uiKey;
        }
        // The one time the clipboard is read: on X11 that is a round trip to its owner
        if (state.keyPressed(PASTE_KEY) && clipboard)
            frame.paste = clipboard();
    }
    return frame;
}

auto fedCanvasFrame(ui::InputFrame frame, double time) -> ui::InputFrame
{
    frame.time = time;
    return frame;
}

auto headlessCursor(const platform::InputState& state, rhi::Extent2D extent) -> std::optional<math::Float2>
{
    if (!state.hasCursor())
        return std::nullopt;
    const auto cursor = state.cursor();
    if (cursor.x < 0.0 || cursor.y < 0.0 || cursor.x >= static_cast<double>(extent.x) || cursor.y >= static_cast<double>(extent.y))
        return std::nullopt;
    return math::Float2{ static_cast<float>(cursor.x), static_cast<float>(cursor.y) };
}
}
