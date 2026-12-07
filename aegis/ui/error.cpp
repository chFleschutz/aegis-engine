module aegis.ui;
import std;

namespace aegis::ui
{
namespace
{
constexpr auto codeName(ErrorCode code) -> std::string_view
{
    switch (code)
    {
    case ErrorCode::UnknownControl: return "UnknownControl";
    case ErrorCode::WrongCategory: return "WrongCategory";
    case ErrorCode::NotConstructible: return "NotConstructible";
    case ErrorCode::NotInTree: return "NotInTree";
    case ErrorCode::InvalidMove: return "InvalidMove";
    case ErrorCode::InvalidFont: return "InvalidFont";
    }
    return "Unknown";
}
}

auto describe(const Error& error) -> std::string
{
    return std::format("{}: {}", codeName(error.code), error.message);
}
}
