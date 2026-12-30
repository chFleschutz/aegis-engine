module aegis.engine;

import std;
import aegis.reflect;
import aegis.scripting;
import aegis.serialize;
import :save_folder;

namespace aegis
{
auto writeSaveFile(const std::filesystem::path& file, const std::expected<std::string, serialize::Error>& text) -> std::expected<void, std::string>
{
    std::error_code error;
    std::filesystem::create_directories(file.parent_path(), error);
    if (error)
        return std::unexpected{ std::format("cannot create '{}': {}", file.parent_path().string(), error.message()) };
    if (auto written = serialize::writeFileAtomically(file, text); !written)
        return std::unexpected{ serialize::describe(written.error()) };
    return {};
}

auto playerDataFile(const std::filesystem::path& folder, std::string_view name) -> std::filesystem::path
{
    return folder / std::format("{}.json", name);
}

auto inputBindingsFile(const std::filesystem::path& folder) -> std::filesystem::path
{
    return folder / std::format("{}.json", scripting::inputBindingsFileName);
}

auto fileExists(const std::filesystem::path& file) -> bool
{
    std::error_code error;
    return std::filesystem::status(file, error).type() != std::filesystem::file_type::not_found;
}

auto findPlayerDataFile(const std::filesystem::path& folder, const reflect::TypeInfo& type) -> std::optional<std::filesystem::path>
{
    if (auto file = playerDataFile(folder, type.name); fileExists(file))
        return file;
    for (const auto& alias : type.aliases)
    {
        if (!scripting::checkPlayerDataName(alias))
            continue; // Never named a file of player data
        if (auto file = playerDataFile(folder, alias); fileExists(file))
            return file;
    }
    return std::nullopt;
}

auto saveGameFile(const std::filesystem::path& folder, std::string_view slot) -> std::expected<std::filesystem::path, EngineError>
{
    if (auto checked = scripting::checkSlotName(slot); !checked)
        return std::unexpected{ makeError(EngineErrorCode::SaveGameFailed, std::move(checked.error())) };
    if (folder.empty())
        return std::unexpected{ makeError(EngineErrorCode::SaveGameFailed, std::format("No save folder for the save game '{}'", slot)) };
    return folder / std::format("{}.save", slot);
}
}
