module aegis.asset_library;

import std;
import aegis.audio;
import aegis.core;
import aegis.paths;
import aegis.reflect;
import aegis.serialize;
import aegis.world;

namespace aegis
{
using assets::AssetId;
using assets::AssetRef;
using assets::AssetSlot;
using assets::AssetState;

namespace
{
auto readFile(const std::filesystem::path& path) -> std::optional<std::string>
{
    std::ifstream stream{ path, std::ios::binary };
    if (!stream)
        return std::nullopt;
    return std::string{ std::istreambuf_iterator<char>{ stream }, std::istreambuf_iterator<char>{} };
}

}

class AssetLibrary::Impl
{
public:
    // What a loader's prepare step returns: the CPU data its upload step takes, or why it failed.
    template<class T>
    using Prepared = std::expected<T, std::string>;

    // 'device' and 'bakeEnvironment' are null and empty for a library without a device; with 'jobs', requests load in
    // the background, uploading 'uploadBudget' bytes per update at most
    Impl(rhi::Device* device, std::uint32_t framesInFlight, assets::DefaultAssets defaults, EnvironmentBaker bakeEnvironment,
        assets::AssetDatabase database, assets::ImportCache importCache, core::JobSystem* jobs, std::uint64_t uploadBudget) :
        m_device{ device },
        m_framesInFlight{ framesInFlight },
        m_defaults{ std::move(defaults) },
        m_bakeEnvironment{ std::move(bakeEnvironment) },
        m_database{ std::move(database) },
        m_importCache{ std::move(importCache) },
        m_jobs{ jobs },
        m_uploadBudget{ uploadBudget },
        m_cache{ jobs }
    {
    }

    // The loaders keep 'this'
    Impl(const Impl&) = delete;
    auto operator=(const Impl&) -> Impl& = delete;

    [[nodiscard]] auto defaults() const -> const assets::DefaultAssets& { return m_defaults; }
    [[nodiscard]] auto database() const -> const assets::AssetDatabase& { return m_database; }
    [[nodiscard]] auto database() -> assets::AssetDatabase& { return m_database; }
    [[nodiscard]] auto rescan() -> std::expected<assets::SourceChanges, assets::Error> { return m_database.rescan(); }

    auto beginRescan() -> void
    {
        if (m_walk)
            return;
        // The job has its own copy of the roots and writes only its result: it may outlive the library
        auto result = std::make_shared<std::optional<WalkResult>>();
        auto job = core::submit(m_jobs, [desc = m_database.walkDesc(), result] { *result = assets::AssetDatabase::walk(desc); });
        m_walk = PendingWalk{ std::move(job), std::move(result) };
    }
    [[nodiscard]] auto rescanPending() const -> bool { return m_walk.has_value(); }

    [[nodiscard]] auto finishRescan() -> std::optional<std::expected<assets::SourceChanges, assets::Error>>
    {
        if (!m_walk || !m_walk->job.done())
            return std::nullopt;
        auto walked = std::move(**m_walk->result);
        m_walk.reset();
        if (!walked)
            return std::unexpected{ std::move(walked.error()) };
        auto applied = m_database.apply(std::move(*walked));
        if (!applied)
            return std::unexpected{ std::move(applied.error()) };
        if (!*applied)
        {
            // The database changed since the walk began (addFile, a model's new parts): walk again
            beginRescan();
            return std::nullopt;
        }
        return std::move(**applied);
    }

    auto reload(const assets::SourceChanges& changes) -> ReloadResult
    {
        ReloadResult result;
        // A changed file that is no asset (a glTF's buffer) reloads the loaded models whose import read it, as changed
        const auto dependents = loadedModelsReading(changes.files);
        // A texture's descriptor is rewritten in place, and no frame may still draw what is swapped out: the device
        // idles first, once, if anything loaded is affected (a new file, a moved one or a saved scene is not)
        if (dependents.empty() && !affectsLoaded(changes))
            return result;
        if (m_device)
            m_device->waitIdle();

        const auto reloadId = [&](AssetId id, bool log) {
            const auto types = m_cache.reload(id, log);
            if (types.empty())
                return;
            result.reloaded.push_back(id);
            result.resync = result.resync || std::ranges::any_of(types, [](std::string_view type) {
                return type == assets::StaticMesh::assetType || type == assets::Material::assetType || type == assets::Model::assetType;
            });
        };
        for (const auto* files : { &changes.changed, &changes.added, &changes.removed, &dependents })
        {
            for (const auto& file : *files)
            {
                // A model whose source and buffer both changed reloads once
                if (files == &dependents && std::ranges::contains(changes.changed, file))
                    continue;
                reloadFile(file, result, reloadId);
            }
        }
        // The IDs that left the database (a removed material file's, say): their loads now fail, giving the fallback
        for (const auto id : changes.gone)
            reloadId(id, true);
        return result;
    }
    [[nodiscard]] auto importCache() const -> const assets::ImportCache& { return m_importCache; }
    [[nodiscard]] auto cache() -> AssetCache& { return m_cache; }

    // Publishes the finished requests while the uploads this call queued stay under the budget. The first upload goes
    // whatever its size, so a part larger than the budget still makes progress.
    auto update() -> void
    {
        if (!m_device)
        {
            (void)m_cache.update();
            return;
        }
        const auto start = m_device->queuedUploadBytes();
        (void)m_cache.update([this, start] {
            const auto queued = m_device->queuedUploadBytes() - start;
            return queued == 0 || queued < m_uploadBudget;
        });
    }

    // Registers the asset loaders of the engine's asset types. Without a device, the GPU types' loads fail.
    [[nodiscard]] auto registerLoaders() -> std::expected<void, AssetLibraryError>
    {
        if (!m_device)
            return registerDeviceFreeLoaders();
        const auto registered = std::array{
            // A reloaded texture keeps its object and descriptors, which materials hold
            m_cache.registerLoader<assets::Texture>({
                .load = [this](AssetId id) { return loadTexture(id); },
                .prepare = [this](AssetId id) { return requestTexture(id); },
                .fallback = [this](AssetId id) { return id != assets::engine::checker ? m_cache.load<assets::Texture>(assets::engine::checker).shared() : nullptr; },
                .update = [this](assets::Texture& loaded, std::shared_ptr<assets::Texture> fresh) { return updateTexture(loaded, std::move(fresh)); },
            }),
            m_cache.registerLoader<assets::StaticMesh>({
                .load = [this](AssetId id) { return loadPart<assets::StaticMesh>(id, "mesh"); },
                .prepare = [this](AssetId id) { return requestPart<assets::StaticMesh>(id); },
                .fallback = [this](AssetId) { return cubeMesh(); },
            }),
            m_cache.registerLoader<assets::Material>({
                .load = [this](AssetId id) { return loadMaterial(id); },
                .prepare = [this](AssetId id) { return requestMaterial(id); },
                .fallback = [this](AssetId) { return fallbackMaterial(); },
            }),
            m_cache.registerLoader<assets::Environment>({
                .load = [this](AssetId id) { return loadEnvironment(id); },
                .prepare = [this](AssetId id) { return requestEnvironment(id); },
                .fallback = [this](AssetId) { return blackEnvironment(); },
            }),
            m_cache.registerLoader<assets::Model>({
                .load = [this](AssetId id) { return loadModel(id); },
                .prepare = [this](AssetId id) { return requestModel(id); },
                .fallback = [this](AssetId id) { return id != assets::engine::cube ? m_cache.load<assets::Model>(assets::engine::cube).shared() : nullptr; },
            }),
            m_cache.registerLoader<assets::AudioClip>(audioClipLoader()), // A missing clip is silent
            m_cache.registerLoader<assets::CollisionMesh>(collisionMeshLoader()),
            // A failure of a scene file is not logged: instantiating an instance of it returns it. One of a model
            // file's scene was logged by its model.
            m_cache.registerLoader<serialize::Scene>({
                .load = [this](AssetId id) { return loadSceneAsset(id); },
                .prepare = [this](AssetId id) { return requestSceneAsset(id); },
                .fallback = [this](AssetId id) { return sceneFallback(id); },
                .ready = [this] { return m_types != nullptr; },
                .logFailures = false,
            }),
        };
        return firstError(registered);
    }

    // Reads the scene file 'id', checked against 'types'. A model file's scene is the one loadScene keeps.
    auto readScene(AssetId id, const reflect::TypeRegistry& types) -> std::expected<serialize::Scene, AssetLibraryError>
    {
        const auto* entry = m_database.find(id);
        if (entry && isModelFile(*entry))
        {
            const auto scene = loadScene(id, types);
            if (!scene)
                return makeError(AssetLibraryErrorCode::ReadFailed, scene.slot()->message);
            return *scene;
        }
        return readSceneFile(id, types);
    }

    // The scene file or model file 'id' as an asset, read against 'types' on first use (the scene loader reads them
    // while this runs).
    auto loadScene(AssetId id, const reflect::TypeRegistry& types) -> AssetRef<serialize::Scene>
    {
        const auto* outer = std::exchange(m_types, &types);
        auto scene = m_cache.load<serialize::Scene>(id);
        m_types = outer;
        return scene;
    }

    // loadScene, but a model file's scene is requested: pending until its model has published (requestSceneAsset).
    auto requestScene(AssetId id, const reflect::TypeRegistry& types) -> AssetRef<serialize::Scene>
    {
        const auto* outer = std::exchange(m_types, &types);
        auto scene = m_cache.request<serialize::Scene>(id);
        m_types = outer;
        return scene;
    }

    // Requests the assets a component read from a scene file names by ID only (a reference without a slot): every
    // AssetRef field of its type, through the asset loader of the field's asset type.
    auto resolve(const reflect::TypeInfo& type, void* component, const reflect::TypeRegistry& types) -> void
    {
        // A sky without an environment shows the default one
        if (type.type == typeid(Sky))
        {
            auto& sky = *static_cast<Sky*>(component);
            if (!sky.environment.id().valid())
                sky.environment = defaultEnvironment();
        }
        // The scene loader reads a scene file against the types (a SceneInstance's scene, a script's spawned scene)
        const auto* outer = std::exchange(m_types, &types);
        for (const reflect::FieldInfo& field : type.fields)
        {
            if (field.kind != reflect::FieldKind::AssetRef || !field.assetSlot || field.assetSlot->hasSlot(component))
                continue;
            const auto id = std::get<std::uint64_t>(field.getter(component));
            if (id == 0)
                continue;
            if (auto slot = m_cache.requestSlot(field.assetType, AssetId{ id }))
                field.assetSlot->setSlot(component, std::move(slot));
            else
                log::warn("Cannot load asset {} of field '{}' of '{}': no asset loader for the asset type '{}'", AssetId{ id }, field.name, type.name, field.assetType);
        }
        m_types = outer;
    }

    auto createMaterial(std::shared_ptr<const assets::MaterialTemplate> materialTemplate) -> std::expected<AssetRef<assets::Material>, AssetLibraryError>
    {
        if (!m_device)
            return makeError(AssetLibraryErrorCode::CreateFailed, "cannot create a material: the asset library has no device");
        if (!materialTemplate)
            materialTemplate = m_defaults.pbrTemplate;
        auto material = assets::Material::create(*m_device, std::move(materialTemplate), m_framesInFlight);
        if (!material)
            return makeError(AssetLibraryErrorCode::CreateFailed, material.error(), "cannot create a material");
        return m_cache.fill<assets::Material>(AssetId::generate(), std::move(*material));
    }

    auto copyMaterial(const AssetRef<assets::Material>& source) -> std::expected<AssetRef<assets::Material>, AssetLibraryError>
    {
        if (!source)
            return createMaterial(nullptr);
        auto material = source->copy();
        if (!material)
            return makeError(AssetLibraryErrorCode::CreateFailed, material.error(), "cannot copy a material");
        return m_cache.fill<assets::Material>(AssetId::generate(), std::move(*material));
    }

    // Made with the library (create), so its slot is there before any scene loads; the library holds it, so a collect
    // never takes it.
    auto defaultEnvironment() -> AssetRef<assets::Environment>
    {
        if (!m_defaultEnvironment.slot())
            m_defaultEnvironment = m_cache.fill<assets::Environment>(AssetId::generate(), blackEnvironment());
        return m_defaultEnvironment;
    }

    auto collect() -> std::size_t
    {
        // The fallback material holds the checker texture; the next failed material makes it again. The failed
        // material slots that hold it go in the first collect, then the checker in a second one.
        auto erased = m_cache.collect();
        if (m_fallbackMaterial.use_count() == 1)
        {
            m_fallbackMaterial.reset();
            erased += m_cache.collect();
        }
        return erased;
    }

    auto applyMaterialFile(AssetId id, const serialize::MaterialFile& file) -> std::expected<void, AssetLibraryError>
    {
        const auto* found = m_database.find(id);
        if (!found)
            return makeError(AssetLibraryErrorCode::NotFound, std::format("no asset has the ID {}", id));
        // A copy: its textures may load a model, which moves the database's entries
        const std::optional<assets::AssetEntry> entry{ *found };
        if (entry->type != "Material" || !entry->key.empty())
            return makeError(AssetLibraryErrorCode::WrongType, std::format("'{}' is not a material file", entry->path));

        auto material = m_cache.load<assets::Material>(id);
        if (material.state() != AssetState::Ready)
            return makeError(AssetLibraryErrorCode::ReadFailed, std::format("'{}' did not load: {}", entry->path, material.slot()->message));
        auto materialTemplate = fileTemplate(file);
        if (!materialTemplate)
            return makeError(AssetLibraryErrorCode::InvalidValue, std::format("'{}': {}", entry->path, materialTemplate.error()));
        if (*materialTemplate != material->materialTemplate())
            return makeError(AssetLibraryErrorCode::InvalidValue, std::format("'{}': its template cannot change while it is loaded", entry->path));

        // Every value is converted before any is set, so a bad one changes nothing
        std::unordered_map<std::string, assets::MaterialValue> overrides;
        for (const auto& value : file.parameters.items)
        {
            auto converted = convertParameter(**materialTemplate, value);
            if (!converted)
                return makeError(AssetLibraryErrorCode::InvalidValue, std::format("'{}': {}", entry->path, converted.error()));
            overrides.insert_or_assign(value.key, std::move(*converted));
        }
        if (auto set = material.shared()->setOverrides(std::move(overrides)); !set)
            return makeError(AssetLibraryErrorCode::InvalidValue, set.error(), std::format("cannot set the parameters of '{}'", entry->path));
        // The renderer moves the material's instances to the new variant's batch (InstanceStore::syncVariants)
        material.shared()->setAlphaMode(file.alphaMode);
        material.shared()->setCullMode(file.cullMode);
        return {};
    }

private:
    template<std::size_t N>
    static auto firstError(const std::array<std::expected<void, AssetLibraryError>, N>& results) -> std::expected<void, AssetLibraryError>
    {
        for (const auto& result : results)
        {
            if (!result)
                return std::unexpected{ result.error() };
        }
        return {};
    }

    // The loaders of the types without GPU objects, which load with or without a device.
    auto audioClipLoader() -> AssetLoader<assets::AudioClip>
    {
        return { .load = [this](AssetId id) { return loadAudioClip(id); }, .prepare = [this](AssetId id) { return requestAudioClip(id); } };
    }
    auto collisionMeshLoader() -> AssetLoader<assets::CollisionMesh>
    {
        return { .load = [this](AssetId id) { return loadCollisionMesh(id); }, .prepare = [this](AssetId id) { return requestCollisionMesh(id); } };
    }

    // A GPU type's loader in a library without a device: every load fails, with no fallback.
    template<class T>
    static auto noDeviceLoader() -> AssetLoader<T>
    {
        return { .load = [](AssetId) -> Loaded<T> { return std::unexpected{ "the asset library has no device" }; } };
    }

    // The loaders of a library without a device: the GPU types fail, the others load as with one.
    [[nodiscard]] auto registerDeviceFreeLoaders() -> std::expected<void, AssetLibraryError>
    {
        const auto registered = std::array{
            m_cache.registerLoader<assets::Texture>(noDeviceLoader<assets::Texture>()),
            m_cache.registerLoader<assets::StaticMesh>(noDeviceLoader<assets::StaticMesh>()),
            m_cache.registerLoader<assets::Material>(noDeviceLoader<assets::Material>()),
            m_cache.registerLoader<assets::Environment>(noDeviceLoader<assets::Environment>()),
            m_cache.registerLoader<assets::Model>(noDeviceLoader<assets::Model>()),
            m_cache.registerLoader<assets::AudioClip>(audioClipLoader()),
            m_cache.registerLoader<assets::CollisionMesh>(collisionMeshLoader()),
            m_cache.registerLoader<serialize::Scene>({
                .load = [this](AssetId id) { return loadSceneAsset(id); },
                .fallback = [this](AssetId id) { return sceneFallback(id); },
                .ready = [this] { return m_types != nullptr; },
                .logFailures = false,
            }),
        };
        return firstError(registered);
    }

    // The model files with a loaded asset whose import read one of 'files' (assets::SourceChanges::files), found through
    // the import cache's manifests. A model without a manifest (its import failed) maps to none.
    auto loadedModelsReading(std::span<const assets::SourceFile> files) const -> std::vector<assets::SourceFile>
    {
        if (files.empty())
            return {};
        std::vector<assets::ModelDependencies> models;
        for (const auto& entry : m_database.entries())
        {
            if (!entry.key.empty() || entry.type != serialize::Scene::assetType || assets::isNativeFile(entry.path) || !m_cache.loaded(entry.id))
                continue;
            if (auto dependencies = m_importCache.dependencies(m_database.absolutePath(entry), entry.settings); dependencies && !dependencies->empty())
                models.push_back({ { entry.root, entry.path }, std::move(*dependencies) });
        }
        return assets::modelsReading(files, models);
    }

    // Whether a reload of 'changes' would touch a loaded asset: one of the files' IDs, or a gone ID, has a slot.
    auto affectsLoaded(const assets::SourceChanges& changes) const -> bool
    {
        if (std::ranges::any_of(changes.gone, [this](AssetId id) { return m_cache.loaded(id); }))
            return true;
        std::set<std::pair<std::size_t, std::string_view>> files;
        for (const auto* list : { &changes.changed, &changes.added, &changes.removed })
        {
            for (const auto& file : *list)
                files.emplace(file.root, file.path);
        }
        return std::ranges::any_of(m_database.entries(), [&](const assets::AssetEntry& entry) {
            return files.contains({ entry.root, entry.path }) && m_cache.loaded(entry.id);
        });
    }

    // Reloads the loaded assets of one source file: its main asset, and for a model file the parts the new import
    // fills, then the loaded parts it did not fill, which fall back.
    template<class ReloadId>
    auto reloadFile(const assets::SourceFile& file, ReloadResult& result, const ReloadId& reloadId) -> void
    {
        const auto main = m_database.find(file.root, file.path);
        if (!main)
            return; // A removed native file or sidecar: its IDs are in SourceChanges::gone
        std::vector<AssetId> parts;
        for (const auto& entry : m_database.entries())
        {
            if (entry.root == file.root && entry.path == file.path && !entry.key.empty())
                parts.push_back(entry.id);
        }
        if (parts.empty())
        {
            reloadId(*main, true);
            return;
        }

        std::unordered_set<AssetId> filled;
        m_filledParts = &filled;
        reloadId(*main, true);
        // The parts the model's load filled have their new contents (new parts join the database). The loaded parts it
        // did not fill fall back, quietly when the whole model failed, which was logged.
        const auto model = m_cache.find<assets::Model>(*main);
        const bool modelFailed = model && model->state() == AssetState::Failed;
        for (const auto part : parts)
        {
            if (filled.contains(part))
            {
                // The model's load filled its GPU types; a mesh's collision mesh reads the file again
                m_cache.reload<assets::CollisionMesh>(part);
                result.reloaded.push_back(part);
                result.resync = true;
            }
            else
            {
                reloadId(part, !modelFailed);
            }
        }
        m_filledParts = nullptr;
    }

    // A texture's update hook: it takes the image of 'fresh', or for a failed reload of a new checker (the fallback
    // texture is shared).
    auto updateTexture(assets::Texture& loaded, std::shared_ptr<assets::Texture> fresh) -> std::expected<void, std::string>
    {
        if (!fresh)
        {
            auto checker = loadTexture(assets::engine::checker);
            if (!checker)
                return std::unexpected{ std::format("cannot load the fallback: {}", checker.error()) };
            fresh = std::move(*checker);
        }
        if (auto adopted = loaded.adopt(*fresh); !adopted)
            return std::unexpected{ assets::describe(adopted.error()) };
        return {};
    }

    // The loaders of the engine's types. A part of a model file (a mesh, a material or an embedded texture) loads its
    // model, which fills the slots of all its parts.
    //
    // A file's loader looks up its entry, then runs a prepare step and an upload step. The prepare (prepareTexture,
    // prepareModel, ...) does the CPU work: it reads the import cache, writing its entries, and decodes. It calls no
    // device, fills no slot and writes neither the database nor a sidecar, and it takes copies of what it reads from
    // the database (the entry, its absolute path, a model's sidecar), so it can run on a worker. The upload
    // (uploadTexture, uploadModel, ...) creates the GPU objects and does the bookkeeping that belongs on the calling
    // thread; for a type without GPU objects it passes the prepared asset through.
    //
    // A load (loadTexture, ...) runs the three on the calling thread. A request's prepare step (requestTexture, ...,
    // AssetLoader::prepare) looks up the entry on the main thread and gives the cache a job that runs the prepare on a
    // worker; the upload it hands back runs at the safe point, finding the entry again by ID (uploadEntry), since the
    // database may change meanwhile (addFile, a rescan).

    // The entry of 'id' for an upload step, which finds it again: it fails if the entry left the database since the
    // request.
    auto uploadEntry(AssetId id) const -> std::expected<assets::AssetEntry, std::string>
    {
        const auto* found = m_database.find(id);
        if (!found)
            return std::unexpected{ "it left the asset database while it loaded" };
        return *found;
    }

    // The main entry of the file 'id' if 'importer' imports it, or why it is none ('what' names the kind of file).
    auto fileEntry(AssetId id, std::string_view importer, std::string_view what) const -> std::expected<assets::AssetEntry, std::string>
    {
        const auto* found = m_database.find(id);
        if (!found)
            return std::unexpected{ "no asset has this ID" };
        if (!found->key.empty() || assets::importerFor(found->path) != importer)
            return std::unexpected{ std::format("'{}' is not {}", found->path, what) };
        return *found;
    }

    // A request of a part of a model file (a mesh, a material or an embedded texture) requests its model, whose request
    // reserves its parts' slots and whose upload fills them: the cache then returns the part's slot. Anything else (an
    // unknown ID, a part the model's sidecar does not list) loads at once.
    template<class T>
    auto requestPart(AssetId id) -> std::expected<AssetJob<T>, std::string>
    {
        const auto* entry = m_database.find(id);
        if (!entry || entry->key.empty())
            return AssetJob<T>{};
        if (const auto owner = m_database.find(entry->root, entry->path))
            (void)m_cache.request<assets::Model>(*owner);
        return AssetJob<T>{};
    }

    auto requestTexture(AssetId id) -> std::expected<AssetJob<assets::Texture>, std::string>
    {
        if (const auto* found = m_database.find(id); found && !found->key.empty())
            return requestPart<assets::Texture>(id);
        auto entry = fileEntry(id, "texture", "a texture file");
        if (!entry)
            return std::unexpected{ std::move(entry.error()) };
        return AssetJob<assets::Texture>{
            .run = [this, id, entry = *entry, path = m_database.absolutePath(*entry)]() -> std::expected<AssetUpload<assets::Texture>, std::string> {
                auto data = prepareTexture(entry, path);
                if (!data)
                    return std::unexpected{ std::move(data.error()) };
                return AssetUpload<assets::Texture>{
                    .upload = [this, id, data = std::make_shared<assets::TextureData>(std::move(*data))]() -> Loaded<assets::Texture> {
                        const auto found = uploadEntry(id);
                        if (!found)
                            return std::unexpected{ found.error() };
                        return uploadTexture(*found, *data);
                    },
                };
            },
        };
    }

    // A material file's request reads and converts the file in its job; its upload requests the textures the file names
    // and waits until they have published, so the material is never published with some of them missing. A part of a
    // model file requests its model (requestPart).
    auto requestMaterial(AssetId id) -> std::expected<AssetJob<assets::Material>, std::string>
    {
        const auto* found = m_database.find(id);
        if (!found || !isMaterialFile(*found))
            return requestPart<assets::Material>(id);
        return AssetJob<assets::Material>{
            .run = [this, id, entry = *found, path = m_database.absolutePath(*found), pbrTemplate = m_defaults.pbrTemplate]()
                -> std::expected<AssetUpload<assets::Material>, std::string> {
                auto prepared = prepareMaterialFile(entry, path, pbrTemplate);
                if (!prepared)
                    return std::unexpected{ std::move(prepared.error()) };
                auto material = std::make_shared<detail::PreparedMaterialFile>(std::move(*prepared));
                return AssetUpload<assets::Material>{
                    .request = [this, material] { return requestMaterialTextures(*material); },
                    .upload = [this, id, material]() -> Loaded<assets::Material> {
                        const auto found = uploadEntry(id);
                        if (!found)
                            return std::unexpected{ found.error() };
                        return uploadMaterialFile(*found, *material);
                    },
                };
            },
        };
    }

    // Requests the textures a prepared material file names: what its upload waits for.
    auto requestMaterialTextures(const detail::PreparedMaterialFile& material) -> std::vector<TypedAssetId>
    {
        std::vector<TypedAssetId> textures;
        for (const auto texture : material.textures())
        {
            (void)m_cache.request<assets::Texture>(texture);
            textures.push_back(TypedAssetId::of<assets::Texture>(texture));
        }
        return textures;
    }

    auto requestAudioClip(AssetId id) -> std::expected<AssetJob<assets::AudioClip>, std::string>
    {
        auto entry = fileEntry(id, "audio", "an audio file");
        if (!entry)
            return std::unexpected{ std::move(entry.error()) };
        return AssetJob<assets::AudioClip>{
            .run = [this, id, entry = *entry, path = m_database.absolutePath(*entry)]() -> std::expected<AssetUpload<assets::AudioClip>, std::string> {
                auto clip = prepareAudioClip(entry, path);
                if (!clip)
                    return std::unexpected{ std::move(clip.error()) };
                return AssetUpload<assets::AudioClip>{
                    .upload = [this, id, clip = std::move(*clip)]() -> Loaded<assets::AudioClip> {
                        if (const auto found = uploadEntry(id); !found)
                            return std::unexpected{ found.error() };
                        return uploadAudioClip(clip);
                    },
                };
            },
        };
    }

    auto requestEnvironment(AssetId id) -> std::expected<AssetJob<assets::Environment>, std::string>
    {
        auto entry = fileEntry(id, "environment", "an environment file");
        if (!entry)
            return std::unexpected{ std::move(entry.error()) };
        if (!m_bakeEnvironment)
            return std::unexpected{ "the asset library has no environment baker" };
        return AssetJob<assets::Environment>{
            .run = [this, id, entry = *entry, path = m_database.absolutePath(*entry)]() -> std::expected<AssetUpload<assets::Environment>, std::string> {
                auto equirect = prepareEnvironment(entry, path);
                if (!equirect)
                    return std::unexpected{ std::move(equirect.error()) };
                return AssetUpload<assets::Environment>{
                    .upload = [this, id, equirect = std::make_shared<assets::TextureData>(std::move(*equirect))]() -> Loaded<assets::Environment> {
                        const auto found = uploadEntry(id);
                        if (!found)
                            return std::unexpected{ found.error() };
                        return uploadEnvironment(*found, *equirect);
                    },
                };
            },
        };
    }

    auto requestCollisionMesh(AssetId id) -> std::expected<AssetJob<assets::CollisionMesh>, std::string>
    {
        auto source = collisionSource(id);
        if (!source)
            return std::unexpected{ std::move(source.error()) };
        return AssetJob<assets::CollisionMesh>{
            .run = [this, id, source = std::make_shared<CollisionSource>(std::move(*source))]() -> std::expected<AssetUpload<assets::CollisionMesh>, std::string> {
                auto collision = prepareCollisionMesh(source->part, source->owner, source->ownerPath, source->sidecar);
                if (!collision)
                    return std::unexpected{ std::move(collision.error()) };
                return AssetUpload<assets::CollisionMesh>{
                    .upload = [this, id, collision = std::move(*collision)]() -> Loaded<assets::CollisionMesh> {
                        if (const auto found = uploadEntry(id); !found)
                            return std::unexpected{ found.error() };
                        return uploadCollisionMesh(collision);
                    },
                };
            },
        };
    }

    // A model's request reserves the slots of the parts its sidecar names (the database's entries of its file), which
    // its upload fills; its external textures are requested once its import is done, and its upload waits for them.
    auto requestModel(AssetId id) -> std::expected<AssetJob<assets::Model>, std::string>
    {
        const auto* found = m_database.find(id);
        if (!found)
            return std::unexpected{ "no asset has this ID" };
        const auto entry = *found;
        if (!isModelFile(entry))
            return std::unexpected{ std::format("'{}' is not a model file", entry.path) };

        auto sidecar = std::make_shared<ModelSidecar>(readModelSidecar(entry));
        std::vector<TypedAssetId> parts;
        const auto reserve = [&]<class T>(AssetId part) {
            (void)m_cache.reserve<T>(part);
            parts.push_back(TypedAssetId::of<T>(part));
        };
        for (const auto& part : m_database.entries())
        {
            if (part.root != entry.root || part.path != entry.path || part.key.empty())
                continue;
            if (part.type == assets::Texture::assetType)
                reserve.template operator()<assets::Texture>(part.id);
            else if (part.type == assets::Material::assetType)
                reserve.template operator()<assets::Material>(part.id);
            else if (part.type == assets::StaticMesh::assetType)
                reserve.template operator()<assets::StaticMesh>(part.id);
        }
        return AssetJob<assets::Model>{
            .run = [this, id, entry, path = m_database.absolutePath(entry), sidecar]() -> std::expected<AssetUpload<assets::Model>, std::string> {
                auto prepared = prepareModel(entry, path, sidecar->sidecar);
                if (!prepared)
                    return std::unexpected{ std::move(prepared.error()) };
                auto model = std::make_shared<PreparedModelFile>(std::move(*prepared));
                return AssetUpload<assets::Model>{
                    .request = [this, id, model] { return requestExternalImages(id, model->model.model); },
                    .stage = [this, model] { return uploadModelPart(*model); },
                    .upload = [this, id, model, sidecar]() -> Loaded<assets::Model> {
                        const auto found = uploadEntry(id);
                        if (!found)
                            return std::unexpected{ found.error() };
                        return uploadModel(*found, *model, std::move(*sidecar));
                    },
                };
            },
            .fills = std::move(parts),
        };
    }

    // Resolves the external images of the model 'id' to their textures' IDs and requests them: what its upload waits for.
    auto requestExternalImages(AssetId id, assets::ModelData& model) -> std::vector<TypedAssetId>
    {
        const auto* found = m_database.find(id);
        if (!found)
            return {};             // Its upload fails
        const auto entry = *found; // A copy: a request may load a model, which moves the database's entries
        assets::resolveExternalImages(m_database, entry, model);
        std::vector<TypedAssetId> textures;
        for (const auto& image : model.images)
        {
            if (!image.texture.valid())
                continue;
            (void)m_cache.request<assets::Texture>(image.texture);
            textures.push_back(TypedAssetId::of<assets::Texture>(image.texture));
        }
        return textures;
    }

    auto loadTexture(AssetId id) -> Loaded<assets::Texture>
    {
        const auto* found = m_database.find(id);
        if (!found)
            return std::unexpected{ "no asset has this ID" };
        if (!found->key.empty())
            return loadPart<assets::Texture>(id, "texture");
        const auto entry = *found;
        if (assets::importerFor(entry.path) != "texture")
            return std::unexpected{ std::format("'{}' is not a texture file", entry.path) };

        auto data = prepareTexture(entry, m_database.absolutePath(entry));
        if (!data)
            return std::unexpected{ std::move(data.error()) };
        return uploadTexture(entry, *data);
    }

    // The pixels of the texture file 'entry' at 'path' with all its mips, from the import cache.
    auto prepareTexture(assets::AssetEntry entry, std::filesystem::path path) const -> Prepared<assets::TextureData>
    {
        auto loaded = m_importCache.loadTextureFile(path, { .name = entry.path, .srgb = assets::textureSrgb(entry.settings, true) });
        if (!loaded)
            return std::unexpected{ assets::describe(loaded.error()) };
        return std::move(loaded->texture);
    }

    auto uploadTexture(const assets::AssetEntry& entry, const assets::TextureData& data) -> Loaded<assets::Texture>
    {
        auto texture = assets::Texture::create(*m_device, data, entry.path);
        if (!texture)
            return std::unexpected{ assets::describe(texture.error()) };
        return std::move(*texture);
    }

    // A part of a model file: its slot, filled by loading the model. While a reload runs, only the parts its new load
    // filled are there.
    template<class T>
    auto loadPart(AssetId id, std::string_view what) -> Loaded<T>
    {
        const auto* found = m_database.find(id);
        if (!found)
            return std::unexpected{ "no asset has this ID" };
        const auto entry = *found; // Loading the model may move the database's entries
        if (entry.key.empty())
            return std::unexpected{ std::format("it is a file, not a {}", what) };
        loadOwner(entry);
        if (auto ref = m_cache.find<T>(id); ref && (!m_filledParts || m_filledParts->contains(id)))
            return ref->shared();
        return std::unexpected{ std::format("'{}' has no {} '{}'", entry.path, what, entry.key) };
    }

    auto loadMaterial(AssetId id) -> Loaded<assets::Material>
    {
        const auto* entry = m_database.find(id);
        if (entry && isMaterialFile(*entry))
            return loadMaterialFile(*entry); // A copy: its textures may load a model, which moves the database's entries
        return loadPart<assets::Material>(id, "material");
    }

    // The file's bytes come from the import cache unchanged and are decoded into memory on every load.
    auto loadAudioClip(AssetId id) -> Loaded<assets::AudioClip>
    {
        const auto entry = fileEntry(id, "audio", "an audio file");
        if (!entry)
            return std::unexpected{ entry.error() };

        auto clip = prepareAudioClip(*entry, m_database.absolutePath(*entry));
        if (!clip)
            return std::unexpected{ std::move(clip.error()) };
        return uploadAudioClip(std::move(*clip));
    }

    // The whole load of the audio file 'entry' at 'path': a clip has no GPU objects.
    auto prepareAudioClip(assets::AssetEntry entry, std::filesystem::path path) const -> Prepared<std::shared_ptr<assets::AudioClip>>
    {
        auto loaded = m_importCache.loadAudioFile(path);
        if (!loaded)
            return std::unexpected{ assets::describe(loaded.error()) };
        auto clip = audio::decodeClip(loaded->bytes, entry.path);
        if (!clip)
            return std::unexpected{ audio::describe(clip.error()) };
        return std::make_shared<assets::AudioClip>(std::move(*clip));
    }

    // A pass-through: prepareAudioClip made the clip.
    static auto uploadAudioClip(std::shared_ptr<assets::AudioClip> clip) -> Loaded<assets::AudioClip>
    {
        return clip;
    }

    // A mesh part's triangles, read from its model's import (the import cache's entry if there is one) and found by
    // the key its StaticMesh has: no device, and none of the model's GPU parts are made.
    auto loadCollisionMesh(AssetId id) -> Loaded<assets::CollisionMesh>
    {
        const auto source = collisionSource(id);
        if (!source)
            return std::unexpected{ source.error() };
        auto collision = prepareCollisionMesh(source->part, source->owner, source->ownerPath, source->sidecar);
        if (!collision)
            return std::unexpected{ std::move(collision.error()) };
        return uploadCollisionMesh(std::move(*collision));
    }

    // What prepareCollisionMesh reads: copies of the mesh part's entry, its model file's and its sidecar.
    struct CollisionSource
    {
        assets::AssetEntry part;
        assets::AssetEntry owner;
        std::filesystem::path ownerPath;
        assets::Sidecar sidecar;
    };

    auto collisionSource(AssetId id) const -> std::expected<CollisionSource, std::string>
    {
        const auto* found = m_database.find(id);
        if (!found)
            return std::unexpected{ "no asset has this ID" };
        const auto& part = *found;
        if (part.key.empty())
            return std::unexpected{ std::format("'{}' is a file, not a mesh part", part.path) };
        if (part.type != assets::StaticMesh::assetType)
            return std::unexpected{ std::format("'{}' / {} is a {} part, not a mesh part", part.path, part.key, part.type) };
        const auto ownerId = m_database.find(part.root, part.path);
        const auto* owner = ownerId ? m_database.find(*ownerId) : nullptr;
        if (!owner || !isModelFile(*owner))
            return std::unexpected{ std::format("'{}' is not a model file", part.path) };
        return CollisionSource{ .part = part, .owner = *owner, .ownerPath = m_database.absolutePath(*owner), .sidecar = readModelSidecar(*owner).sidecar };
    }

    // The whole load of the mesh part 'part' of the model file 'owner' at 'ownerPath', whose sidecar is 'sidecar': a
    // collision mesh has no GPU objects.
    auto prepareCollisionMesh(assets::AssetEntry part, assets::AssetEntry owner, std::filesystem::path ownerPath, const assets::Sidecar& sidecar) const
        -> Prepared<std::shared_ptr<assets::CollisionMesh>>
    {
        auto imported = m_importCache.loadModel(ownerPath, owner.settings, m_jobs);
        if (!imported)
            return std::unexpected{ assets::describe(imported.error()) };
        // The keys loadModel gives the parts, named by its sidecar's settings as it reads them
        assets::SubAssetKeys keys{ sidecar.settings.strictNames };
        auto imageKeys = assets::embeddedImageKeys(imported->model, keys);
        if (!imageKeys)
            return std::unexpected{ assets::describe(imageKeys.error()) };
        auto partKeys = detail::modelPartKeys(*imageKeys, detail::modelShape(imported->model), keys);
        if (!partKeys)
            return std::unexpected{ assets::describe(partKeys.error()) };
        for (std::size_t i = 0; i < partKeys->meshes.size(); ++i)
        {
            const auto primitive = std::ranges::find(partKeys->meshes[i], part.key);
            if (primitive == partKeys->meshes[i].end())
                continue;
            const auto& mesh = imported->model.meshes[i].primitives[static_cast<std::size_t>(primitive - partKeys->meshes[i].begin())].mesh;
            auto collision = std::make_shared<assets::CollisionMesh>();
            collision->positions.reserve(mesh.vertices.size());
            for (const auto& vertex : mesh.vertices)
                collision->positions.push_back(vertex.position);
            collision->indices = mesh.indices;
            return collision;
        }
        return std::unexpected{ std::format("'{}' has no mesh '{}'", part.path, part.key) };
    }

    // A pass-through: prepareCollisionMesh made the collision mesh.
    static auto uploadCollisionMesh(std::shared_ptr<assets::CollisionMesh> collision) -> Loaded<assets::CollisionMesh>
    {
        return collision;
    }

    auto loadEnvironment(AssetId id) -> Loaded<assets::Environment>
    {
        const auto entry = fileEntry(id, "environment", "an environment file");
        if (!entry)
            return std::unexpected{ entry.error() };
        if (!m_bakeEnvironment)
            return std::unexpected{ "the asset library has no environment baker" };

        auto equirect = prepareEnvironment(*entry, m_database.absolutePath(*entry));
        if (!equirect)
            return std::unexpected{ std::move(equirect.error()) };
        return uploadEnvironment(*entry, *equirect);
    }

    // The equirectangular map of the environment file 'entry' at 'path', from the import cache.
    auto prepareEnvironment(assets::AssetEntry entry, std::filesystem::path path) const -> Prepared<assets::TextureData>
    {
        auto equirect = m_importCache.loadTextureFile(path, { .name = entry.path, .environment = true });
        if (!equirect)
            return std::unexpected{ assets::describe(equirect.error()) };
        return std::move(equirect->texture);
    }

    // The cube and its maps are baked on the GPU each load.
    auto uploadEnvironment(const assets::AssetEntry& entry, const assets::TextureData& equirect) -> Loaded<assets::Environment>
    {
        auto texture = assets::Texture::create(*m_device, equirect, entry.path, { .addressMode = rhi::SamplerAddressMode::ClampToEdge });
        if (!texture)
            return std::unexpected{ assets::describe(texture.error()) };
        return m_bakeEnvironment(**texture);
    }

    // The sidecar of a model file, and why writing it back would lose something (empty if it would not).
    struct ModelSidecar
    {
        assets::Sidecar sidecar;
        std::string keepReason;
    };

    // A model file's import with the CPU work of its upload done, and what registerParts names its parts by.
    struct PreparedModelFile
    {
        assets::PreparedModel model;               // Moved into 'upload' once it begins
        assets::SubAssetKeys keys;                 // The keys so far: the embedded images' (imageKeys)
        std::vector<std::string> imageKeys;        // assets::embeddedImageKeys
        detail::ModelShape shape;                  // detail::modelShape of the import
        std::optional<assets::ModelUpload> upload; // Its GPU objects, part by part (modelUpload)
    };

    auto loadModel(AssetId id) -> Loaded<assets::Model>
    {
        const auto* found = m_database.find(id);
        if (!found)
            return std::unexpected{ "no asset has this ID" };
        const auto entry = *found; // Registering the parts moves the database's entries
        if (!isModelFile(entry))
            return std::unexpected{ std::format("'{}' is not a model file", entry.path) };

        // Read here, as registerParts writes it; prepareModel reads this copy
        auto sidecar = readModelSidecar(entry);
        auto prepared = prepareModel(entry, m_database.absolutePath(entry), sidecar.sidecar);
        if (!prepared)
            return std::unexpected{ std::move(prepared.error()) };
        // External images are textures of their own, loaded and shared by their own IDs
        assets::resolveExternalImages(m_database, entry, prepared->model.model);
        return uploadModel(entry, *prepared, std::move(sidecar));
    }

    // The import of the model file 'entry' at 'path' from the import cache, with the keys and settings of its embedded
    // images from its sidecar 'sidecar' and their pixels (assets::Loader::prepare).
    auto prepareModel(assets::AssetEntry entry, std::filesystem::path path, const assets::Sidecar& sidecar) const -> Prepared<PreparedModelFile>
    {
        auto imported = m_importCache.loadModel(path, entry.settings, m_jobs);
        if (!imported)
            return std::unexpected{ assets::describe(imported.error()) };
        // Embedded images are parts, with their settings in the model's sidecar
        assets::SubAssetKeys keys{ sidecar.settings.strictNames };
        auto imageKeys = assets::embeddedImageKeys(imported->model, keys);
        if (!imageKeys)
            return std::unexpected{ assets::describe(imageKeys.error()) };
        assets::applyEmbeddedImageSettings(sidecar, *imageKeys, imported->model);
        auto shape = detail::modelShape(imported->model);
        auto model = assets::Loader::prepare(std::move(imported->model), &m_importCache);
        if (!model)
            return std::unexpected{ assets::describe(model.error()) };
        return PreparedModelFile{ .model = std::move(*model), .keys = std::move(keys), .imageKeys = std::move(*imageKeys), .shape = std::move(shape) };
    }

    // The upload of a prepared model file's GPU objects, begun on first use: its external images are resolved
    // (assets::resolveExternalImages), and a request published their textures already.
    auto modelUpload(PreparedModelFile& prepared) -> assets::ModelUpload&
    {
        if (!prepared.upload)
        {
            const auto externalTexture = [this](const assets::ModelImage& image) {
                return image.texture.valid() ? m_cache.load<assets::Texture>(image.texture).shared() : nullptr;
            };
            prepared.upload.emplace(assets::Loader::Desc{ .device = *m_device, .defaults = m_defaults, .framesInFlight = m_framesInFlight, .externalTexture = externalTexture },
                std::move(prepared.model));
        }
        return *prepared.upload;
    }

    // Uploads the next part of a requested model (AssetUpload::stage), logging one larger than the upload budget.
    // @return Whether no part is left.
    auto uploadModelPart(PreparedModelFile& prepared) -> bool
    {
        auto& upload = modelUpload(prepared);
        if (upload.done())
            return true;
        const auto part = upload.nextPart();
        const auto before = m_device->queuedUploadBytes();
        upload.step();
        if (const auto bytes = m_device->queuedUploadBytes() - before; bytes > m_uploadBudget)
            log::info("The model part '{}' uploads {} bytes, more than the upload budget of {}: it goes whole, in one frame", part, bytes, m_uploadBudget);
        return upload.done();
    }

    // Uploads what is left of a prepared model file, whose sidecar is 'sidecar' (modelUpload), and registers its parts.
    auto uploadModel(const assets::AssetEntry& entry, PreparedModelFile& prepared, ModelSidecar sidecar) -> Loaded<assets::Model>
    {
        auto model = modelUpload(prepared).finish();
        if (!model)
            return std::unexpected{ assets::describe(model.error()) };

        auto shared = std::make_shared<assets::Model>(std::move(*model));
        if (auto registered = registerParts(entry, std::move(sidecar), prepared.keys, prepared.imageKeys, prepared.shape, *shared); !registered)
            return std::unexpected{ assets::describe(registered.error()) };
        return shared;
    }

    // A scene file, or a model file's scene, read against the types loadScene was given.
    auto loadSceneAsset(AssetId id) -> Loaded<serialize::Scene>
    {
        if (const auto* entry = m_database.find(id); entry && isModelFile(*entry))
            return loadModelScene(id, *m_types);
        auto scene = readSceneFile(id, *m_types);
        if (!scene)
            return std::unexpected{ describe(scene.error()) };
        return std::make_shared<serialize::Scene>(std::move(*scene));
    }

    // A model file whose model failed (logged by its loader) gives the engine cube's scene. A requested one's upload
    // loaded it already, since the types are known only while a scene is read (requestSceneAsset).
    auto sceneFallback(AssetId id) -> std::shared_ptr<serialize::Scene>
    {
        const auto model = m_cache.find<assets::Model>(id);
        if (!model || model->state() != AssetState::Failed || id == assets::engine::cube)
            return nullptr;
        if (const auto cube = m_cache.find<serialize::Scene>(assets::engine::cube); cube && *cube)
            return cube->shared();
        return m_types ? loadScene(assets::engine::cube, *m_types).shared() : nullptr;
    }

    // A model file's scene, requested: it is built from the model (loadModelScene) once the model has published, so
    // the caller waits for neither the model's import nor its upload. Its job does nothing; its upload's request step
    // requests the model, as a model's requests its external textures, so the scene's wait keeps the model's job
    // wanted, and a scene nothing wants any more is dropped before the model it waits for. A scene file, or a model
    // file whose model has published, loads at once: reading either is cheap.
    auto requestSceneAsset(AssetId id) -> std::expected<AssetJob<serialize::Scene>, std::string>
    {
        const auto* entry = m_database.find(id);
        if (!entry || !isModelFile(*entry))
            return AssetJob<serialize::Scene>{};
        if (const auto model = m_cache.find<assets::Model>(id); model && model->state() != AssetState::Pending)
            return AssetJob<serialize::Scene>{};
        return AssetJob<serialize::Scene>{
            .run = [this, id, types = m_types]() -> std::expected<AssetUpload<serialize::Scene>, std::string> {
                return AssetUpload<serialize::Scene>{
                    .request = [this, id] {
                        (void)m_cache.request<assets::Model>(id);
                        return std::vector{ TypedAssetId::of<assets::Model>(id) }; },
                    .upload = [this, id, types]() -> Loaded<serialize::Scene> {
                        const auto* outer = std::exchange(m_types, types);
                        auto scene = loadModelScene(id, *types);
                        const auto model = m_cache.find<assets::Model>(id);
                        if (!scene && model && model->state() == AssetState::Failed && id != assets::engine::cube)
                            (void)m_cache.load<serialize::Scene>(assets::engine::cube); // The fallback (sceneFallback) reads it
                        m_types = outer;
                        return scene;
                    },
                };
            },
        };
    }

    // Reads the scene file 'id', checked against 'types'.
    auto readSceneFile(AssetId id, const reflect::TypeRegistry& types) -> std::expected<serialize::Scene, AssetLibraryError>
    {
        const auto* entry = m_database.find(id);
        if (!entry)
            return makeError(AssetLibraryErrorCode::NotFound, std::format("no asset has the ID {}", id));
        if (entry->type != "Scene")
            return makeError(AssetLibraryErrorCode::WrongType, std::format("{} ('{}') is not a scene file", id, entry->path));
        auto text = readFile(m_database.absolutePath(*entry));
        if (!text)
            return makeError(AssetLibraryErrorCode::ReadFailed, std::format("cannot read '{}'", entry->path));
        auto scene = serialize::parseScene(*text, types);
        if (!scene)
            return makeError(AssetLibraryErrorCode::ReadFailed, scene.error(), std::format("cannot parse '{}'", entry->path));
        return std::move(*scene);
    }

    // The main asset of a .gltf, .glb or .obj file, which loads as a Model and as a Scene.
    static auto isModelFile(const assets::AssetEntry& entry) -> bool
    {
        return entry.key.empty() && assets::importerFor(entry.path) == "model";
    }

    // A .material file, whose main asset is a Material (not a material part of a model file).
    static auto isMaterialFile(const assets::AssetEntry& entry) -> bool
    {
        return entry.key.empty() && entry.type == assets::Material::assetType;
    }

    // The scene of the model file 'id' (see serialize::modelScene), with the local IDs of its entities from the
    // file's sidecar: new entities get new IDs, recorded there.
    auto loadModelScene(AssetId id, const reflect::TypeRegistry& types) -> Loaded<serialize::Scene>
    {
        const auto model = m_cache.load<assets::Model>(id); // Adds the model's parts to the database, which moves its entries
        if (model.state() == AssetState::Failed)
            return std::unexpected{ model.slot()->message };

        const auto entry = *m_database.find(id);
        auto [sidecar, keepReason] = readModelSidecar(entry);
        const auto known = sidecar.subAssets.size();
        auto scene = serialize::modelScene(*model, id.value, types, [&sidecar](const std::string& key) { return sidecar.subAssetId(key).value; }, sidecar.settings.strictNames);
        if (!scene)
            return std::unexpected{ std::format("'{}': {}", entry.path, serialize::describe(scene.error())) };
        saveModelSidecar(entry, sidecar, sidecar.subAssets.size() - known, keepReason);
        return std::make_shared<serialize::Scene>(std::move(*scene));
    }

    // A material file: the template's parameters with the file's values. A bad file, an unknown template or a
    // value the template's parameter cannot take fails the whole material (the checker fallback).
    auto loadMaterialFile(assets::AssetEntry entry) -> Loaded<assets::Material>
    {
        auto prepared = prepareMaterialFile(entry, m_database.absolutePath(entry), m_defaults.pbrTemplate);
        if (!prepared)
            return std::unexpected{ std::move(prepared.error()) };
        return uploadMaterialFile(entry, *prepared);
    }

    // The material file 'entry' at 'path', read and converted for its template, 'pbrTemplate' being the PBR template
    // (detail::prepareMaterialFile). It loads no texture and calls no device, so it can run on a worker.
    static auto prepareMaterialFile(assets::AssetEntry entry, std::filesystem::path path, std::shared_ptr<const assets::MaterialTemplate> pbrTemplate)
        -> Prepared<detail::PreparedMaterialFile>
    {
        auto text = readFile(path);
        if (!text)
            return std::unexpected{ std::format("cannot read '{}'", entry.path) };
        auto file = serialize::parseMaterial(*text);
        if (!file)
            return std::unexpected{ std::format("'{}' {}", entry.path, serialize::describe(file.error())) };
        auto prepared = detail::prepareMaterialFile(*file, std::move(pbrTemplate));
        if (!prepared)
            return std::unexpected{ std::format("'{}': {}", entry.path, prepared.error()) };
        return std::move(*prepared);
    }

    // Creates the material of a prepared material file. Its textures load by their IDs (the checker if one failed); a
    // request published them already.
    auto uploadMaterialFile(const assets::AssetEntry& entry, const detail::PreparedMaterialFile& prepared) -> Loaded<assets::Material>
    {
        auto material = assets::Material::create(*m_device, prepared.materialTemplate, m_framesInFlight);
        if (!material)
            return std::unexpected{ assets::describe(material.error()) };
        for (const auto& parameter : prepared.parameters)
        {
            auto value = core::match(
                parameter.value,
                [](const assets::MaterialValue& converted) { return converted; },
                [this](assets::AssetId texture) { return assets::MaterialValue{ m_cache.load<assets::Texture>(texture).shared() }; });
            if (auto set = (*material)->setParameter(parameter.key, std::move(value)); !set)
                return std::unexpected{ std::format("'{}': line {}: {}", entry.path, parameter.line, assets::describe(set.error())) };
        }
        (*material)->setAlphaMode(prepared.alphaMode);
        (*material)->setCullMode(prepared.cullMode);
        return std::move(*material);
    }

    // The template a material file names (detail::materialFileTemplate).
    auto fileTemplate(const serialize::MaterialFile& file) const -> std::expected<std::shared_ptr<const assets::MaterialTemplate>, std::string>
    {
        return detail::materialFileTemplate(file, m_defaults.pbrTemplate);
    }

    // A material file's value of the parameter 'value.key' (detail::materialFileValue). A texture loads by its ID (the
    // checker if it fails).
    auto convertParameter(const assets::MaterialTemplate& materialTemplate, const reflect::Node& value) -> std::expected<assets::MaterialValue, std::string>
    {
        return detail::materialFileValue(materialTemplate, value, [this](AssetId id) { return m_cache.load<assets::Texture>(id).shared(); });
    }

    // Loads the model file that 'part' belongs to, which fills the slots of all its parts.
    auto loadOwner(const assets::AssetEntry& part) -> void
    {
        if (const auto owner = m_database.find(part.root, part.path))
            m_cache.load<assets::Model>(*owner);
    }

    // Every missing material shares one fallback, like the other types share their engine content.
    auto fallbackMaterial() -> std::shared_ptr<assets::Material>
    {
        if (!m_fallbackMaterial)
        {
            if (auto material = m_defaults.createPbrMaterial(*m_device, m_framesInFlight))
            {
                m_fallbackMaterial = std::move(*material);
                if (const auto checker = m_cache.load<assets::Texture>(assets::engine::checker).shared())
                    (void)m_fallbackMaterial->setParameter(assets::pbr::albedoMap, checker);
            }
        }
        return m_fallbackMaterial;
    }

    // The default cube's mesh, or none if the engine content is missing it.
    auto cubeMesh() -> std::shared_ptr<assets::StaticMesh>
    {
        const auto cube = m_cache.load<assets::Model>(assets::engine::cube);
        if (!cube || cube->meshes.empty() || cube->meshes.front().primitives.empty())
            return nullptr;
        return cube->meshes.front().primitives.front().mesh.shared();
    }

    auto blackEnvironment() const -> std::shared_ptr<assets::Environment>
    {
        return std::make_shared<assets::Environment>(assets::Environment{
            .skybox = m_defaults.blackCube,
            .irradiance = m_defaults.blackCube,
            .prefiltered = m_defaults.blackCube,
        });
    }

    // Reads the sidecar registerParts adds new parts to. It is rewritten only when it is in the exact form
    // writeSidecar gives (line endings aside): comments, keys this version does not know and hand edits are
    // never lost, and an unreadable sidecar is never replaced by a fresh one.
    auto readModelSidecar(const assets::AssetEntry& entry) const -> ModelSidecar
    {
        ModelSidecar result{ .sidecar = { .id = entry.id, .importer = "model" }, .keepReason = {} };
        if (m_database.roots()[entry.root].readOnly)
            result.keepReason = "its folder is read-only";

        auto text = readFile(assets::sidecarPath(m_database.absolutePath(entry)));
        if (!text)
            return result;
        auto sidecar = assets::parseSidecar(*text);
        if (!sidecar)
        {
            result.keepReason = std::format("it does not parse: {}", assets::describe(sidecar.error()));
            return result;
        }
        std::erase(*text, '\r');
        if (result.keepReason.empty() && assets::writeSidecar(*sidecar) != *text)
            result.keepReason = "it differs from the written form (comments, unknown keys or hand edits) that rewriting would lose";
        result.sidecar = std::move(*sidecar);
        return result;
    }

    // Writes back the sidecar of a model file that got 'added' new IDs (of parts or entities), unless 'keepReason'
    // says why it must stay as it is. The database then reads it again, so a rescan does not take the library's own
    // write for a change of the source (which moves the database's entries: 'entry' must not be one of them).
    auto saveModelSidecar(const assets::AssetEntry& entry, const assets::Sidecar& sidecar, std::size_t added, const std::string& keepReason) -> void
    {
        if (added == 0)
            return;
        const auto path = assets::sidecarPath(m_database.absolutePath(entry));
        if (!keepReason.empty())
        {
            log::warn("'{}' lacks {} ID(s) and is not rewritten ({}); they are new every run", path.generic_string(), added, keepReason);
            return;
        }
        {
            std::ofstream out{ path, std::ios::binary };
            if (!out)
            {
                log::warn("Cannot write the sidecar '{}'; the parts and entities of this model get new IDs next run", path.generic_string());
                return;
            }
            out << assets::writeSidecar(sidecar);
        }
        if (auto read = m_database.addFile(entry.root, entry.path); !read)
            log::warn("The asset database does not take the rewritten sidecar '{}': {}", path.generic_string(), assets::describe(read.error()));
    }

    // Gives the parts of a freshly loaded model their IDs from the file's sidecar (new parts get new IDs,
    // recorded in it), fills their slots, and points the model's primitives at those slots. 'keys' already has
    // the embedded images' keys, 'imageKeys' (see assets::embeddedImageKeys); 'shape' is the import's
    // (detail::modelShape), which the parts' keys depend on.
    auto registerParts(const assets::AssetEntry& entry, ModelSidecar modelSidecar, assets::SubAssetKeys& keys,
        std::span<const std::string> imageKeys, const detail::ModelShape& shape, assets::Model& model) -> std::expected<void, assets::Error>
    {
        auto& [sidecar, keepReason] = modelSidecar;
        const auto known = sidecar.subAssets.size();

        std::unordered_map<const assets::Material*, AssetRef<assets::Material>> materialRefs;
        for (const auto& material : model.materials)
            materialRefs.emplace(material.material.get(), AssetRef<assets::Material>{});
        auto partKeys = detail::modelPartKeys(imageKeys, shape, keys);
        if (!partKeys)
            return std::unexpected{ std::move(partKeys.error()) };

        std::vector<std::pair<std::string, AssetId>> parts;
        const auto addPart = [&](const std::string& key) {
            const auto id = sidecar.subAssetId(key);
            parts.emplace_back(key, id);
            return id;
        };
        std::vector<AssetId> textureIds, materialIds;
        for (const auto& key : partKeys->textures)
            textureIds.push_back(addPart(key));
        for (const auto& key : partKeys->materials)
            materialIds.push_back(addPart(key));
        std::vector<std::vector<AssetId>> meshIds;
        for (const auto& primitives : partKeys->meshes)
        {
            auto& ids = meshIds.emplace_back();
            for (const auto& key : primitives)
                ids.push_back(addPart(key));
        }
        // Of the load's default material, if a primitive has no material of the file
        const AssetId defaultMaterialId = partKeys->defaultMaterial ? addPart(*partKeys->defaultMaterial) : AssetId{};

        saveModelSidecar(entry, sidecar, sidecar.subAssets.size() - known, keepReason);
        if (auto added = m_database.addSubAssets(entry.root, entry.path, parts); !added)
            return std::unexpected{ std::move(added.error()) };

        // While a reload runs, it learns which parts the new load has
        if (m_filledParts)
        {
            for (const auto& [key, id] : parts)
                m_filledParts->insert(id);
        }
        for (std::size_t i = 0; i < model.textures.size(); ++i)
            m_cache.fill<assets::Texture>(textureIds[i], model.textures[i].texture);
        for (std::size_t i = 0; i < model.materials.size(); ++i)
            materialRefs[model.materials[i].material.get()] = m_cache.fill<assets::Material>(materialIds[i], model.materials[i].material);

        for (std::size_t i = 0; i < model.meshes.size(); ++i)
        {
            for (std::size_t j = 0; j < model.meshes[i].primitives.size(); ++j)
            {
                auto& primitive = model.meshes[i].primitives[j];
                primitive.mesh = m_cache.fill<assets::StaticMesh>(meshIds[i][j], primitive.mesh.shared());

                // Primitives without a material share the load's one default material (see Loader).
                auto [it, inserted] = materialRefs.try_emplace(primitive.material.get());
                if (inserted)
                    it->second = m_cache.fill<assets::Material>(defaultMaterialId, primitive.material.shared());
                primitive.material = it->second;
            }
        }
        return {};
    }

    rhi::Device* m_device; // Null for a library without a device
    std::uint32_t m_framesInFlight;
    assets::DefaultAssets m_defaults;
    EnvironmentBaker m_bakeEnvironment; // Empty for a library without a device, or without a baker
    assets::AssetDatabase m_database;
    assets::ImportCache m_importCache;
    core::JobSystem* m_jobs;      // Imports a model's parts in parallel and runs the requests' jobs; null on the calling thread
    std::uint64_t m_uploadBudget; // Desc::uploadBudget
    // A rescan's walk (beginRescan): its job and the result the job writes, which finishRescan reads once it is done
    using WalkResult = std::expected<assets::AssetDatabase::Walk, assets::Error>;
    struct PendingWalk
    {
        core::JobHandle job;
        std::shared_ptr<std::optional<WalkResult>> result;
    };
    std::optional<PendingWalk> m_walk;
    AssetRef<assets::Environment> m_defaultEnvironment;
    std::shared_ptr<assets::Material> m_fallbackMaterial;
    const reflect::TypeRegistry* m_types{ nullptr };       // While loadScene runs: the types its scenes are read against
    std::unordered_set<AssetId>* m_filledParts{ nullptr }; // While reload reloads a model file: the parts its load filled
    AssetCache m_cache;                                    // Last, so it goes first: it waits for its jobs, which read the import cache
};

auto describe(const AssetLibraryError& error) -> std::string
{
    std::string text{ errorCodeName(error.code) };
    if (!error.message.empty())
        text += std::format(": {}", error.message);
    if (error.assets)
        text += std::format(" (caused by {})", assets::describe(*error.assets));
    else if (error.serialize)
        text += std::format(" (caused by {})", serialize::describe(*error.serialize));
    return text;
}

auto AssetLibrary::Sources::standard() -> Sources
{
    return {
        .project = paths::project(),
        .engineContent = paths::content(),
        .indexFile = paths::cache() / "index",
        .importCache = paths::cache() / "imported",
    };
}

AssetLibrary::AssetLibrary(std::unique_ptr<Impl> impl) :
    m_impl{ std::move(impl) },
    m_cache{ &m_impl->cache() },
    m_defaults{ &m_impl->defaults() },
    m_database{ &m_impl->database() },
    m_importCache{ &m_impl->importCache() }
{
}

AssetLibrary::AssetLibrary(AssetLibrary&&) noexcept = default;
auto AssetLibrary::operator=(AssetLibrary&&) noexcept -> AssetLibrary& = default;
AssetLibrary::~AssetLibrary() = default;

auto loadEngineTemplates(const std::filesystem::path& engineContent, const std::filesystem::path& shaders)
    -> std::expected<assets::EngineTemplates, AssetLibraryError>
{
    const auto load = [&](std::string_view name) -> std::expected<assets::TemplateSource, AssetLibraryError> {
        const auto templatePath = engineContent / std::format("{}.template", name);
        auto text = readFile(templatePath);
        if (!text)
            return makeError(AssetLibraryErrorCode::ReadFailed, std::format("cannot read '{}'", templatePath.string()));
        auto file = serialize::parseTemplate(*text);
        if (!file)
            return makeError(AssetLibraryErrorCode::ReadFailed, file.error(), std::format("cannot parse '{}'", templatePath.string()));

        const auto layoutPath = shaders / "surfaces" / std::format("{}.layout.json", file->desc.surface);
        auto layout = readFile(layoutPath);
        if (!layout)
            return makeError(AssetLibraryErrorCode::ReadFailed, std::format("'{}': cannot read '{}', the layout of its surface shader", templatePath.string(), layoutPath.string()));
        auto block = serialize::parseSurfaceLayout(*layout);
        if (!block)
            return makeError(AssetLibraryErrorCode::ReadFailed, block.error(), std::format("cannot parse '{}'", layoutPath.string()));
        return assets::TemplateSource{ .name = templatePath.filename().string(), .desc = std::move(file->desc), .block = std::move(*block) };
    };

    auto pbr = load("pbr");
    if (!pbr)
        return std::unexpected{ std::move(pbr.error()) };
    auto unlit = load("unlit");
    if (!unlit)
        return std::unexpected{ std::move(unlit.error()) };
    return assets::EngineTemplates{ .pbr = std::move(*pbr), .unlit = std::move(*unlit) };
}

namespace
{
auto scanSources(const AssetLibrary::Sources& sources) -> std::expected<assets::AssetDatabase, AssetLibraryError>
{
    auto database = assets::AssetDatabase::scan({
        .roots = { { paths::projectContent(sources.project) }, { sources.engineContent, true } },
        .indexFile = sources.indexFile,
        .createSidecars = true,
    });
    if (!database)
        return makeError(AssetLibraryErrorCode::ReadFailed, database.error(), "failed to scan the assets");
    return std::move(*database);
}

// Entries unused for long, or past the size limit, are deleted once per start.
auto openImportCache(const AssetLibrary::Sources& sources) -> assets::ImportCache
{
    assets::ImportCache importCache{ sources.importCache };
    (void)importCache.evict();
    return importCache;
}
}

auto AssetLibrary::create(const Desc& desc) -> std::expected<AssetLibrary, AssetLibraryError>
{
    auto database = scanSources(desc.sources);
    if (!database)
        return std::unexpected{ std::move(database.error()) };

    auto templates = loadEngineTemplates(desc.sources.engineContent, paths::shaders());
    if (!templates)
    {
        templates.error().message = std::format("failed to load the material templates: {}", templates.error().message);
        return std::unexpected{ std::move(templates.error()) };
    }
    auto defaults = assets::DefaultAssets::create(desc.device, desc.framesInFlight, *templates);
    if (!defaults)
        return makeError(AssetLibraryErrorCode::CreateFailed, defaults.error(), "failed to create the default assets");

    auto impl = std::make_unique<Impl>(&desc.device, desc.framesInFlight, std::move(*defaults), desc.bakeEnvironment, std::move(*database),
        openImportCache(desc.sources), desc.jobs, desc.uploadBudget);
    if (auto registered = impl->registerLoaders(); !registered)
        return std::unexpected{ std::move(registered.error()) };
    (void)impl->defaultEnvironment();
    return AssetLibrary{ std::move(impl) };
}

auto AssetLibrary::create(const Sources& sources, core::JobSystem* jobs) -> std::expected<AssetLibrary, AssetLibraryError>
{
    auto database = scanSources(sources);
    if (!database)
        return std::unexpected{ std::move(database.error()) };
    auto impl = std::make_unique<Impl>(nullptr, 0, assets::DefaultAssets{}, EnvironmentBaker{}, std::move(*database), openImportCache(sources), jobs, 0);
    if (auto registered = impl->registerLoaders(); !registered)
        return std::unexpected{ std::move(registered.error()) };
    (void)impl->defaultEnvironment();
    return AssetLibrary{ std::move(impl) };
}

auto AssetLibrary::rescan() -> std::expected<assets::SourceChanges, AssetLibraryError>
{
    auto scanned = m_impl->rescan();
    if (!scanned)
        return makeError(AssetLibraryErrorCode::ReadFailed, scanned.error(), "failed to rescan the assets");
    return std::move(*scanned);
}

auto AssetLibrary::beginRescan() -> void
{
    m_impl->beginRescan();
}

auto AssetLibrary::rescanPending() const -> bool
{
    return m_impl->rescanPending();
}

auto AssetLibrary::finishRescan() -> std::optional<std::expected<assets::SourceChanges, AssetLibraryError>>
{
    auto finished = m_impl->finishRescan();
    if (!finished)
        return std::nullopt;
    if (!*finished)
        return makeError(AssetLibraryErrorCode::ReadFailed, finished->error(), "failed to rescan the assets");
    return std::move(**finished);
}

auto AssetLibrary::reload(const assets::SourceChanges& changes) -> ReloadResult
{
    return m_impl->reload(changes);
}

auto AssetLibrary::update() -> void
{
    m_impl->update();
}

auto AssetLibrary::takeReadied() -> ReloadResult
{
    ReloadResult result;
    for (const auto& readied : m_cache->takeReadied())
    {
        if (!std::ranges::contains(result.reloaded, readied.id))
            result.reloaded.push_back(readied.id);
        result.resync = result.resync || readied.assetType == assets::StaticMesh::assetType || readied.assetType == assets::Material::assetType;
    }
    return result;
}

auto AssetLibrary::find(std::string_view path, std::string_view key) const -> std::optional<AssetId>
{
    return m_database->find(0, path, key);
}

auto AssetLibrary::addFile(std::string_view view) -> std::expected<AssetId, AssetLibraryError>
{
    // A copy: 'view' may name an entry's path, which adding the file moves
    const std::string path{ view };
    auto& database = m_impl->database();
    if (auto added = database.addFile(0, path); !added)
        return makeError(AssetLibraryErrorCode::ReadFailed, added.error(), std::format("cannot add '{}'", path));
    const auto found = database.find(0, path);
    if (!found)
        return makeError(AssetLibraryErrorCode::NotFound, std::format("'{}' holds no asset", path));
    return *found;
}

auto AssetLibrary::id(std::string_view path, std::string_view key) const -> std::expected<AssetId, AssetLibraryError>
{
    const auto found = find(path, key);
    if (!found)
        return makeError(AssetLibraryErrorCode::NotFound, std::format("no asset '{}'{}{} in the project", path, key.empty() ? "" : " / ", key));
    return *found;
}

auto AssetLibrary::instantiateScene(world::World& world, const reflect::TypeRegistry& types, AssetId scene)
    -> std::expected<void, AssetLibraryError>
{
    auto read = m_impl->readScene(scene, types);
    if (!read)
        return std::unexpected{ std::move(read.error()) };
    const auto resolve = [this, &types](const reflect::TypeInfo& type, void* component) { m_impl->resolve(type, component, types); };
    if (auto created = serialize::instantiate(world.registry(), types, *read, resolve); !created)
        return makeError(AssetLibraryErrorCode::InstantiateFailed, created.error(), std::format("cannot instantiate scene {}", scene));
    return {};
}

void AssetLibrary::resolve(const reflect::TypeInfo& type, void* component, const reflect::TypeRegistry& types)
{
    m_impl->resolve(type, component, types);
}

auto AssetLibrary::instantiateScene(world::World& world, const reflect::TypeRegistry& types, AssetId scene, world::Entity parent,
    std::uint64_t holderId) -> std::expected<world::Entity, AssetLibraryError>
{
    // A model file's scene may come back pending: the holder then gets its entities once it has published
    const auto loaded = m_impl->requestScene(scene, types);
    if (!loaded && loaded.state() != AssetState::Pending)
        return makeError(AssetLibraryErrorCode::InstantiateFailed, std::format("cannot instantiate scene {}: {}", scene, loaded.slot()->message));
    const auto resolve = [this, &types](const reflect::TypeInfo& type, void* component) { m_impl->resolve(type, component, types); };
    auto holder = serialize::instantiate(world.registry(), types, loaded, parent, resolve, holderId);
    if (!holder)
        return makeError(AssetLibraryErrorCode::InstantiateFailed, holder.error(), std::format("cannot instantiate scene {}", scene));
    if (const auto* entry = m_database->find(scene))
        world.registry().get<Name>(*holder).name = std::filesystem::path{ entry->path }.stem().string();
    return *holder;
}

auto AssetLibrary::createMaterial(std::shared_ptr<const assets::MaterialTemplate> materialTemplate) -> std::expected<AssetRef<assets::Material>, AssetLibraryError>
{
    return m_impl->createMaterial(std::move(materialTemplate));
}

auto AssetLibrary::applyMaterialFile(assets::AssetId material, const serialize::MaterialFile& file) -> std::expected<void, AssetLibraryError>
{
    return m_impl->applyMaterialFile(material, file);
}

auto AssetLibrary::copyMaterial(const AssetRef<assets::Material>& material) -> std::expected<AssetRef<assets::Material>, AssetLibraryError>
{
    return m_impl->copyMaterial(material);
}

auto AssetLibrary::defaultEnvironment() -> AssetRef<assets::Environment>
{
    return m_impl->defaultEnvironment();
}

auto AssetLibrary::collect() -> std::size_t
{
    return m_impl->collect();
}

auto AssetLibrary::loadTexture(AssetId id) -> AssetRef<assets::Texture>
{
    return load<assets::Texture>(id);
}

auto AssetLibrary::loadMesh(AssetId id) -> AssetRef<assets::StaticMesh>
{
    return load<assets::StaticMesh>(id);
}

auto AssetLibrary::loadMaterial(AssetId id) -> AssetRef<assets::Material>
{
    return load<assets::Material>(id);
}

auto AssetLibrary::loadEnvironment(AssetId id) -> AssetRef<assets::Environment>
{
    return load<assets::Environment>(id);
}

auto AssetLibrary::loadModel(AssetId id) -> AssetRef<assets::Model>
{
    return load<assets::Model>(id);
}

auto AssetLibrary::loadAudioClip(AssetId id) -> AssetRef<assets::AudioClip>
{
    return load<assets::AudioClip>(id);
}
}
