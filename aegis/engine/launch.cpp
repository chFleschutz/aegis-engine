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

constexpr OptionHelp COOK_HELP{ "--cook <pak>", "Cook the game's assets into this pak and exit." };

// Takes --cook out of the shell's options, for a flavor that cooks: its pak, or none without it.
auto takeCook(AppDesc& desc) -> std::expected<std::optional<std::filesystem::path>, EngineError>
{
    auto& options = desc.shellOptions;
    const auto found = std::ranges::find(options, std::string_view{ "--cook" }, &ShellOption::name);
    if (found == options.end())
        return std::nullopt;
    if (!found->value)
        return std::unexpected{ makeError(EngineErrorCode::InvalidArguments, "--cook needs a value") };
    std::filesystem::path pak{ *found->value }; // argv is in the native narrow encoding, as path expects
    options.erase(found);
    return pak;
}

// The shipped game's pak beside the executable, as useCookedPak gives it; or the exit code of a failure.
auto useShippedGame(const GameModule& game, AppDesc& desc) -> std::optional<int>
{
    desc.title = std::string{ game.name };
    const auto pak = paths::executableDirectory() / std::format("{}.pak", game.name);
    if (auto used = useCookedPak(desc, pak); !used)
    {
        log::fatal("{}", describe(used.error()));
        return exitFailure;
    }
    log::info("Pak '{}', shaders '{}'", pak.string(), paths::shaders().string());
    return std::nullopt;
}

// The project folder and the development store; or the exit code, after a failure or once --dump-asset or --cook is
// done.
auto useDevelopmentGame(const GameModule& game, AppDesc& desc, const std::filesystem::path& configuredProject,
    const assets::Importer* importer, const std::optional<std::filesystem::path>& cook) -> std::optional<int>
{
    // --project, then `project/` next to the executable (a copied or installed game), then the source tree.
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
        return exitFailure;
    }
    desc.project = std::move(*project);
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
    if (cook)
    {
        if (auto cooked = cookGame(game, desc, importer, *cook); !cooked)
        {
            log::error("{}", describe(cooked.error()));
            return exitFailure;
        }
        log::info("Cooked the assets of {} into '{}'", game.name, cook->string());
        return exitSuccess;
    }
    desc.title = std::string{ game.name };
    if (auto used = useDevelopmentProject(desc, importer); !used)
    {
        log::fatal("{}", describe(used.error()));
        return exitFailure;
    }
    log::info("Project '{}', shaders '{}', engine content '{}'", desc.project.string(), paths::shaders().string(),
        paths::content().string());
    return std::nullopt;
}
}

auto launchGame(const GameModule& game, int argc, char** argv, const std::filesystem::path& configuredProject,
    const assets::Importer* importer, const LaunchFlavor& flavor) -> int
{
    // The executable's file name, as it is typed
    const auto program = argc > 0 ? std::filesystem::path{ argv[0] }.filename().string() : std::string{ game.name };
    auto desc = parseArgs(argc, argv);
    if (desc && desc->help)
    {
        std::vector<OptionHelp> shellOptions{ std::from_range, flavor.shellOptions };
        if (flavor.cook)
            shellOptions.push_back(COOK_HELP);
        std::print("{}", helpText(program, flavor.overview, shellOptions));
        return exitSuccess;
    }
    // A shipped game has no project folder or importer, so nothing to look up, dump or cook
    if (desc && flavor.shipped)
    {
        std::string_view refused;
        if (!desc->project.empty())
            refused = "--project";
        else if (!desc->dumpAsset.empty())
            refused = "--dump-asset";
        else if (std::ranges::contains(desc->shellOptions, std::string_view{ "--cook" }, &ShellOption::name))
            refused = "--cook";
        if (!refused.empty())
        {
            log::error("{} is not available in a shipped game. {}", refused, tryHelp(program));
            return exitUsage;
        }
    }
    // Only a flavor that cooks takes --cook; to any other's shell it is an unknown option
    std::optional<std::filesystem::path> cook;
    if (desc && flavor.cook)
    {
        auto taken = takeCook(*desc);
        if (!taken)
        {
            log::error("{}. {}", describe(taken.error()), tryHelp(program));
            return exitUsage;
        }
        cook = std::move(*taken);
    }
    const auto checkShellOptions = [&flavor](const AppDesc& parsed) {
        return flavor.checkShellOptions ? flavor.checkShellOptions(parsed.shellOptions) : rejectShellOptions(parsed.shellOptions);
    };
    if (auto checked = desc.and_then(checkShellOptions); !checked)
    {
        log::error("{}. {}", describe(checked.error()), tryHelp(program));
        return exitUsage;
    }

    // The store and the project file; or the exit code, after a failure or once --dump-asset or --cook is done
    const auto stop = flavor.shipped ? useShippedGame(game, *desc) : useDevelopmentGame(game, *desc, configuredProject, importer, cook);
    if (stop)
        return *stop;

    auto created = Engine::create(*desc);
    if (!created)
    {
        log::fatal("{}", describe(created.error()));
        return exitFailure;
    }
    auto& engine = **created;

    if (game.registerTypes)
    {
        if (auto registered = game.registerTypes(engine.types()).and_then([&engine] { return engine.types().validate(); }); !registered)
        {
            log::fatal("Failed to register the types of {}: {}", game.name, reflect::describe(registered.error()));
            return exitFailure;
        }
    }
    if (game.setupWorld)
        engine.setWorldSetup([&engine, setup = game.setupWorld](world::World& world) { setup(engine, world); });
    if (flavor.createShell)
        engine.setShell(flavor.createShell());
    if (game.onStartup)
    {
        if (auto started = game.onStartup(engine); !started)
        {
            log::fatal("{} failed to start: {}", game.name, describe(started.error()));
            return exitFailure;
        }
    }
    if (const std::string_view scene = desc->scene.empty() ? game.startupScene : desc->scene; !scene.empty())
    {
        const auto id = engine.assets().find(scene);
        if (!id)
        {
            log::fatal("No scene file '{}' in the project of {}", scene, game.name);
            return exitFailure;
        }
        if (auto loaded = engine.loadScene(*id); !loaded)
        {
            log::fatal("{}", describe(loaded.error()));
            return exitFailure;
        }
        if (flavor.onStartupScene)
            flavor.onStartupScene(*id);
    }
    // A window draws while the scene's assets arrive; a headless run (a test, a screenshot) renders them from its first frame
    if (engine.headless())
        engine.waitForAssets();
    return engine.run();
}
}
