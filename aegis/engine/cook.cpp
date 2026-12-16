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

// Writes 'bytes' to 'path' through '<path>.tmp', unless the file holds them already, so a cook that changes nothing
// leaves the pak (and its modification time) as it was.
auto writeIfChanged(const std::filesystem::path& path, std::span<const std::byte> bytes) -> std::expected<void, std::string>
{
    std::error_code error;
    if (std::filesystem::exists(path, error))
    {
        if (const auto old = readFile(path); old && std::ranges::equal(*old, bytes))
            return {};
    }
    auto temporary = path;
    temporary += ".tmp";
    {
        std::ofstream file{ temporary, std::ios::binary | std::ios::trunc };
        file.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        if (!file)
            return std::unexpected{ std::format("cannot write '{}'", temporary.string()) };
    }
    std::filesystem::rename(temporary, path, error);
    if (error)
    {
        std::filesystem::remove(temporary, error);
        return std::unexpected{ std::format("cannot replace '{}': {}", path.string(), error.message()) };
    }
    return {};
}
}

auto cookGame(const GameModule& game, AppDesc desc, const assets::Importer* importer, const std::filesystem::path& pak)
    -> std::expected<void, EngineError>
{
    if (auto used = useDevelopmentProject(desc, importer); !used)
        return std::unexpected{ std::move(used.error()) };

    // The engine's types and the game's: what its scene files and UI documents may hold
    reflect::TypeRegistry types;
    auto registered = registerEngineTypes(types).and_then([&] -> std::expected<void, reflect::Error> {
        if (!game.registerTypes)
            return {};
        return game.registerTypes(types).and_then([&types] { return types.validate(); });
    });
    if (!registered)
        return std::unexpected{ makeError(EngineErrorCode::TypesFailed, std::format("Failed to register the types of {}: {}", game.name, reflect::describe(registered.error()))) };

    auto store = desc.assetStore(assetSources(desc));
    if (!store)
        return std::unexpected{ makeError(EngineErrorCode::AssetsFailed, describe(store.error())) };
    auto library = AssetLibrary::create(std::move(*store));
    if (!library)
        return std::unexpected{ makeError(EngineErrorCode::AssetsFailed, describe(library.error())) };

    // A path cook.include names wrongly still lets the walk report what the scenes reach, so one run lists both
    const auto roots = cookRoots(*library, desc.projectFile.cookInclude);
    const auto walked = cookRoots(*library, {}).and_then([&](const std::vector<assets::AssetId>& known) {
        return collectCookSet(*library, types, roots ? *roots : known);
    });
    if (!roots || !walked)
    {
        std::string message;
        for (const auto* failed : { &roots, &walked })
        {
            if (!*failed)
                message += std::format("{}{}", message.empty() ? "" : "\n", describe(failed->error()));
        }
        return std::unexpected{ makeError(EngineErrorCode::AssetsFailed, std::move(message)) };
    }
    auto cooked = cookPak(*library, *walked);
    if (!cooked)
        return std::unexpected{ makeError(EngineErrorCode::AssetsFailed, describe(cooked.error())) };

    // The project file, which a shipped game reads from the pak; a project without one ships the defaults
    const auto projectFile = (desc.project.empty() ? paths::project() : desc.project) / PROJECT_FILE_NAME;
    std::error_code error;
    if (std::filesystem::exists(projectFile, error))
    {
        auto bytes = readFile(projectFile);
        if (!bytes)
            return std::unexpected{ makeError(EngineErrorCode::ProjectFailed, std::format("Failed to read the project file: {}", bytes.error())) };
        if (auto added = cooked->addNamed(std::string{ PROJECT_FILE_NAME }, std::move(*bytes)); !added)
            return std::unexpected{ makeError(EngineErrorCode::AssetsFailed, assets::describe(added.error())) };
    }

    if (auto written = writeIfChanged(pak, cooked->bytes()); !written)
        return std::unexpected{ makeError(EngineErrorCode::AssetsFailed, std::format("Failed to write the pak: {}", written.error())) };
    return {};
}
}
