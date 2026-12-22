module aegis.engine;

import std;
import aegis.paths;
import aegis.project_file;

// The cook (`<Name>-Cook <pak>`, docs/asset-system.md "Import cache and cooking"): a game's assets into one pak.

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

// 'path' as a depfile spells it: `/` separators, and GCC's escapes. A backslash is itself, except before a space, where
// each one is doubled.
auto depfilePath(const std::filesystem::path& path) -> std::string
{
    std::string escaped;
    std::size_t backslashes = 0; // Directly before the character
    for (const char c : path.generic_string())
    {
        if (c == ' ')
            escaped.append(backslashes + 1, '\\');
        else if (c == '#')
            escaped += '\\';
        else if (c == '$')
            escaped += '$';
        escaped += c;
        backslashes = c == '\\' ? backslashes + 1 : 0;
    }
    return escaped;
}

// What a cook of 'sources' depends on: 'projectFile' if there is one, then every folder and file under both content
// folders, not only what the walk read, which no list has in full (a glTF's buffers, say). The folders are there
// because adding, deleting or renaming a file changes only its folder's write time.
auto cookInputs(const std::filesystem::path& projectFile, const AssetLibrary::Sources& sources)
    -> std::expected<std::vector<std::filesystem::path>, std::string>
{
    std::error_code error;
    std::vector<std::filesystem::path> inputs;
    if (std::filesystem::exists(projectFile, error))
        inputs.push_back(projectFile);
    for (const auto& folder : { paths::projectContent(sources.project), sources.engineContent })
    {
        inputs.push_back(folder);
        const auto first = static_cast<std::ptrdiff_t>(inputs.size());
        for (auto it = std::filesystem::recursive_directory_iterator{ folder, error };
            !error && it != std::filesystem::recursive_directory_iterator{}; it.increment(error))
            inputs.push_back(it->path());
        if (error)
            return std::unexpected{ std::format("cannot list '{}': {}", folder.string(), error.message()) };
        std::ranges::sort(inputs.begin() + first, inputs.end());
    }
    return inputs;
}

// Writes `<pak>.d`, the depfile of the cook of 'pak'. Its paths are absolute, as the build may run anywhere.
auto writeDepfile(const std::filesystem::path& pak, std::span<const std::filesystem::path> inputs) -> std::expected<void, std::string>
{
    const auto absolute = [](const std::filesystem::path& path) { return std::filesystem::absolute(path).lexically_normal(); };
    const std::vector<std::filesystem::path> paths{ std::from_range, inputs | std::views::transform(absolute) };
    auto file = pak;
    file += ".d";
    std::ofstream stream{ file, std::ios::binary };
    stream << depfileText(absolute(pak), paths);
    stream.close();
    if (!stream)
        return std::unexpected{ std::format("cannot write '{}'", file.string()) };
    return {};
}
}

auto depfileText(const std::filesystem::path& target, std::span<const std::filesystem::path> inputs) -> std::string
{
    auto text = depfilePath(target) + ':';
    for (const auto& input : inputs)
        text += std::format(" \\\n  {}", depfilePath(input));
    text += '\n';
    return text;
}

auto cookGame(const GameModule& game, AppDesc desc, const assets::Importer* importer, const std::filesystem::path& pak)
    -> std::expected<CookReport, EngineError>
{
    if (auto used = useDevelopmentProject(desc, importer); !used)
        return std::unexpected{ std::move(used.error()) };
    const auto include = cookIncludes(desc.projectFile);
    const auto& exclude = desc.projectFile.cookExclude;
    if (const auto scene = contentPath(game.startupScene); scene && cookExcludes(exclude, *scene) && !std::ranges::contains(include, *scene))
        return std::unexpected{ makeError(EngineErrorCode::ProjectFailed,
            std::format("The project file's cook.exclude leaves out '{}', the scene {} starts with", *scene, game.name)) };

    // The engine's types and the game's: what its scene files and UI documents may hold
    reflect::TypeRegistry types;
    if (auto registered = registerEngineTypes(types); !registered)
        return std::unexpected{ makeError(EngineErrorCode::TypesFailed, std::format("Failed to register the built-in types: {}", reflect::describe(registered.error()))) };
    if (auto registered = registerGameTypes(types, game); !registered)
        return std::unexpected{ std::move(registered.error()) };

    const auto sources = assetSources(desc);
    auto store = desc.assetStore(sources);
    if (!store)
        return std::unexpected{ makeError(EngineErrorCode::AssetsFailed, describe(store.error())) };
    // At normal priority: a cook runs inside a parallel build, where lower-priority jobs would wait for its compilers
    core::JobSystem jobs;
    auto library = AssetLibrary::create(std::move(*store), &jobs);
    if (!library)
        return std::unexpected{ makeError(EngineErrorCode::AssetsFailed, describe(library.error())) };

    // A wrong path in cook.include or the icon still lets the walk report what the scenes reach, so one run lists both. A
    // wrong one in cook.exclude does not: the walk would report scenes the project means to leave out.
    const auto roots = cookRoots(*library, include, exclude);
    const auto known = roots ? roots : cookRoots(*library, {}, exclude);
    if (!known)
        return std::unexpected{ makeError(EngineErrorCode::AssetsFailed, describe(roots.error())) };
    auto cooked = cookPak(*library, types, *known, pak, exclude);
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

    // A build that got no depfile would never cook again for a changed asset, so a cook without one has failed
    if (auto written = cookInputs(projectFile, sources).and_then([&](const auto& inputs) { return writeDepfile(pak, inputs); }); !written)
        return failed(EngineErrorCode::AssetsFailed, std::format("Failed to write the pak's depfile: {}", written.error()));
    return std::move(cooked->report);
}
}
