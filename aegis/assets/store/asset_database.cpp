module;

#include <glaze/glaze.hpp>

module aegis.assets.store;
import std;
import aegis.core;

namespace aegis::assets
{
namespace
{
struct IndexEntryFile
{
    std::string id;
    std::string key;
    std::string type;
};

// One scanned file (a sidecar or native file) with the stamp that tells whether it changed.
struct IndexFileFile
{
    std::uint64_t root{ 0 };
    std::string path; // The scanned file's own path, relative to its root
    std::int64_t modified{ 0 };
    std::uint64_t size{ 0 };
    ImportSettings settings; // A sidecar's settings, which its main entry carries
    std::vector<IndexEntryFile> entries;
};

// Bumped when the shape or meaning changes; an index of another version is rebuilt.
constexpr std::uint32_t indexVersion{ 4 };

struct IndexFile
{
    std::uint32_t version{ indexVersion };
    std::vector<IndexFileFile> files;
};

constexpr glz::opts readOptions{ .error_on_unknown_keys = false };
// Two-space indentation (glaze defaults to three).
struct WriteOptions : glz::opts
{
    std::uint8_t indentation_width = 2;
};
constexpr WriteOptions writeOptions{ { .prettify = true } };
}
}

template<>
struct glz::meta<aegis::assets::ImportSettings>
{
    using T = aegis::assets::ImportSettings;
    static constexpr auto value = object("upAxis", &T::upAxis, "handedness", &T::handedness, "scale", &T::scale,
        "strictNames", &T::strictNames, "srgb", &T::srgb, "streamed", &T::streamed);
};

template<>
struct glz::meta<aegis::assets::IndexEntryFile>
{
    using T = aegis::assets::IndexEntryFile;
    static constexpr auto value = object("id", &T::id, "key", &T::key, "type", &T::type);
};

template<>
struct glz::meta<aegis::assets::IndexFileFile>
{
    using T = aegis::assets::IndexFileFile;
    static constexpr auto value =
        object("root", &T::root, "path", &T::path, "modified", &T::modified, "size", &T::size, "settings", &T::settings,
            "entries", &T::entries);
};

template<>
struct glz::meta<aegis::assets::IndexFile>
{
    using T = aegis::assets::IndexFile;
    static constexpr auto value = object("version", &T::version, "files", &T::files);
};

namespace aegis::assets
{
namespace
{
constexpr std::string_view sidecarExtension{ ".meta" };

struct FileStamp
{
    std::int64_t modified{ 0 };
    std::uint64_t size{ 0 };
};

auto readFile(const std::filesystem::path& path) -> std::expected<std::string, Error>
{
    std::ifstream stream{ path, std::ios::binary };
    if (!stream)
        return makeError(ErrorCode::FileNotFound, std::format("cannot open '{}'", path.generic_string()));
    return std::string{ std::istreambuf_iterator<char>{ stream }, std::istreambuf_iterator<char>{} };
}

// The extension of a relative path with '/', as std::filesystem::path::extension has it for a file that is no dot-file.
auto extensionOf(std::string_view path) -> std::string_view
{
    const auto name = path.substr(path.rfind('/') + 1); // From 0 without a '/'
    const auto dot = name.rfind('.');
    return dot == std::string_view::npos || dot == 0 ? std::string_view{} : name.substr(dot);
}

auto lowercase(std::string text) -> std::string
{
    for (auto& c : text)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return text;
}

auto isSidecar(const std::filesystem::path& path) -> bool
{
    return path.extension().generic_string() == sidecarExtension;
}

// The path the entries of the file at 'relative' name: a sidecar names its source.
auto sourceOf(const std::string& relative) -> std::string
{
    if (relative.ends_with(sidecarExtension))
        return relative.substr(0, relative.size() - sidecarExtension.size());
    return relative;
}

// The entries a sidecar or native file defines.
auto readEntries(const std::filesystem::path& file, const std::string& relative, std::size_t root)
    -> std::expected<std::vector<AssetEntry>, Error>
{
    auto text = readFile(file);
    if (!text)
        return std::unexpected{ std::move(text.error()) };

    std::vector<AssetEntry> entries;
    if (isSidecar(file))
    {
        auto sidecar = parseSidecar(*text);
        if (!sidecar)
            return makeError(sidecar.error().code, std::format("{}: {}", relative, sidecar.error().message));
        const auto type = typeOfImporter(sidecar->importer);
        if (type.empty())
            return makeError(ErrorCode::InvalidData, std::format("{}: unknown importer '{}'", relative, sidecar->importer));
        const auto source = sourceOf(relative);
        entries.push_back({ sidecar->id, root, source, {}, std::string{ type }, sidecar->settings });
        for (const auto& [key, id] : sidecar->subAssets)
        {
            if (!SubAssetKeys::isEntityKey(key)) // A model's entity IDs, not assets
                entries.push_back({ id, root, source, key, std::string{ SubAssetKeys::typeOf(key) }, {} });
        }
    }
    else
    {
        auto header = parseNativeHeader(*text);
        if (!header)
            return makeError(header.error().code, std::format("{}: {}", relative, header.error().message));
        entries.push_back({ header->id, root, relative, {}, header->type, {} });
    }
    return entries;
}

// Writes a sidecar with a new ID for the foreign file 'source', as the editor does on import.
auto createSidecar(const std::filesystem::path& source) -> std::expected<std::filesystem::path, Error>
{
    const auto meta = sidecarPath(source);
    const auto importer = importerFor(source);
    Sidecar sidecar;
    sidecar.id = AssetId::generate();
    sidecar.importer = std::string{ importer };
    if (importer == "texture")
        sidecar.settings.srgb = true; // Color data is the common case
    if (std::ofstream out{ meta, std::ios::binary })
        out << writeSidecar(sidecar);
    else
        return makeError(ErrorCode::FileNotFound, std::format("cannot write '{}'", meta.generic_string()));
    return meta;
}

// An entry as an error message names it.
auto nameOf(const AssetEntry& entry) -> std::string
{
    return entry.key.empty() ? entry.path : std::format("{} ({})", entry.path, entry.key);
}

// Orders the indexed files by root and path.
constexpr auto byRootAndPath = [](const auto& file) { return std::pair<std::size_t, std::string_view>{ file.root, file.path }; };

auto stampOf(const std::filesystem::path& file) -> FileStamp
{
    std::error_code ec;
    const auto time = std::filesystem::last_write_time(file, ec);
    if (ec)
        return {};
    const auto size = std::filesystem::file_size(file, ec);
    if (ec)
        return {};
    return { static_cast<std::int64_t>(time.time_since_epoch().count()), static_cast<std::uint64_t>(size) };
}

// The stamp of a file met by a directory walk. On Windows the entry holds it from the walk, where asking the path
// opens the file each time; the editor rescans the whole content folder twice a second (hot reload).
auto stampOf(const std::filesystem::directory_entry& file) -> FileStamp
{
    std::error_code ec;
    const auto time = file.last_write_time(ec);
    if (ec)
        return {};
    const auto size = file.file_size(ec);
    if (ec)
        return {};
    return { static_cast<std::int64_t>(time.time_since_epoch().count()), static_cast<std::uint64_t>(size) };
}

auto loadIndex(const std::filesystem::path& indexFile) -> IndexFile
{
    IndexFile index;
    if (indexFile.empty())
        return index;
    auto text = readFile(indexFile);
    if (!text)
        return index;
    if (const auto result = glz::read<readOptions>(index, *text); result)
    {
        log::warn("Ignoring the asset index '{}': {}", indexFile.generic_string(), glz::format_error(result, *text));
        return IndexFile{};
    }
    if (index.version != indexVersion)
        return IndexFile{};
    return index;
}

// The cached entries of a file, or none if one of them no longer parses.
auto cachedEntries(const IndexFileFile& file, std::size_t root) -> std::optional<std::vector<AssetEntry>>
{
    std::vector<AssetEntry> entries;
    for (const auto& entry : file.entries)
    {
        const auto id = AssetId::parse(entry.id);
        if (!id)
            return std::nullopt;
        entries.push_back({ *id, root, sourceOf(file.path), entry.key, entry.type, entry.key.empty() ? file.settings : ImportSettings{} });
    }
    return entries;
}
}

namespace detail
{
auto findCaseClash(std::span<const std::string> paths) -> std::optional<std::pair<std::string, std::string>>
{
    std::map<std::string, std::string> seen; // Lowercase path -> the path as found
    for (const auto& path : paths)
    {
        const auto [it, inserted] = seen.try_emplace(lowercase(path), path);
        if (!inserted && it->second != path)
            return std::pair{ it->second, path };
    }
    return std::nullopt;
}
}

auto importerFor(const std::filesystem::path& path) -> std::string_view
{
    const auto extension = lowercase(path.extension().generic_string());
    if (extension == ".gltf" || extension == ".glb" || extension == ".obj")
        return "model";
    if (extension == ".png" || extension == ".jpg" || extension == ".jpeg" || extension == ".tga" || extension == ".bmp")
        return "texture";
    if (extension == ".hdr")
        return "environment";
    if (extension == ".wav" || extension == ".ogg")
        return "audio";
    if (extension == ".ttf" || extension == ".otf")
        return "font";
    return {};
}

auto typeOfImporter(std::string_view importer) -> std::string_view
{
    if (importer == "model")
        return "Scene";
    if (importer == "texture")
        return "Texture";
    if (importer == "environment")
        return "Environment";
    if (importer == "audio")
        return "AudioClip";
    if (importer == "font")
        return "Font";
    return {};
}

auto isNativeFile(const std::filesystem::path& path) -> bool
{
    const auto extension = path.extension().generic_string();
    return std::ranges::find(AssetDatabase::nativeExtensions, extension) != AssetDatabase::nativeExtensions.end();
}

auto AssetDatabase::scan(ScanDesc desc) -> std::expected<AssetDatabase, Error>
{
    CachedFiles index;
    for (const auto& file : loadIndex(desc.indexFile).files)
    {
        const auto root = static_cast<std::size_t>(file.root);
        if (auto entries = cachedEntries(file, root))
            index.emplace(std::pair{ root, file.path }, CachedFile{ file.modified, file.size, std::move(*entries) });
    }
    AssetDatabase database;
    database.m_desc = std::move(desc);
    auto walked = walk(database.walkDesc());
    if (!walked)
        return std::unexpected{ std::move(walked.error()) };
    auto records = database.recordsOf(*walked);
    if (!records)
        return std::unexpected{ std::move(records.error()) };
    if (auto taken = database.take(std::move(*records), index); !taken)
        return std::unexpected{ std::move(taken.error()) };
    database.m_generation = 0;
    database.writeIndex();
    return database;
}

auto AssetDatabase::record(std::size_t root, std::string relative, const std::filesystem::path& file) -> IndexedFile
{
    const auto stamp = stampOf(file);
    IndexedFile record{ root, std::move(relative), stamp.modified, stamp.size, {} };
    if (isSidecar(file))
    {
        // The source of a sidecar: its path without ".meta"
        const auto source = file.parent_path() / file.stem();
        std::error_code ec;
        record.sourceExists = std::filesystem::is_regular_file(source, ec);
        const auto sourceStamp = record.sourceExists ? stampOf(source) : FileStamp{};
        record.sourceModified = sourceStamp.modified;
        record.sourceSize = sourceStamp.size;
    }
    else
    {
        record.sourceModified = stamp.modified;
        record.sourceSize = stamp.size;
    }
    return record;
}

auto AssetDatabase::walk(const WalkDesc& desc) -> std::expected<Walk, Error>
{
    Walk walk;
    walk.generation = desc.generation;
    for (const auto& root : desc.roots)
    {
        const auto& rootPath = root.path;
        std::error_code ec;
        if (!std::filesystem::is_directory(rootPath, ec))
            return makeError(ErrorCode::FileNotFound, std::format("asset root '{}' is not a folder", rootPath.generic_string()));

        auto& files = walk.roots.emplace_back();
        // An error while walking ends the walk, so it fails the scan instead of leaving assets out.
        std::error_code walkError;
        for (auto it = std::filesystem::recursive_directory_iterator{ rootPath, walkError };
            !walkError && it != std::filesystem::recursive_directory_iterator{}; it.increment(walkError))
        {
            // Dot-files and dot-folders (.git, .aegis, editor and OS files) are no assets.
            if (it->path().filename().native().starts_with('.'))
            {
                if (it->is_directory(ec))
                    it.disable_recursion_pending();
                continue;
            }
            if (!it->is_regular_file(ec))
                continue;
            const auto stamp = stampOf(*it);
            files.push_back({ it->path().lexically_relative(rootPath).generic_string(), stamp.modified, stamp.size });
        }
        if (walkError)
            return makeError(ErrorCode::FileNotFound,
                std::format("cannot read the asset root '{}': {}", rootPath.generic_string(), walkError.message()));
        std::ranges::sort(files, {}, &Walk::File::path);
    }
    return walk;
}

auto AssetDatabase::recordsOf(const Walk& walk) const -> std::expected<Records, Error>
{
    const auto& roots = m_desc.roots;
    if (walk.roots.size() != roots.size())
        return makeError(ErrorCode::InvalidArgument, std::format("the walk has {} roots, the database {}", walk.roots.size(), roots.size()));

    Records records;
    for (std::size_t root = 0; root < roots.size(); ++root)
    {
        const auto& rootPath = roots[root].path;
        const auto& walked = walk.roots[root];
        const auto find = [&](std::string_view path) -> const Walk::File* {
            const auto it = std::ranges::lower_bound(walked, path, {}, &Walk::File::path);
            return it != walked.end() && it->path == path ? &*it : nullptr;
        };

        std::vector<std::string> allPaths;
        allPaths.reserve(walked.size());
        std::vector<std::string> created; // The sidecars the walk missed, which this scan writes, relative to the root
        for (const auto& file : walked)
        {
            allPaths.push_back(file.path);
            // By the path as a string: the walk has many files, and this runs on the main thread
            const auto extension = extensionOf(file.path);
            const bool sidecarFile = extension == sidecarExtension;
            if (sidecarFile || std::ranges::contains(nativeExtensions, extension))
            {
                IndexedFile record{ root, file.path, file.modified, file.size, {} };
                // The source of a sidecar is its path without ".meta"; a native file is its own
                const auto* source = sidecarFile ? find(sourceOf(file.path)) : &file;
                record.sourceExists = source != nullptr;
                if (source)
                {
                    record.sourceModified = source->modified;
                    record.sourceSize = source->size;
                }
                records.files.push_back(std::move(record));
                continue;
            }
            // A file with a sidecar is an asset source, which its sidecar's record stands for
            auto sidecar = file.path + std::string{ sidecarExtension };
            if (find(sidecar))
                continue;
            const std::filesystem::path path{ file.path };
            if (m_desc.createSidecars && !roots[root].readOnly && !importerFor(path).empty())
            {
                // One written since the walk (on another thread) is taken as it is, not written over with new IDs
                std::error_code ec;
                if (!std::filesystem::exists(rootPath / std::filesystem::path{ sidecar }, ec))
                {
                    if (auto meta = createSidecar(rootPath / path); !meta)
                        return std::unexpected{ std::move(meta.error()) };
                }
                allPaths.push_back(sidecar);
                created.push_back(std::move(sidecar));
                continue;
            }
            records.others.push_back(OtherFile{ root, file.path, file.modified, file.size });
        }
        if (const auto clash = detail::findCaseClash(allPaths))
            return makeError(ErrorCode::InvalidData,
                std::format("'{}' and '{}' differ only in case; paths are case-sensitive", clash->first, clash->second));
        // Not in the walk: stamped by path
        for (auto& sidecar : created)
        {
            const auto file = rootPath / std::filesystem::path{ sidecar };
            auto& record = records.files.emplace_back(AssetDatabase::record(root, std::move(sidecar), file));
            record.written = true;
        }
    }
    std::ranges::sort(records.files, {}, byRootAndPath);
    return records;
}

auto AssetDatabase::take(Records records, const CachedFiles& index) -> std::expected<SourceChanges, Error>
{
    auto& [files, others] = records;
    const auto sameFile = [](const IndexedFile& a, const IndexedFile& b) {
        return !a.written && a.root == b.root && a.path == b.path && a.modified == b.modified && a.size == b.size && a.sourceExists == b.sourceExists &&
               a.sourceModified == b.sourceModified && a.sourceSize == b.sourceSize;
    };
    const auto sameOther = [](const OtherFile& a, const OtherFile& b) {
        return a.root == b.root && a.path == b.path && a.modified == b.modified && a.size == b.size;
    };
    // Nothing changed, what a poll finds almost always: no entry is touched
    if (std::ranges::equal(files, m_files, sameFile) && std::ranges::equal(others, m_others, sameOther))
    {
        m_filesRead = 0;
        return SourceChanges{};
    }

    // A file whose own stamp is unchanged keeps its entries, by ID; the others' entries are taken from the index or read
    std::vector<AssetId> kept;
    std::vector<AssetEntry> fresh;
    std::size_t filesRead = 0;
    auto earlier = m_files.begin();
    for (auto& file : files)
    {
        while (earlier != m_files.end() && byRootAndPath(*earlier) < byRootAndPath(file))
            ++earlier;
        if (!file.written && earlier != m_files.end() && byRootAndPath(*earlier) == byRootAndPath(file) && earlier->modified == file.modified &&
            earlier->size == file.size)
        {
            file.entries = earlier->entries;
            kept.insert(kept.end(), file.entries.begin(), file.entries.end());
            continue;
        }

        std::vector<AssetEntry> entries;
        if (const auto cached = index.find({ file.root, file.path });
            !file.written && cached != index.end() && cached->second.modified == file.modified && cached->second.size == file.size)
        {
            entries = cached->second.entries;
        }
        else
        {
            auto read = readEntries(m_desc.roots[file.root].path / std::filesystem::path{ file.path }, file.path, file.root);
            if (!read)
                return std::unexpected{ std::move(read.error()) };
            entries = std::move(*read);
            ++filesRead;
        }
        for (auto& entry : entries)
        {
            file.entries.push_back(entry.id);
            fresh.push_back(std::move(entry));
        }
    }

    // An ID that two files claim: two fresh entries, or a fresh and a kept one (the kept ones were unique already)
    std::ranges::sort(kept);
    std::ranges::sort(fresh, {}, &AssetEntry::id);
    for (std::size_t i = 0; i < fresh.size(); ++i)
    {
        const auto& entry = fresh[i];
        const AssetEntry* other = i > 0 && fresh[i - 1].id == entry.id ? &fresh[i - 1] : nullptr;
        if (!other && std::ranges::binary_search(kept, entry.id))
            other = find(entry.id);
        if (other)
            return makeError(ErrorCode::InvalidData, std::format("ID {} is used by both '{}' and '{}'", entry.id, nameOf(*other), nameOf(entry)));
    }

    const auto stays = [&](AssetId id) { return std::ranges::binary_search(kept, id) || std::ranges::binary_search(fresh, id, {}, &AssetEntry::id); };
    auto changes = diff(m_files, files);
    for (const auto& entry : m_entries)
    {
        if (!stays(entry.id))
            changes.gone.push_back(entry.id); // m_entries is sorted by ID
    }
    // The other files are not in the index: they alone do not rewrite it
    const bool rewrite = filesRead > 0 || !changes.empty();
    changes.files = diffOthers(m_others, others);

    // An entry that no file keeps goes (a file read again lists its entries anew)
    std::erase_if(m_entries, [&](const AssetEntry& entry) { return !std::ranges::binary_search(kept, entry.id); });
    const auto keptEnd = static_cast<std::ptrdiff_t>(m_entries.size());
    std::ranges::move(fresh, std::back_inserter(m_entries));
    std::ranges::inplace_merge(m_entries, m_entries.begin() + keptEnd, {}, &AssetEntry::id);
    m_files = std::move(files);
    m_others = std::move(others);
    m_filesRead = filesRead;
    ++m_generation;
    if (rewrite)
        writeIndex();
    return changes;
}

auto AssetDatabase::apply(Walk walk) -> std::expected<std::optional<SourceChanges>, Error>
{
    if (walk.generation != m_generation)
        return std::nullopt;
    auto records = recordsOf(walk);
    if (!records)
        return std::unexpected{ std::move(records.error()) };
    return take(std::move(*records), {});
}

auto AssetDatabase::rescan() -> std::expected<SourceChanges, Error>
{
    auto walked = walk(walkDesc());
    if (!walked)
        return std::unexpected{ std::move(walked.error()) };
    auto applied = apply(std::move(*walked));
    if (!applied)
        return std::unexpected{ std::move(applied.error()) };
    return std::move(**applied); // Walked at the database's generation, so not dropped
}

auto AssetDatabase::diff(std::span<const IndexedFile> before, std::span<const IndexedFile> after) -> SourceChanges
{
    // Both by the source a file names; a source has one sidecar (or is a native file), so the keys are unique.
    std::map<std::pair<std::size_t, std::string>, const IndexedFile*> old;
    for (const auto& file : before)
        old.emplace(std::pair{ file.root, sourceOf(file.path) }, &file);

    const auto differs = [](const IndexedFile& a, const IndexedFile& b) {
        return b.written || a.modified != b.modified || a.size != b.size || a.sourceModified != b.sourceModified || a.sourceSize != b.sourceSize;
    };

    // Each with its file, whose main ID (the first of its entries) pairs a removed and an added source into a move
    using Found = std::pair<SourceFile, const IndexedFile*>;
    std::vector<Found> added, removed;
    SourceChanges changes;
    for (const auto& file : after)
    {
        SourceFile source{ file.root, sourceOf(file.path) };
        const auto found = old.find({ source.root, source.path });
        const IndexedFile* earlier = found != old.end() ? found->second : nullptr;
        if (found != old.end())
            old.erase(found);

        const bool existed = earlier && earlier->sourceExists;
        if (!file.sourceExists)
        {
            if (existed)
                removed.emplace_back(std::move(source), earlier);
        }
        else if (!existed)
        {
            added.emplace_back(std::move(source), &file);
        }
        else if (differs(*earlier, file))
        {
            changes.changed.push_back(std::move(source));
        }
    }
    // A source whose file is gone from the scan: a native file, or a foreign file whose sidecar went too
    for (const auto& [key, file] : old)
    {
        if (file->sourceExists)
            removed.emplace_back(SourceFile{ key.first, key.second }, file);
    }

    std::map<AssetId, const Found*> removedById;
    for (const auto& found : removed)
    {
        if (!found.second->entries.empty())
            removedById.emplace(found.second->entries.front(), &found);
    }
    std::set<const Found*> movedFrom;
    for (auto& [source, file] : added)
    {
        const auto from = file->entries.empty() ? removedById.end() : removedById.find(file->entries.front());
        if (from == removedById.end())
        {
            changes.added.push_back(std::move(source));
            continue;
        }
        if (differs(*from->second->second, *file))
            changes.changed.push_back(source);
        changes.moved.push_back({ from->second->first, std::move(source) });
        movedFrom.insert(from->second);
    }
    for (auto& found : removed)
    {
        if (!movedFrom.contains(&found))
            changes.removed.push_back(std::move(found.first));
    }

    constexpr auto byRoot = [](const SourceFile& file) { return std::pair<std::size_t, std::string_view>{ file.root, file.path }; };
    std::ranges::sort(changes.changed, {}, byRoot);
    std::ranges::sort(changes.added, {}, byRoot);
    std::ranges::sort(changes.removed, {}, byRoot);
    std::ranges::sort(changes.moved, {}, [&](const SourceMove& move) { return byRoot(move.to); });
    return changes;
}

auto AssetDatabase::diffOthers(std::span<const OtherFile> before, std::span<const OtherFile> after) -> std::vector<SourceFile>
{
    std::vector<SourceFile> files;
    auto earlier = before.begin();
    for (const auto& file : after)
    {
        for (; earlier != before.end() && byRootAndPath(*earlier) < byRootAndPath(file); ++earlier)
            files.push_back({ earlier->root, earlier->path }); // Removed
        if (earlier != before.end() && byRootAndPath(*earlier) == byRootAndPath(file))
        {
            if (earlier->modified != file.modified || earlier->size != file.size)
                files.push_back({ file.root, file.path });
            ++earlier;
        }
        else
        {
            files.push_back({ file.root, file.path }); // Added
        }
    }
    for (; earlier != before.end(); ++earlier)
        files.push_back({ earlier->root, earlier->path });
    return files;
}

auto modelsReading(std::span<const SourceFile> files, std::span<const ModelDependencies> models) -> std::vector<SourceFile>
{
    std::set<std::pair<std::size_t, std::string_view>> changed;
    for (const auto& file : files)
        changed.emplace(file.root, file.path);
    std::vector<SourceFile> reading;
    for (const auto& [model, dependencies] : models)
    {
        const auto folder = std::filesystem::path{ model.path }.parent_path();
        const bool reads = std::ranges::any_of(dependencies, [&](const std::string& dependency) {
            const std::u8string utf8(dependency.begin(), dependency.end());
            const auto path = (folder / std::filesystem::path{ utf8 }).lexically_normal().generic_string();
            return changed.contains({ model.root, path });
        });
        if (reads)
            reading.push_back(model);
    }
    return reading;
}

auto AssetDatabase::addFile(std::size_t root, std::string_view path) -> std::expected<void, Error>
{
    if (root >= m_desc.roots.size())
        return makeError(ErrorCode::InvalidArgument, std::format("there is no asset root {}", root));
    // Before anything is written: a walk from before may miss the file, or the sidecar written below
    ++m_generation;
    const auto& [rootPath, readOnly] = m_desc.roots[root];
    const std::string source{ path };
    const auto native = isNativeFile(source);
    if (!native && importerFor(source).empty())
        return makeError(ErrorCode::InvalidData, std::format("'{}' is no asset file", source));

    std::error_code ec;
    if (!std::filesystem::is_regular_file(rootPath / source, ec))
        return makeError(ErrorCode::FileNotFound, std::format("'{}' does not exist", source));
    const auto relative = native ? source : source + std::string{ sidecarExtension };
    const auto file = rootPath / relative;
    if (!native && m_desc.createSidecars && !readOnly && !std::filesystem::exists(file, ec))
    {
        if (auto meta = createSidecar(rootPath / source); !meta)
            return std::unexpected{ std::move(meta.error()) };
    }

    std::vector<std::string> paths{ source };
    for (const auto& entry : m_entries)
    {
        if (entry.root == root)
            paths.push_back(entry.path);
    }
    if (const auto clash = detail::findCaseClash(paths))
        return makeError(ErrorCode::InvalidData,
            std::format("'{}' and '{}' differ only in case; paths are case-sensitive", clash->first, clash->second));

    auto entries = readEntries(file, relative, root);
    if (!entries)
        return std::unexpected{ std::move(entries.error()) };

    // The file's earlier entries are replaced, so only an ID of another file clashes.
    const auto isOwn = [&](const AssetEntry& entry) { return entry.root == root && entry.path == source; };
    std::ranges::sort(*entries, {}, &AssetEntry::id);
    for (std::size_t i = 0; i < entries->size(); ++i)
    {
        const auto& entry = (*entries)[i];
        const auto* other = find(entry.id);
        if (other && isOwn(*other))
            other = nullptr;
        if (i > 0 && (*entries)[i - 1].id == entry.id)
            other = &(*entries)[i - 1];
        if (other)
            return makeError(ErrorCode::InvalidData,
                std::format("ID {} of '{}' is already used by '{}'", entry.id, nameOf(entry), nameOf(*other)));
    }

    std::erase_if(m_entries, isOwn);
    // A foreign file seen without its sidecar was one of the other files
    std::erase_if(m_others, [&](const OtherFile& other) { return other.root == root && other.path == source; });
    auto record = AssetDatabase::record(root, relative, file);
    for (auto& entry : *entries)
    {
        record.entries.push_back(entry.id);
        m_entries.insert(std::ranges::lower_bound(m_entries, entry.id, {}, &AssetEntry::id), std::move(entry));
    }
    const std::pair<std::size_t, std::string_view> key{ root, relative };
    if (const auto it = std::ranges::lower_bound(m_files, key, {}, byRootAndPath); it != m_files.end() && byRootAndPath(*it) == key)
        *it = std::move(record);
    else
        m_files.insert(it, std::move(record));

    writeIndex();
    return {};
}

auto AssetDatabase::writeIndex() const -> void
{
    const auto& indexFile = m_desc.indexFile;
    if (indexFile.empty())
        return;

    IndexFile index;
    for (const auto& file : m_files)
    {
        IndexFileFile record{ file.root, file.path, file.modified, file.size, {}, {} };
        for (const auto id : file.entries)
        {
            const auto* entry = find(id);
            if (!entry)
                continue;
            if (entry->key.empty())
                record.settings = entry->settings;
            record.entries.push_back({ id.toString(), entry->key, entry->type });
        }
        index.files.push_back(std::move(record));
    }

    std::string json;
    (void)glz::write<writeOptions>(index, json);
    std::error_code ec;
    std::filesystem::create_directories(indexFile.parent_path(), ec);
    if (std::ofstream out{ indexFile, std::ios::binary })
        out << json;
    else
        log::warn("Cannot write the asset index '{}'", indexFile.generic_string());
}

auto AssetDatabase::find(AssetId id) const -> const AssetEntry*
{
    const auto it = std::ranges::lower_bound(m_entries, id, {}, &AssetEntry::id);
    return it != m_entries.end() && it->id == id ? &*it : nullptr;
}

auto AssetDatabase::find(std::size_t root, std::string_view path, std::string_view key) const -> std::optional<AssetId>
{
    for (const auto& entry : m_entries)
    {
        if (entry.root == root && entry.path == path && entry.key == key)
            return entry.id;
    }
    return std::nullopt;
}

auto AssetDatabase::addSubAssets(std::size_t root, std::string_view path, std::span<const std::pair<std::string, AssetId>> parts)
    -> std::expected<void, Error>
{
    // A copy: 'path' may name an entry's path, which an insertion below moves
    const std::string source{ path };
    for (const auto& [key, id] : parts)
    {
        if (const auto* existing = find(id))
        {
            if (existing->root == root && existing->path == source && existing->key == key)
                continue;
            return makeError(ErrorCode::InvalidData,
                std::format("ID {} for '{}' ({}) is already used by '{}'", id, source, key, existing->path));
        }
        const AssetEntry entry{ id, root, source, key, std::string{ SubAssetKeys::typeOf(key) }, {} };
        // The sidecar's record keeps it too, so a rescan that takes the file as it was (and the index) keeps the part
        const auto sidecar = entry.path + std::string{ sidecarExtension };
        const std::pair<std::size_t, std::string_view> fileKey{ root, sidecar };
        if (const auto it = std::ranges::lower_bound(m_files, fileKey, {}, byRootAndPath); it != m_files.end() && byRootAndPath(*it) == fileKey)
            it->entries.push_back(id);
        m_entries.insert(std::ranges::lower_bound(m_entries, id, {}, &AssetEntry::id), entry);
        ++m_generation; // A walk from before was taken against the database without it
    }
    return {};
}

auto AssetDatabase::absolutePath(const AssetEntry& entry) const -> std::filesystem::path
{
    return m_desc.roots[entry.root].path / entry.path;
}
}
