// aegis.engine:input_capture: which input a shell keeps from the game (ShellReply::capture). A partition of its own, so
// the engine's implementation partitions can name it without the primary interface.
export module aegis.engine:input_capture;

import std;
import aegis.platform;

export namespace aegis
{
/// @brief Which input a shell keeps from the game this frame (its UI has it).
struct InputCapture
{
    bool keyboard{ false }; ///< The whole keyboard, the gamepad with it
    bool mouse{ false };
    std::vector<platform::Key> keys; ///< Single keys, beside the whole keyboard (platform::InputState::setCaptured)
    bool text{ false };              ///< The typing: every key and the typed text, without the gamepad
};
}
