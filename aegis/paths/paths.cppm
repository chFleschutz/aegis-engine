export module aegis.paths;

import std;

/// Where the engine finds its compiled shaders and its assets at run time.
///
/// The shaders and the engine content are looked up like a game's project (see locate): the environment
/// variable AEGIS_SHADER_DIR or AEGIS_CONTENT_DIR, then `shaders/` or `content/` next to the executable,
/// then the directory fixed at configure time (inside the build and source trees). The sample project and the
/// cache are fixed at configure time and can be overridden with AEGIS_PROJECT_DIR and AEGIS_CACHE_DIR.
/// A Shipping build (AEGIS_SHIPPING) fixes none: there project() and cache() are empty unless their variable is set,
/// and shaders() and content() name the folder beside the executable.
/// Non-ASCII paths are handled as UTF-8 (compile-time value) or in the native encoding (variable).
export namespace aegis::paths
{
/// @brief Where to look for one data folder, in order.
struct Lookup
{
    /// @brief Named explicitly (`--project`, an environment variable); empty for none.
    std::filesystem::path given;
    /// @brief The folder next to the executable, for a copied or installed game; empty for none.
    std::filesystem::path besideExecutable;
    /// @brief The configure-time path of a development build; empty for none.
    std::filesystem::path configured;
};

/// @brief The data folder 'lookup' names: 'given' if set, else the first of 'besideExecutable' and
///        'configured' that 'isDirectory' accepts.
/// @return An error naming the folders tried when 'given' is not a directory or neither of the others is.
[[nodiscard]] auto locate(const Lookup& lookup, const std::function<bool(const std::filesystem::path&)>& isDirectory)
    -> std::expected<std::filesystem::path, std::string>;

/// @brief The directory of the running executable; empty if the platform doesn't say.
[[nodiscard]] auto executableDirectory() -> const std::filesystem::path&;

/// @brief Directory holding the compiled shaders (`<name>.slang.spv`, in the shaders/ layout).
[[nodiscard]] auto shaders() -> const std::filesystem::path&;

/// @brief Root of the sample project, the games/examples/project/ submodule; its assets are in `content/`. It may not be checked out.
[[nodiscard]] auto project() -> const std::filesystem::path&;

/// @brief The folder of 'project' that holds its assets, `<project>/content`: the only one the asset database
///        scans. Asset paths are relative to it.
[[nodiscard]] auto projectContent(const std::filesystem::path& project) -> std::filesystem::path;

/// @brief The folder of 'project' that development runs write to, `<project>/.aegis/saved`: save games among them
///        (docs/asset-system.md). Nobody creates it before the first write.
[[nodiscard]] auto saved(const std::filesystem::path& project) -> std::filesystem::path;

/// @brief The engine content: normal assets (default textures, the fallback checker and cube) with their
///        sidecars, in the engine repository's `content/` folder. Read-only.
[[nodiscard]] auto content() -> const std::filesystem::path&;

/// @brief Where the asset index is kept (`<build>/.aegis`). Never committed.
[[nodiscard]] auto cache() -> const std::filesystem::path&;

/// @brief AEGIS_CACHE_DIR if it is set: then a game's project keeps its import cache there too, so checkouts of one
///        project can share it.
[[nodiscard]] auto cacheOverride() -> const std::optional<std::filesystem::path>&;

/// @brief The folders of the user's account a shipped game writes to, instead of its project's `.aegis/saved`
///        (docs/asset-system.md, "Project layout").
enum class UserFolder
{
    Data,  ///< What the player keeps: save games
    State, ///< What the game keeps for itself: logs
    Cache, ///< What can be rebuilt: the pipeline cache
};

/// @brief The rules that place a UserFolder.
enum class FolderConvention
{
    Windows, ///< %APPDATA% for data, %LOCALAPPDATA% for state and cache
    Xdg,     ///< $XDG_DATA_HOME, $XDG_STATE_HOME and $XDG_CACHE_HOME, else their defaults under $HOME
};

/// @brief The convention of the platform the engine is built for.
inline constexpr FolderConvention nativeFolderConvention{
#ifdef _WIN32
    FolderConvention::Windows
#else
    FolderConvention::Xdg
#endif
};

/// @brief Reads one environment variable: its value, or empty when it is unset or empty.
using Environment = std::function<std::filesystem::path(std::string_view name)>;

/// @brief The folder 'kind' of 'game' by 'convention', reading the variables through 'environment':
///        Windows: `%APPDATA%\<game>` for data, `%LOCALAPPDATA%\<game>` for state and cache;
///        Xdg: `$XDG_DATA_HOME/<game>` (else `$HOME/.local/share/<game>`), `$XDG_STATE_HOME/<game>`
///        (else `$HOME/.local/state/<game>`) and `$XDG_CACHE_HOME/<game>` (else `$HOME/.cache/<game>`), a relative
///        $XDG_* value counting as unset, as the XDG spec has it.
///        Nothing is created: each folder is made on its first write.
/// @return An error naming the variables that are missing, or for an empty 'game'.
[[nodiscard]] auto userFolder(UserFolder kind, std::string_view game, const Environment& environment,
    FolderConvention convention = nativeFolderConvention) -> std::expected<std::filesystem::path, std::string>;

/// @brief Where a shipped 'game' (GameModule::name) keeps its save games: userFolder(UserFolder::Data) by this
///        process's environment.
[[nodiscard]] auto userData(std::string_view game) -> std::expected<std::filesystem::path, std::string>;

/// @brief Where a shipped 'game' keeps its logs: userFolder(UserFolder::State) by this process's environment.
[[nodiscard]] auto userState(std::string_view game) -> std::expected<std::filesystem::path, std::string>;

/// @brief Where a shipped 'game' keeps its pipeline cache: userFolder(UserFolder::Cache) by this process's environment.
[[nodiscard]] auto userCache(std::string_view game) -> std::expected<std::filesystem::path, std::string>;
}
