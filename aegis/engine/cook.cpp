module aegis.engine;

import std;
import aegis.paths;
import aegis.project_file;

// The cook (`<Name>-Editor --cook <pak>`, docs/asset-system.md "Import cache and cooking"): a game's assets into one pak.

namespace aegis
{
namespace
{
auto readFile(const std::filesystem::path& path) -> std::expected<std::vector<std::byte>, std::string>
{
    std::ifstream stream{ path, std::ios::binary };
    if (!stream)
        return std::unexpected{ std::format("cannot open '{}'", path.string()) };
    const std::string text{ std::istreambuf_iterator<char>{ stream }, {} };
    if (stream.bad())
        return std::unexpected{ std::format("cannot read '{}'", path.string()) };
    const auto bytes = std::as_bytes(std::span{ text });
    return std::vector<std::byte>{ bytes.begin(), bytes.end() };
}
}

auto cookGame(const GameModule& game, AppDesc desc, const assets::Importer* importer, const std::filesystem::path& pak)
    -> std::expected<CookReport, EngineError>
{
    if (auto used = useDevelopmentProject(desc, importer); !used)
        return std::unexpected{ std::move(used.error()) };

    // The engine's types and the game's: what its scene files and UI documents may hold
    reflect::TypeRegistry types;
    if (auto registered = registerEngineTypes(types); !registered)
        return std::unexpected{ makeError(EngineErrorCode::TypesFailed, std::format("Failed to register the built-in types: {}", reflect::describe(registered.error()))) };
    if (auto registered = registerGameTypes(types, game); !registered)
        return std::unexpected{ std::move(registered.error()) };

    auto store = desc.assetStore(assetSources(desc));
    if (!store)
        return std::unexpected{ makeError(EngineErrorCode::AssetsFailed, describe(store.error())) };
    // At normal priority: a cook runs inside a parallel build, where lower-priority jobs would wait for its compilers
    core::JobSystem jobs;
    auto library = AssetLibrary::create(std::move(*store), &jobs);
    if (!library)
        return std::unexpected{ makeError(EngineErrorCode::AssetsFailed, describe(library.error())) };

    // A wrong path in cook.include or the icon still lets the walk report what the scenes reach, so one run lists both
    const auto roots = cookRoots(*library, cookIncludes(desc.projectFile));
    auto cooked = cookRoots(*library, {}).and_then([&](const std::vector<assets::AssetId>& known) {
        return cookPak(*library, types, roots ? *roots : known, pak);
    });
    // The sidecars a cook wrote stay written when it fails later; cookPak's own failure lists them itself
    const auto failed = [&](EngineErrorCode code, std::string message) {
        if (cooked)
        {
            for (const auto& sidecar : cooked->report.sidecars)
                message += std::format("\n{}", describe(sidecar));
        }
        return std::unexpected{ makeError(code, std::move(message)) };
    };
    if (!roots || !cooked)
    {
        std::string message;
        if (!roots)
            message = describe(roots.error());
        if (!cooked)
            message += std::format("{}{}", message.empty() ? "" : "\n", describe(cooked.error()));
        return failed(EngineErrorCode::AssetsFailed, std::move(message));
    }

    // The project file, which a shipped game reads from the pak; a project without one ships the defaults
    const auto projectFile = (desc.project.empty() ? paths::project() : desc.project) / PROJECT_FILE_NAME;
    std::error_code error;
    if (std::filesystem::exists(projectFile, error))
    {
        auto bytes = readFile(projectFile);
        if (!bytes)
            return failed(EngineErrorCode::ProjectFailed, std::format("Failed to read the project file: {}", bytes.error()));
        if (auto added = cooked->pak.addNamed(std::string{ PROJECT_FILE_NAME }, *bytes); !added)
            return failed(EngineErrorCode::AssetsFailed, assets::describe(added.error()));
    }

    if (auto written = cooked->pak.write(); !written)
        return failed(EngineErrorCode::AssetsFailed, std::format("Failed to write the pak: {}", assets::describe(written.error())));
    return std::move(cooked->report);
}
}
