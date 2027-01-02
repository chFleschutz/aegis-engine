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
    if (auto written = serialize::writeFileAtomically(file, text); !written)
        return makeError(written.error(), "cannot write the file");
    auto added = library.addFile(path);
    if (!added)
        return makeAssetError(describe(added.error()), "saved, but the asset database does not take it");
    return *added;
}
}
