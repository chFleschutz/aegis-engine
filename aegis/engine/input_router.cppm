// aegis.engine:input_router: the one input the game reads, and who gets it each frame.
// An implementation partition: the engine's own, kept out of what games import, so a change to it rebuilds only the engine.
module aegis.engine:input_router;

import std;
import aegis.game;
import aegis.math;
import aegis.platform;
import aegis.rhi;
import aegis.ui;
import aegis.world;
import :input_capture;

namespace aegis
{
/// @brief The one input the game reads, the window's or headless the one checks apply events to, and who gets it this
///        frame: the shell keeps its part (InputCapture), the canvases of the shown world take theirs before that world's
///        scripts (CanvasInput), and the scripts read the rest. The worlds' systems point at its state and its canvas
///        input, so it is made before the first world and outlives them all.
class InputRouter
{
public:
    /// @brief What prepareCanvases takes of a frame.
    struct CanvasTurn
    {
        /// @brief The registry of the shown world, if it updates in Play mode this frame; null: no canvas takes input.
        const world::Registry* playing{ nullptr };
        /// @brief What the shell keeps from the game this frame (ShellReply::capture).
        const InputCapture& shell;
        /// @brief The cursor in the pixels of the view that shows the game (ShellReply::gameCursor).
        std::optional<math::Float2> gameCursor;
        /// @brief That view's extent.
        rhi::Extent2D gameView{ 0, 0 };
        /// @brief The UI clock's time in seconds (ui::InputFrame::time).
        double time{ 0.0 };
    };

    /// @brief The window and its input, which outlive the router; both null for a headless run, whose input and
    ///        clipboard are the router's own.
    InputRouter(platform::Window* window, platform::Input* input);

    InputRouter(const InputRouter&) = delete;
    InputRouter(InputRouter&&) = delete;
    auto operator=(const InputRouter&) -> InputRouter& = delete;
    auto operator=(InputRouter&&) -> InputRouter& = delete;

    /// @brief The input the scripts read: the platform's, or headless the one checks apply events to (headlessState).
    [[nodiscard]] auto state() const -> const platform::InputState&;
    /// @brief The window's input, with which scripts change the cursor mode; null headless.
    [[nodiscard]] auto device() const -> platform::Input*;
    /// @brief The headless input, which checks apply events to (Engine::headlessInput); null with a window.
    [[nodiscard]] auto headlessState() -> platform::InputState*;
    /// @brief The input map every world's scripts read: the platform's input's, or headless the headless one's.
    void setMap(platform::InputMap map);
    /// @brief Keeps from the game what the shell's capture 'shell' asks for and what the canvases consumed.
    void capture(const InputCapture& shell);
    /// @brief The cursor in the window's pixels (Engine::windowCursor); headless, the headless input's in a target of
    ///        'headlessTarget' (headlessCursor).
    [[nodiscard]] auto cursor(rhi::Extent2D headlessTarget) const -> std::optional<math::Float2>;
    /// @brief Shows the cursor over the window again (Engine::restoreCursor); headless, nothing.
    void restoreCursor();

    /// @brief Replaces the canvas input from the platform with 'frame' in the next prepareCanvases
    ///        (Engine::feedCanvasInput).
    void feedCanvases(const ui::InputFrame& frame);
    /// @brief Each frame's canvas input, which every world's canvas system reads (UiCanvasSystem).
    [[nodiscard]] auto canvasInput() -> CanvasInput*;
    /// @brief Whether a canvas had the text focus when the canvases last took input (FrameContext::canvasTextFocus).
    [[nodiscard]] auto canvasTextFocus() const -> bool;
    /// @brief Gives the canvases of the world 'turn' names this frame's input (CanvasInput): the frame feedCanvases
    ///        gave, or else one from the input the scripts read (state: headless, what checks applied) and the turn's
    ///        gameCursor, in the view that shows the game; either at the turn's time. A frame from that input captures
    ///        what the canvases consume once they routed it, before the world's scripts update; either frame's
    ///        clipboard text (what a control copied) is written then. Without a world no canvas takes input this frame,
    ///        so none keeps it from the game, and a frame feedCanvases gave is dropped.
    void prepareCanvases(const CanvasTurn& turn);

private:
    /// @brief Keeps 'capture' from the game: from the platform's input, or headless from the headless one.
    void setCaptured(const InputCapture& capture);
    /// @brief The clipboard's text: the window's (platform::Window::clipboardText), or headless an in-process one.
    [[nodiscard]] auto clipboardText() const -> std::string;
    /// @brief Puts 'text' on that clipboard.
    void setClipboardText(std::string_view text);

    platform::Window* m_window;
    platform::Input* m_input;
    platform::InputState m_headlessState;       // Headless: the input map, and what checks apply
    std::string m_headlessClipboard;            // The clipboard of a headless run: what a canvas copied, for a later paste
    CanvasInput m_canvasInput;                  // Each frame's, for the shown world's canvas system
    std::optional<ui::InputFrame> m_canvasFeed; // feedCanvases', for this frame
    InputCapture m_shell;                       // The shell's capture as of prepareCanvases, for CanvasInput::routed
};
}
