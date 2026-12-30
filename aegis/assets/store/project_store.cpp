module aegis.assets.store;
import std;
import aegis.core;

namespace aegis::assets
{
ProjectStore::ProjectStore(AssetDatabase database, ImportCache importCache, const Importer* importer) :
    m_database{ std::move(database) },
    m_importCache{ std::move(importCache) },
    m_importer{ importer }
{
    for (const auto& root : m_database.roots())
        m_roots.push_back(root.path);
}

auto ProjectStore::open(Desc desc) -> std::expected<std::unique_ptr<ProjectStore>, Error>
{
    auto database = AssetDatabase::scan(std::move(desc.scan));
    if (!database)
        return std::unexpected{ std::move(database.error()) };
    ImportCache importCache{ std::move(desc.importCache), desc.importer };
    if (desc.evict)
        (void)importCache.evict();
    return std::unique_ptr<ProjectStore>{ new ProjectStore{ std::move(*database), std::move(importCache), desc.importer } };
}

auto ProjectStore::find(AssetId id) const -> const AssetEntry*
{
    return m_database.find(id);
}

auto ProjectStore::find(std::size_t root, std::string_view path, std::string_view key) const -> std::optional<AssetId>
{
    return m_database.find(root, path, key);
}

auto ProjectStore::entries() const -> std::span<const AssetEntry>
{
    return m_database.entries();
}

auto ProjectStore::loadModel(const AssetEntry& entry, core::JobSystem* jobs) const -> std::expected<ModelLoad, Error>
{
    return m_importCache.loadModel(absolutePath(entry), entry.settings, jobs);
}

auto ProjectStore::modelImages(const AssetEntry& entry) const -> std::expected<std::vector<std::string>, Error>
{
    if (!m_importer)
        return makeError(ErrorCode::UnsupportedFormat, std::format("'{}' cannot be parsed: this store has no importer", entry.path));
    return m_importer->modelImages(absolutePath(entry));
}

auto ProjectStore::loadTexture(const AssetEntry& entry, const TextureImport& import) const -> std::expected<TextureLoad, Error>
{
    return m_importCache.loadTextureFile(absolutePath(entry), import);
}

auto ProjectStore::loadEmbeddedTexture(std::span<const std::byte> encoded, const TextureImport& import, const ImageData* decoded) const
    -> std::expected<TextureLoad, Error>
{
    return m_importCache.loadTexture(encoded, import, decoded);
}

auto ProjectStore::loadAudio(const AssetEntry& entry) const -> std::expected<AudioLoad, Error>
{
    return m_importCache.loadAudioFile(absolutePath(entry));
}

auto ProjectStore::read(const AssetEntry& entry) const -> std::expected<std::string, Error>
{
    auto text = core::readText(absolutePath(entry));
    if (!text)
        return makeError(ErrorCode::FileNotFound, std::move(text.error()));
    return std::move(*text);
}

auto ProjectStore::sidecar(const AssetEntry& entry) const -> std::optional<std::string>
{
    // A sidecar that is missing or cannot be read is none
    auto text = core::readText(sidecarPath(absolutePath(entry)));
    return text ? std::optional{ std::move(*text) } : std::nullopt;
}

auto ProjectStore::absolutePath(const AssetEntry& entry) const -> std::filesystem::path
{
    return m_roots[entry.root] / entry.path;
}

auto ProjectStore::readOnly(const AssetEntry& entry) const -> bool
{
    return m_database.roots()[entry.root].readOnly;
}

auto ProjectStore::writeSidecar(const AssetEntry& entry, const Sidecar& sidecar) -> std::expected<void, Error>
{
    const auto path = sidecarPath(absolutePath(entry));
    // A sidecar that is there but read-only stays as it is, with the error an in-place write gave: the rename of an
    // atomic write would replace it on Linux, and fail with another text on Windows
    std::error_code error;
    if (std::filesystem::exists(path, error) && !std::ofstream{ path, std::ios::binary | std::ios::app })
        return makeError(ErrorCode::FileNotFound, std::format("cannot write '{}'", path.generic_string()));
    if (auto written = core::writeFileAtomically(path, assets::writeSidecar(sidecar)); !written)
        return makeError(ErrorCode::FileNotFound, std::move(written.error()));
    // Reads the file back, so a write that was cut off fails here
    return m_database.addFile(entry.root, entry.path);
}

auto ProjectStore::dependencies(const AssetEntry& entry) const -> std::expected<std::vector<std::string>, Error>
{
    return m_importCache.dependencies(absolutePath(entry), entry.settings);
}

auto ProjectStore::dump(AssetId id) const -> std::expected<std::string, Error>
{
    const auto* entry = m_database.find(id);
    if (!entry)
        return makeError(ErrorCode::InvalidArgument, std::format("No asset has the ID {}", id));

    const auto importer = importerFor(entry->path);
    if (entry->key.empty() && (importer == "texture" || importer == "environment"))
    {
        // A texture entry is found by the image's bytes and settings.
        const auto bytes = read(*entry);
        if (!bytes)
            return makeError(ErrorCode::FileNotFound, std::format("Cannot read '{}'", entry->path));
        return m_importCache.dumpTexture(std::as_bytes(std::span{ *bytes }),
            { .name = entry->path, .srgb = textureSrgb(entry->settings, true), .environment = importer == "environment" });
    }

    // A mesh or an embedded texture is a part of its model file's entry; a texture's settings are in the model's sidecar.
    auto model = id;
    std::string_view partKey;
    ImportSettings partSettings;
    if (!entry->key.empty())
    {
        const auto owner = m_database.find(entry->root, entry->path);
        if ((entry->type != "StaticMesh" && entry->type != "Texture") || !owner)
            return makeError(ErrorCode::InvalidArgument, std::format("{} is '{}' of '{}'; only models, their meshes and textures are cached", id, entry->key, entry->path));
        model = *owner;
        partKey = entry->key;
        if (const auto text = sidecar(*entry))
        {
            if (const auto parsed = parseSidecar(*text))
            {
                if (const auto found = parsed->partSettings.find(entry->key); found != parsed->partSettings.end())
                    partSettings = found->second;
            }
        }
    }
    else if (importer != "model")
    {
        return makeError(ErrorCode::InvalidArgument, std::format("{} is '{}'; only models, their meshes and textures are cached", id, entry->path));
    }

    const auto* modelEntry = m_database.find(model);
    return m_importCache.dump(absolutePath(*modelEntry), modelEntry->settings, partKey, partSettings);
}
}
