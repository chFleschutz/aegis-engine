module aegis.engine;

import std;
import aegis.core;
import aegis.math;
import aegis.platform;
import aegis.rhi;
import aegis.ui;
import aegis.world;
import :input_router;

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

InputRouter::InputRouter(platform::Window* window, platform::Input* input) :
    m_window{ window },
    m_input{ input }
{
}

auto InputRouter::state() const -> const platform::InputState&
{
    return m_input ? m_input->state() : m_headlessState;
}

auto InputRouter::device() const -> platform::Input*
{
    return m_input;
}

auto InputRouter::headlessState() -> platform::InputState*
{
    return m_window ? nullptr : &m_headlessState;
}

void InputRouter::setMap(platform::InputMap map)
{
    if (m_input)
        m_input->setMap(std::move(map));
    else
        m_headlessState.setMap(std::move(map));
}

void InputRouter::capture(const InputCapture& shell)
{
    setCaptured(withCanvasCapture(shell, m_canvasInput.consumed));
}

auto InputRouter::cursor(rhi::Extent2D headlessTarget) const -> std::optional<math::Float2>
{
    if (!m_window)
        return headlessCursor(m_headlessState, headlessTarget);
    if (m_input->cursorMode() == platform::CursorMode::Disabled)
        return std::nullopt;
    const auto pixels = m_window->toPixels(m_input->state().cursor());
    const auto [width, height] = m_window->extent();
    if (pixels.x < 0.0 || pixels.y < 0.0 || pixels.x >= static_cast<double>(width) || pixels.y >= static_cast<double>(height))
        return std::nullopt;
    return math::Float2{ static_cast<float>(pixels.x), static_cast<float>(pixels.y) };
}

void InputRouter::restoreCursor()
{
    if (m_input)
        m_input->setCursorMode(platform::CursorMode::Normal);
}

void InputRouter::feedCanvases(const ui::InputFrame& frame)
{
    m_canvasFeed = frame;
}

auto InputRouter::canvasInput() -> CanvasInput*
{
    return &m_canvasInput;
}

auto InputRouter::canvasTextFocus() const -> bool
{
    return m_canvasInput.consumed.textFocus;
}

void InputRouter::prepareCanvases(const CanvasTurn& turn)
{
    m_canvasInput.target = nullptr;
    const auto feed = std::exchange(m_canvasFeed, std::nullopt);
    // A copy, so what the canvas system calls back (CanvasInput::routed) doesn't read the reply
    m_shell = turn.shell;
    if (!turn.playing)
    {
        // No canvas takes input this frame, so none keeps it from the game (headless, where no frame start captures
        // again, from this frame's update)
        m_canvasInput.consumed = {};
        capture(m_shell);
        return;
    }

    m_canvasInput.viewSize = { static_cast<float>(turn.gameView.x), static_cast<float>(turn.gameView.y) };
    if (feed)
        m_canvasInput.frame = fedCanvasFrame(*feed, turn.time);
    else
    {
        // The canvases read past what they consumed themselves, but not past what the shell keeps. Headless, the
        // input is the one checks apply events to, which the scripts read with the same capture.
        setCaptured(m_shell);
        // Only a control that takes text gets a paste, so without a text focus (as of the last routing) Ctrl+V reads no
        // clipboard: a game's own Ctrl and V bindings cost nothing
        const std::function<std::string()> clipboard = [this] { return clipboardText(); };
        m_canvasInput.frame = canvasInputFrame(state(), turn.gameCursor, turn.time, m_canvasInput.consumed.textFocus ? clipboard : std::function<std::string()>{});
        capture(m_shell);
    }
    m_canvasInput.routed = [this, fromPlatform = !feed] {
        // What a control copied or cut
        if (const auto copied = std::exchange(m_canvasInput.consumed.clipboard, std::nullopt))
            setClipboardText(*copied);
        // What the canvases consumed of the platform's frame replaces last frame's, before the scripts read
        if (fromPlatform)
            capture(m_shell);
    };
    m_canvasInput.target = turn.playing;
}

void InputRouter::setCaptured(const InputCapture& capture)
{
    if (m_input)
        m_input->setCaptured(capture.keyboard, capture.mouse, capture.keys, capture.text);
    else
        m_headlessState.setCaptured(capture.keyboard, capture.mouse, capture.keys, capture.text);
}

auto InputRouter::clipboardText() const -> std::string
{
    return m_window ? m_window->clipboardText() : m_headlessClipboard;
}

void InputRouter::setClipboardText(std::string_view text)
{
    if (m_window)
        m_window->setClipboardText(text);
    else
        m_headlessClipboard = text;
}
}
