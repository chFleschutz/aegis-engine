export module aegis.core:log;

import std;

// Logging that works with no setup: lines go to stderr as `[warn] message`. Safe to call from any
// thread, before or without an Engine. Library code logs only degraded behaviour that carries on;
// failures that stop an operation are returned as errors instead.
export namespace aegis::log
{
enum class Level
{
    Info,
    Warn,
    Error,
    Fatal,
};

/// @brief What a message is about, so a tool can lead to it (the editor's console selects an entity or reveals an
///        asset). Core names no asset or world type, so a subject holds their plain values.
struct Subject
{
    enum class Kind
    {
        None,
        Asset,  ///< 'id' is an asset ID (assets::AssetId::value)
        Entity, ///< 'id' is an entity's StableId value
        Path,   ///< 'path' is a file: an asset's source before it has an ID
    };

    Kind kind{ Kind::None };
    std::uint64_t id{ 0 };
    std::string path; ///< With '/' separators

    [[nodiscard]] static auto asset(std::uint64_t id) -> Subject { return { .kind = Kind::Asset, .id = id, .path = {} }; }
    [[nodiscard]] static auto entity(std::uint64_t stableId) -> Subject { return { .kind = Kind::Entity, .id = stableId, .path = {} }; }
    [[nodiscard]] static auto file(const std::filesystem::path& path) -> Subject { return { .kind = Kind::Path, .id = 0, .path = path.generic_string() }; }

    /// @brief Whether the subject names something (its kind is not None).
    [[nodiscard]] explicit operator bool() const noexcept { return kind != Kind::None; }

    friend auto operator==(const Subject&, const Subject&) -> bool = default;
};

/// @brief One message as sinks receive it.
struct Message
{
    Level level{ Level::Info };
    std::string_view text; ///< No severity tag or newline
    Subject subject;       ///< The innermost SubjectScope of the thread that logged it; none outside every scope
};

/// @brief Receives messages.
/// @note Called with the log mutex held, so a sink must not log, add or remove sinks itself.
using Sink = std::function<void(const Message&)>;

/// @brief Identifies a sink added with addSink.
enum class SinkId : std::uint32_t
{
};

/// @brief Lower-case tag of a level as written to stderr ("info", "warn", ...).
[[nodiscard]] auto levelName(Level level) noexcept -> std::string_view;

/// @brief Replaces where messages go (tests capture output with it, an app can forward to a file).
///        An empty sink restores stderr. Sinks added with addSink are not affected.
void setSink(Sink sink);

/// @brief Adds a sink that receives every message next to stderr (or the sink set with setSink),
///        e.g. an editor console. Sinks run in the order they were added.
[[nodiscard]] auto addSink(Sink sink) -> SinkId;

/// @brief Removes a sink added with addSink. Unknown IDs are ignored.
void removeSink(SinkId id);

/// @brief Makes 'subject' the subject of every message this thread logs until the scope ends (an inner scope wins
///        while it lasts). Other threads don't see it: a job started inside a scope logs without it.
class SubjectScope
{
public:
    explicit SubjectScope(Subject subject);
    ~SubjectScope();

    SubjectScope(const SubjectScope&) = delete;
    auto operator=(const SubjectScope&) -> SubjectScope& = delete;
};

/// @brief The subject of this thread's innermost SubjectScope, or none.
[[nodiscard]] auto currentSubject() -> const Subject&;

namespace detail
{
void write(Level level, std::string_view message);
}

template<typename... Args>
void info(std::format_string<Args...> format, Args&&... args)
{
    detail::write(Level::Info, std::format(format, std::forward<Args>(args)...));
}

template<typename... Args>
void warn(std::format_string<Args...> format, Args&&... args)
{
    detail::write(Level::Warn, std::format(format, std::forward<Args>(args)...));
}

template<typename... Args>
void error(std::format_string<Args...> format, Args&&... args)
{
    detail::write(Level::Error, std::format(format, std::forward<Args>(args)...));
}

/// @brief Logs an unrecoverable failure. Does not terminate; the caller decides how to stop.
template<typename... Args>
void fatal(std::format_string<Args...> format, Args&&... args)
{
    detail::write(Level::Fatal, std::format(format, std::forward<Args>(args)...));
}
}
