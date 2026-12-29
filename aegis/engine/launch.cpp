module aegis.engine;

import std;
import aegis.paths;

namespace aegis
{
namespace
{
auto isDirectory(const std::filesystem::path& path) -> bool
{
    std::error_code error;
    return std::filesystem::is_directory(path, error);
}

// The options parseArgs reads that only a game with a project folder takes: not a shipped one
constexpr OptionHelp PROJECT_OPTION{ "--project <dir>", "The project folder the assets come from. Defaults to project/ next to\nthe executable, then the game's folder in the source tree." };
constexpr std::array PROJECT_HELP{
    PROJECT_OPTION,
    OptionHelp{ "--dump-asset <id>", "Print the import cache entry of the asset with this ID (16 hex digits)\nand exit." },
};
constexpr OptionHelp PAK_HELP{ "--pak <file>", "Run on this cooked pak (<game>-Cook) instead of the project, as\nthe game ships. Not with --project or --dump-asset." };

// All the options of <Name>-Cook, in the order its --help lists them
constexpr std::array COOK_OPTIONS{
    OptionHelp{ "<pak>", "The pak to write. It is replaced only when its bytes change. <pak>.d\nlists the files and folders the cook depends on, for a build." },
    OptionHelp{ "--content <dir>", "The engine content folder. Defaults to AEGIS_CONTENT_DIR, then content/\nnext to the executable, then the engine's folder in the source tree\n(a Shipping build knows none)." },
    OptionHelp{ "--help", "Print this help and exit." },
    PROJECT_OPTION,
};

// The executable's file name, as it is typed
auto programName(const GameModule& game, int argc, char** argv) -> std::string
{
    return argc > 0 ? std::filesystem::path{ argv[0] }.filename().string() : std::string{ game.name };
}

// Takes --pak out of the shell's options, for a flavor that takes it: its file, or none without it.
auto takePakOption(AppDesc& desc) -> std::expected<std::optional<std::filesystem::path>, EngineError>
{
    auto& options = desc.shellOptions;
    const auto found = std::ranges::find(options, std::string_view{ "--pak" }, &ShellOption::name);
    if (found == options.end())
        return std::nullopt;
    if (!found->value)
        return std::unexpected{ makeError(EngineErrorCode::InvalidArguments, "--pak needs a value") };
    std::filesystem::path file{ *found->value }; // argv is in the native narrow encoding, as path expects
    options.erase(found);
    return file;
}

// A shipped game's log, which it has no console to show: `paths::userState(game)/logs/<game>.log` holds this run's
// messages next to stderr, and the last run's is kept as `<game>.previous.log`. Without the folder the game logs to
// stderr only. The sink goes with the object.
class LogFile
{
public:
    explicit LogFile(std::string_view game)
    {
        const auto state = paths::userState(game);
        if (!state)
        {
            log::warn("No log file: {}", state.error());
            return;
        }
        const auto folder = *state / "logs";
        const auto file = folder / std::format("{}.log", game);
        std::error_code error;
        std::filesystem::create_directories(folder, error);
        std::error_code kept;
        if (!error && std::filesystem::exists(file, kept))
            std::filesystem::rename(file, folder / std::format("{}.previous.log", game), kept);
        // A log that can't be moved aside (another instance still writes it) is appended to, not cut off
        auto stream = std::make_shared<std::ofstream>(file, kept ? std::ios::app : std::ios::trunc);
        if (error || !*stream)
        {
            log::warn("Could not open the log file '{}'{}", file.string(), error ? std::format(": {}", error.message()) : "");
            return;
        }
        // Flushed per message, so the file keeps what a crash would cut off
        m_sink = log::addSink([stream = std::move(stream)](const log::Message& message) {
            *stream << std::format("[{}] {}\n", log::levelName(message.level), message.text) << std::flush;
        });
        if (kept)
            log::warn("Could not keep the last run's log: {}", kept.message());
    }

    ~LogFile()
    {
        if (m_sink)
            log::removeSink(*m_sink);
    }

    LogFile(const LogFile&) = delete;
    LogFile(LogFile&&) = delete;
    auto operator=(const LogFile&) -> LogFile& = delete;
    auto operator=(LogFile&&) -> LogFile& = delete;

private:
    std::optional<log::SinkId> m_sink;
};

// The shipped game's pak beside the executable, as useCookedPak gives it, and its user folders for save games and the
// pipeline cache; or the exit code of a failure. Without a folder the game runs without what goes there.
auto useShippedGame(const GameModule& game, AppDesc& desc) -> std::optional<int>
{
    desc.title = std::string{ game.name };
    const auto pak = paths::executableDirectory() / std::format("{}.pak", game.name);
    if (auto used = useCookedPak(desc, pak); !used)
    {
        log::fatal("{}", describe(used.error()));
        return exitFailure;
    }
    if (auto data = paths::userData(game.name))
        desc.saveFolder = *data / "saves";
    else
        log::warn("No folder for save games, so the game can't save: {}", data.error());
    if (auto cache = paths::userCache(game.name))
        desc.pipelineCacheFolder = *cache / "pipelines";
    else
        log::warn("No folder for the pipeline cache, so pipelines compile again on every run: {}", cache.error());
    log::info("Pak '{}', shaders '{}', save games {}", pak.string(), paths::shaders().string(),
        desc.saveFolder.empty() ? std::string{ "off" } : std::format("'{}'", desc.saveFolder.string()));
    return std::nullopt;
}

// A development build's run of the game as it ships (--pak): the store of 'pak' as useCookedPak gives it, with save
// games in `saved/` beside the pak, since the run has no project folder, and the development pipeline cache; or the
// exit code of a failure.
auto usePakGame(const GameModule& game, AppDesc& desc, const std::filesystem::path& pak) -> std::optional<int>
{
    desc.title = std::string{ game.name };
    if (auto used = useCookedPak(desc, pak); !used)
    {
        log::fatal("{}", describe(used.error()));
        return exitFailure;
    }
    desc.saveFolder = pak.parent_path() / "saved";
    desc.pipelineCacheFolder = developmentPipelineCacheFolder();
    log::info("Pak '{}', shaders '{}', save games '{}'", pak.string(), paths::shaders().string(), desc.saveFolder.string());
    return std::nullopt;
}

// Sets AppDesc::project to the project folder: --project, then `project/` next to the executable (a copied or installed
// game), then the source tree. Logs a failure.
auto useProjectFolder(const GameModule& game, AppDesc& desc, const std::filesystem::path& configuredProject) -> bool
{
    const auto beside = paths::executableDirectory();
    auto project = paths::locate({
                                     .given = desc.project,
                                     .besideExecutable = beside.empty() ? beside : beside / "project",
                                     .configured = configuredProject,
                                 },
        isDirectory);
    if (!project)
    {
        log::fatal("No project folder for {}: {}", game.name, project.error());
        return false;
    }
    desc.project = std::move(*project);
    return true;
}

// The project folder, the development store and, with 'folders', the folders the run keeps its files in
// (useDevelopmentProject); or the exit code, after a failure or once --dump-asset is done.
auto useDevelopmentGame(const GameModule& game, AppDesc& desc, const std::filesystem::path& configuredProject,
    const assets::Importer* importer, bool folders) -> std::optional<int>
{
    if (!useProjectFolder(game, desc, configuredProject))
        return exitFailure;
    if (!desc.dumpAsset.empty())
    {
        auto text = dumpAsset(desc);
        if (!text)
        {
            log::error("{}", describe(text.error()));
            return exitFailure;
        }
        std::print("{}", *text);
        return exitSuccess;
    }
    desc.title = std::string{ game.name };
    if (auto used = useDevelopmentProject(desc, importer, folders); !used)
    {
        log::fatal("{}", describe(used.error()));
        return exitFailure;
    }
    log::info("Project '{}', shaders '{}', engine content '{}'", desc.project.string(), paths::shaders().string(),
        paths::content().string());
    return std::nullopt;
}

// The command line of <Name>-Cook
struct CookArgs
{
    std::filesystem::path pak;
    std::filesystem::path project; // Empty without --project
    std::filesystem::path content; // Empty without --content
    bool help{ false };
};

auto parseCookArgs(std::span<char* const> args) -> std::expected<CookArgs, EngineError>
{
    const auto invalid = [](std::string message) {
        return std::unexpected{ makeError(EngineErrorCode::InvalidArguments, std::move(message)) };
    };
    CookArgs parsed;
    for (std::size_t i = 1; i < args.size(); ++i)
    {
        const std::string_view arg{ args[i] };
        if (arg == "--help")
        {
            parsed.help = true;
        }
        else if (arg == "--project" || arg == "--content")
        {
            // An empty value (an unset variable in a script) would mean the default folder
            if (i + 1 >= args.size() || std::string_view{ args[i + 1] }.empty())
                return invalid(std::format("{} needs a value", arg));
            auto& folder = arg == "--project" ? parsed.project : parsed.content;
            folder = args[++i]; // argv is in the native narrow encoding, as path expects
        }
        else if (arg.starts_with('-')) // One dash too, so a mistyped -help cooks no pak of that name
        {
            return invalid(std::format("Unknown option '{}'", arg));
        }
        else if (arg.empty() || !parsed.pak.empty())
        {
            return invalid(std::format("Unknown argument '{}'", arg));
        }
        else
        {
            parsed.pak = args[i];
        }
    }
    if (parsed.pak.empty() && !parsed.help)
        return invalid("No pak to write");
    return parsed;
}
}

auto launchGame(const GameModule& game, int argc, char** argv, const std::filesystem::path& configuredProject,
    const assets::Importer* importer, const LaunchFlavor& flavor) -> int
{
    // First, so the file also has what goes wrong on the command line or at startup
    std::optional<LogFile> logFile;
    if (flavor.shipped)
        logFile.emplace(game.name);

    const auto program = programName(game, argc, argv);
    auto desc = parseArgs(argc, argv);
    if (desc && desc->help)
    {
        // Only the options this flavor takes
        std::vector<OptionHelp> options{ std::from_range, flavor.shellOptions };
        if (!flavor.shipped)
            options.append_range(PROJECT_HELP);
        if (flavor.pak)
            options.push_back(PAK_HELP);
        std::print("{}", helpText(program, flavor.overview, options));
        return exitSuccess;
    }
    // A shipped game has no project folder or importer, so nothing to look up or dump
    if (desc && flavor.shipped)
    {
        std::string_view refused;
        if (!desc->project.empty())
            refused = "--project";
        else if (!desc->dumpAsset.empty())
            refused = "--dump-asset";
        if (!refused.empty())
        {
            log::error("{} is not available in a shipped game. {}", refused, tryHelp(program));
            return exitUsage;
        }
    }
    // Only a flavor that runs on a pak takes --pak; to any other's shell it is an unknown option
    std::optional<std::filesystem::path> pak;
    if (desc && flavor.pak)
    {
        auto taken = takePakOption(*desc);
        if (!taken)
        {
            log::error("{}. {}", describe(taken.error()), tryHelp(program));
            return exitUsage;
        }
        pak = std::move(*taken);
    }
    // A pak run has no project folder, so nothing to look up or dump
    if (desc && pak)
    {
        std::string_view refused;
        if (!desc->project.empty())
            refused = "--project";
        else if (!desc->dumpAsset.empty())
            refused = "--dump-asset";
        if (!refused.empty())
        {
            log::error("{} is not available with --pak. {}", refused, tryHelp(program));
            return exitUsage;
        }
    }
    const auto checkShellOptions = [&flavor](const AppDesc& parsed) {
        return flavor.checkShellOptions ? flavor.checkShellOptions(parsed.shellOptions) : rejectShellOptions(parsed.shellOptions);
    };
    if (auto checked = desc.and_then(checkShellOptions); !checked)
    {
        log::error("{}. {}", describe(checked.error()), tryHelp(program));
        return exitUsage;
    }

    // The store and the project file; or the exit code, after a failure or once --dump-asset is done
    const auto stop = flavor.shipped ? useShippedGame(game, *desc)
                      : pak          ? usePakGame(game, *desc, *pak)
                                     : useDevelopmentGame(game, *desc, configuredProject, importer, flavor.developmentFolders);
    if (stop)
        return *stop;

    auto created = Engine::create(*desc);
    if (!created)
    {
        log::fatal("{}", describe(created.error()));
        return exitFailure;
    }
    auto& engine = **created;

    // A window draws while the scene's assets arrive; a headless run (a test, a screenshot) waits for them in start()
    // (AppDesc::waitForStartupAssets, which parseArgs sets for --headless)
    std::function<std::unique_ptr<Shell>(Engine&)> createShell;
    if (flavor.createShell)
        createShell = [&flavor](Engine&) { return flavor.createShell(); };
    if (auto started = engine.start({ .game = &game, .createShell = std::move(createShell), .playerSettings = flavor.playerSettings }); !started)
    {
        // A bad shell option is a bad command line
        if (started.error().code == EngineErrorCode::InvalidArguments)
        {
            log::error("{}", describe(started.error()));
            return exitUsage;
        }
        log::fatal("{}", describe(started.error()));
        return exitFailure;
    }
    return engine.run();
}

auto cookMain(const GameModule& game, int argc, char** argv, const std::filesystem::path& configuredProject,
    const assets::Importer* importer) -> int
{
    const auto program = programName(game, argc, argv);
    auto args = parseCookArgs(std::span<char* const>{ argv, static_cast<std::size_t>(argc) });
    if (!args)
    {
        log::error("{}. {}", describe(args.error()), tryHelp(program));
        return exitUsage;
    }
    if (args->help)
    {
        std::print("{}", formatHelp(std::format("Cooks the assets of {} into a pak, which the game runs on.", game.name),
                             std::format("{} <pak> [options]", program), COOK_OPTIONS));
        return exitSuccess;
    }

    AppDesc desc;
    desc.project = std::move(args->project);
    if (!useProjectFolder(game, desc, configuredProject))
        return exitFailure;
    if (!args->content.empty() && !isDirectory(args->content))
    {
        log::fatal("No engine content: '{}' is not a directory", args->content.string());
        return exitFailure;
    }
    desc.engineContent = std::move(args->content);

    const auto report = cookGame(game, std::move(desc), importer, args->pak);
    if (!report)
    {
        log::error("{}", describe(report.error()));
        return exitFailure;
    }
    for (const auto& sidecar : report->sidecars)
        log::info("{}", describe(sidecar));
    for (const auto& warning : report->warnings)
        log::warn("{}", warning);
    log::info("Cooked the assets of {} into '{}'", game.name, args->pak.string());
    return exitSuccess;
}
}
