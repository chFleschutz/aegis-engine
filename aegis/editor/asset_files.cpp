module aegis.editor;
import std;
import aegis.asset_library;
import aegis.assets;
import aegis.core;
import aegis.serialize;
import :asset_files;
import :panel;

namespace aegis::editor
{
auto saveAssetFile(AssetLibrary& library, const assets::AssetEntry& entry, std::string_view text) -> std::expected<void, Error>
{
    if (auto written = serialize::writeFileAtomically(projectDatabase(library).absolutePath(entry), text); !written)
        return makeError(written.error(), "cannot write the file");
    if (entry.root != 0)
        return {};
    const std::string path = entry.path; // A copy: adding the file moves the database's entries
    if (auto added = library.addFile(path); !added)
        log::warn("'{}' was saved, but the asset database does not take it: {}", path, describe(added.error()));
    return {};
}

auto createAssetFile(AssetLibrary& library, std::string_view path, std::string_view text) -> std::expected<assets::AssetId, Error>
{
    const auto file = projectDatabase(library).roots().front().path / std::filesystem::path{ std::u8string{ path.begin(), path.end() } };
    std::error_code error;
    const auto status = std::filesystem::symlink_status(file, error); // A link whose target is gone is there too
    if (std::filesystem::exists(status))
        return makeError(ErrorCode::FileExists, std::format("'{}' exists already", path));
    if (status.type() != std::filesystem::file_type::not_found)
        return makeError(ErrorCode::FileFailed, std::format("cannot look up '{}': {}", path, error.message()));
    if (auto written = serialize::writeFileAtomically(file, text); !written)
        return makeError(written.error(), "cannot write the file");
    auto added = library.addFile(path);
    if (added)
        return *added;
    // No asset has the file, and it would keep its name from the next try
    std::filesystem::remove(file, error);
    if (error)
        return makeAssetError(describe(added.error()),
            std::format("the asset database does not take the file, which is still there: it cannot be removed, {}", error.message()));
    return makeAssetError(describe(added.error()), "the asset database does not take the file");
}
}
