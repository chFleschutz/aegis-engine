export module aegis.ui:error;
import std;

export namespace aegis::ui
{
enum class ErrorCode
{
    UnknownControl,   // No type is registered under this name
    WrongCategory,    // The name is registered, but not as a control
    NotConstructible, // The control type cannot be created by name (it is not default constructible)
    NotInTree,        // The control is not part of this control tree
    InvalidMove,      // A move that would break the tree: the root, or a control into itself or its descendants
    InvalidFont,      // The data is not a font stb_truetype can read, or the font settings are not usable
};

struct Error
{
    ErrorCode code;
    std::string message;
};

[[nodiscard]] inline auto makeError(ErrorCode code, std::string message) -> std::unexpected<Error>
{
    return std::unexpected{ Error{ .code = code, .message = std::move(message) } };
}

// The one place an Error is turned into text.
[[nodiscard]] auto describe(const Error& error) -> std::string;
}
