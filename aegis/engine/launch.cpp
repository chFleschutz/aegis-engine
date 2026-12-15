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
}

auto launchGame(const GameModule& game, int argc, char** argv, const std::filesystem::path& configuredProject,
    const assets::Importer* importer, const LaunchFlavor& flavor) -> int
{
    // The executable's file name, as it is typed
    const auto program = argc > 0 ? std::filesystem::path{ argv[0] }.filename().string() : std::string{ game.name };
    auto desc = parseArgs(argc, argv);
    if (desc && desc->help)
    {
        std::print("{}", helpText(program, flavor.overview, flavor.shellOptions));
        return exitSuccess;
    }
    const auto checkShellOptions = [&flavor](const AppDesc& parsed) {
        return flavor.checkShellOptions ? flavor.checkShellOptions(parsed.shellOptions) : rejectShellOptions(parsed.shellOptions);
    };
    if (auto checked = desc.and_then(checkShellOptions); !checked)
    {
        log::error("{}. {}", describe(checked.error()), tryHelp(program));
        return exitUsage;
    }

    // --project, then `project/` next to the executable (a copied or installed game), then the source tree.
    const auto beside = paths::executableDirectory();
    auto project = paths::locate({
                                     .given = desc->project,
                                     .besideExecutable = beside.empty() ? beside : beside / "project",
                                     .configured = configuredProject,
                                 },
        isDirectory);
    if (!project)
    {
        log::fatal("No project folder for {}: {}", game.name, project.error());
        return exitFailure;
    }
    desc->project = std::move(*project);
    if (!desc->dumpAsset.empty())
    {
        auto text = dumpAsset(*desc);
        if (!text)
        {
            log::error("{}", describe(text.error()));
            return exitFailure;
        }
        std::print("{}", *text);
        return exitSuccess;
    }
    desc->title = std::string{ game.name };
    if (auto used = useDevelopmentProject(*desc, importer); !used)
    {
        log::fatal("{}", describe(used.error()));
        return exitFailure;
    }
    log::info("Project '{}', shaders '{}', engine content '{}'", desc->project.string(), paths::shaders().string(),
        paths::content().string());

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
