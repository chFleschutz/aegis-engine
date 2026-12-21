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
// A scene as a shared asset. Not std::make_shared: with libstdc++, Clang emits its instantiation for the
// module-attached serialize::Scene twice in this unit ("definition with same mangled name").
auto sharedScene(serialize::Scene scene) -> std::shared_ptr<serialize::Scene>
{
    return std::shared_ptr<serialize::Scene>{ new serialize::Scene{ std::move(scene) } };
}
}

class AssetLibrary::Impl
{
    // The GPU types' loaders build on the bookkeeping below
    friend class AssetLoaderContext;

public:
    // What a loader's prepare step returns: the CPU data its upload step takes, or why it failed.
    template<class T>
    using Prepared = std::expected<T, std::string>;

    // With 'jobs', requests load in the background, at most 'loadsInFlight' at once
    Impl(std::unique_ptr<assets::AssetStore> store, core::JobSystem* jobs, std::uint32_t loadsInFlight) :
        m_store{ std::move(store) },
        m_project{ dynamic_cast<assets::ProjectStore*>(m_store.get()) },
        m_jobs{ jobs },
        m_cache{ jobs, loadsInFlight }
    {
        // A texture's descriptor is rewritten in place, and no frame may still draw what a reload swaps out
        m_cache.setBeforeReload([this] {
            if (m_gpu.beforeReload)
                m_gpu.beforeReload();
        });
    }

    // The loaders keep 'this'
    Impl(const Impl&) = delete;
    auto operator=(const Impl&) -> Impl& = delete;

    [[nodiscard]] auto templates() const -> const MaterialTemplates& { return m_gpu.templates; }
    [[nodiscard]] auto jobs() const -> core::JobSystem* { return m_jobs; }
    auto install(AssetLoaderContext::Gpu gpu) -> void { m_gpu = std::move(gpu); }
    [[nodiscard]] auto store() const -> const assets::AssetStore& { return *m_store; }
    [[nodiscard]] auto projectStore() const -> assets::ProjectStore* { return m_project; }

    auto beginRescan() -> void
    {
        if (m_walk || !m_project)
            return;
        // The job has its own copy of the roots and writes only its result: it may outlive the library
        auto result = std::make_shared<std::optional<WalkResult>>();
        auto job = core::submit(m_jobs, [desc = m_project->database().walkDesc(), result] { *result = assets::AssetDatabase::walk(desc); });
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
        auto applied = m_project->database().apply(std::move(*walked));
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
        if (!m_project)
            return result; // Only the development store's sources change
        // What published before this call (a load that finished a reload) is takeReloaded's
        takeCacheReloads(m_reloaded);
        // A changed file that is no asset (a glTF's buffer) reloads the loaded models whose import read it, as changed
        const auto dependents = loadedModelsReading(changes.files);
        // Nothing loaded is affected by a new file, a moved one or a saved scene
        if (dependents.empty() && !affectsLoaded(changes))
            return result;
        for (const auto* files : { &changes.changed, &changes.added, &changes.removed, &dependents })
        {
            for (const auto& file : *files)
            {
                // A model whose source and buffer both changed reloads once
                if (files == &dependents && std::ranges::contains(changes.changed, file))
                    continue;
                reloadFile(file);
            }
        }
        // The IDs that left the database (a removed material file's, say): their loads now fail, giving the fallback at
        // once, and a reload of them in flight publishes nothing
        for (const auto id : changes.gone)
            (void)m_cache.reload(id, true);
        takeCacheReloads(result);
        return result;
    }
    [[nodiscard]] auto cache() -> AssetCache& { return m_cache; }

    // Publishes the finished requests while the uploads this call queued stay under the GPU assets' budget, if any.
    auto update() -> void
    {
        (void)m_cache.update(m_gpu.beginUpdate ? m_gpu.beginUpdate() : std::function<bool()>{});
        takeCacheReloads(m_reloaded);
    }

    // Publishes every request and reload, and the reloads of the parts that a model's published reload starts.
    auto waitForAssets() -> void
    {
        do
        {
            m_cache.waitForAll();
            takeCacheReloads(m_reloaded);
        } while (m_cache.jobsInFlight() != 0);
    }

    auto takeReloaded() -> ReloadResult { return std::exchange(m_reloaded, {}); }

    // Registers the asset loaders of the engine's asset types that need no device; the GPU types come from
    // registerGpuAssets.
    [[nodiscard]] auto registerLoaders() -> std::expected<void, AssetLibraryError>
    {
        // Until then a field of a GPU type resolves to a failed slot, as its load fails
        m_cache.declare<assets::Texture>();
        m_cache.declare<assets::StaticMesh>();
        m_cache.declare<assets::Environment>();
        m_cache.declare<assets::Model>();
        const auto registered = std::array{
            m_cache.registerLoader<assets::Material>({
                .prepare = [this](AssetId id) { return requestMaterial(id); },
                .fallback = [this](AssetId) { return fallbackMaterial(); },
            }),
            m_cache.registerLoader<assets::AudioClip>(audioClipLoader()), // A missing clip is silent
            m_cache.registerLoader<assets::CollisionMesh>(collisionMeshLoader()),
            m_cache.registerLoader<assets::Skeleton>(skeletonLoader()),
            m_cache.registerLoader<assets::AnimationClip>(animationClipLoader()),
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
        const auto* entry = m_store->find(id);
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
        if (!materialTemplate)
            materialTemplate = m_gpu.templates.pbr;
        if (!materialTemplate)
            return makeError(AssetLibraryErrorCode::CreateFailed, "cannot create a material: no template, and the asset library has no default one (no GPU assets)");
        return m_cache.fill<assets::Material>(AssetId::generate(), assets::Material::create(std::move(materialTemplate)));
    }

    auto copyMaterial(const AssetRef<assets::Material>& source) -> std::expected<AssetRef<assets::Material>, AssetLibraryError>
    {
        if (!source)
            return createMaterial(nullptr);
        return m_cache.fill<assets::Material>(AssetId::generate(), source->copy());
    }

    // Made with the library (create), so its slot is there before any scene loads; the library holds it, so a collect
    // never takes it. It holds none until registerGpuAssets fills it with the black environment.
    auto defaultEnvironment() -> AssetRef<assets::Environment>
    {
        if (!m_defaultEnvironment.slot())
            m_defaultEnvironment = m_cache.fill<assets::Environment>(AssetId::generate(), nullptr);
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
        const auto* found = m_store->find(id);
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

    auto setSkeletonSockets(AssetId id, std::vector<assets::Socket> sockets) -> std::expected<void, AssetLibraryError>
    {
        const auto* entry = m_store->find(id);
        if (!entry)
            return makeError(AssetLibraryErrorCode::NotFound, std::format("no asset has the ID {}", id));
        if (entry->type != assets::Skeleton::assetType || entry->key.empty())
            return makeError(AssetLibraryErrorCode::WrongType, std::format("'{}' / {} is not a skeleton", entry->path, entry->key));
        const auto where = std::format("'{}' / {}", entry->path, entry->key);
        for (auto socket = sockets.begin(); socket != sockets.end(); ++socket)
        {
            if (socket->name.empty())
                return makeError(AssetLibraryErrorCode::InvalidValue, std::format("{}: a socket has no name", where));
            if (std::ranges::contains(sockets.begin(), socket, socket->name, &assets::Socket::name))
                return makeError(AssetLibraryErrorCode::InvalidValue, std::format("{}: two sockets are called '{}'", where, socket->name));
        }

        auto skeleton = m_cache.load<assets::Skeleton>(id);
        if (skeleton.state() != AssetState::Ready)
            return makeError(AssetLibraryErrorCode::ReadFailed, std::format("{} did not load: {}", where, skeleton.slot()->message));
        // In place: the Poses that hold it keep it, and attachments look sockets up by name on every update
        skeleton.shared()->sockets = std::move(sockets);
        return {};
    }

    auto modelSidecar(AssetId id) const -> std::expected<ModelSidecar, AssetLibraryError>
    {
        const auto* entry = m_store->find(id);
        if (!entry)
            return makeError(AssetLibraryErrorCode::NotFound, std::format("no asset has the ID {}", id));
        if (!isModelFile(*entry))
            return makeError(AssetLibraryErrorCode::WrongType, std::format("'{}' is not a model file", entry->path));
        return readModelSidecar(*entry);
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
        return { .prepare = [this](AssetId id) { return requestAudioClip(id); } };
    }
    auto collisionMeshLoader() -> AssetLoader<assets::CollisionMesh>
    {
        return modelPartLoader<assets::CollisionMesh>(assets::AssetTypeName<assets::StaticMesh>::value, "a mesh part",
            [this](const ModelPartSource& source) { return prepareCollisionMesh(source); });
    }
    auto skeletonLoader() -> AssetLoader<assets::Skeleton>
    {
        return modelPartLoader<assets::Skeleton>(assets::Skeleton::assetType, "a skeleton", [this](const ModelPartSource& source) { return prepareSkeleton(source); });
    }
    auto animationClipLoader() -> AssetLoader<assets::AnimationClip>
    {
        return modelPartLoader<assets::AnimationClip>(assets::AnimationClip::assetType, "an animation clip",
            [this](const ModelPartSource& source) { return prepareAnimationClip(source); });
    }

    // The loader of T, a part of a model file whose parts of 'type' it loads from ('what' names one in messages, with
    // its article), made by 'prepare' from the model's import (the import cache's entry if there is one): no device,
    // and none of the model's GPU parts are made. A load or a request prepares it in a job.
    template<class T, class Prepare>
    auto modelPartLoader(std::string_view type, std::string_view what, Prepare prepare) -> AssetLoader<T>
    {
        return {
            .prepare = [this, type, what, prepare](AssetId id) -> std::expected<AssetJob<T>, std::string> {
                auto source = modelPartSource(id, type, what);
                if (!source)
                    return std::unexpected{ std::move(source.error()) };
                return AssetJob<T>{
                    .run = [this, id, prepare, source = std::make_shared<ModelPartSource>(std::move(*source))]() -> std::expected<AssetUpload<T>, std::string> {
                        auto part = prepare(*source);
                        if (!part)
                            return std::unexpected{ std::move(part.error()) };
                        return AssetUpload<T>{
                            // A pass-through: 'prepare' made the part
                            .upload = [this, id, part = std::move(*part)]() -> Loaded<T> {
                                if (const auto found = uploadEntry(id); !found)
                                    return std::unexpected{ found.error() };
                                return part;
                            },
                        };
                    },
                };
            },
        };
    }

    // The model files with a loaded asset whose import read one of 'files' (assets::SourceChanges::files), found through
    // the development store's import cache's manifests. A model without a manifest (its import failed) maps to none.
    auto loadedModelsReading(std::span<const assets::SourceFile> files) const -> std::vector<assets::SourceFile>
    {
        if (files.empty() || !m_project)
            return {};
        std::vector<assets::ModelDependencies> models;
        for (const auto& entry : m_store->entries())
        {
            if (!entry.key.empty() || entry.type != serialize::Scene::assetType || assets::isNativeFile(entry.path) || !m_cache.loaded(entry.id))
                continue;
            if (auto dependencies = m_project->dependencies(entry); dependencies && !dependencies->empty())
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
        return std::ranges::any_of(m_store->entries(), [&](const assets::AssetEntry& entry) {
            return files.contains({ entry.root, entry.path }) && m_cache.loaded(entry.id);
        });
    }

    // Starts the reload of the loaded assets of one source file (AssetCache::requestReload): its main asset, and for a
    // model file its loaded parts, which its model's reload fills once it publishes (reloadParts). A model file whose
    // model was collected while parts of it are loaded requests its model, whose upload fills them.
    auto reloadFile(const assets::SourceFile& file) -> void
    {
        const auto main = m_store->find(file.root, file.path);
        if (!main)
            return; // A removed native file or sidecar: its IDs are in SourceChanges::gone
        std::vector<AssetId> parts;
        for (const auto& entry : m_store->entries())
        {
            if (entry.root == file.root && entry.path == file.path && !entry.key.empty())
                parts.push_back(entry.id);
        }
        if (parts.empty())
        {
            (void)m_cache.requestReload(*main, true);
            return;
        }

        // Copied: a reload at once may load a model, which moves the database's entries
        const auto id = *main;
        auto& reload = m_modelReloads[id];
        reload.parts = std::move(parts);
        reload.requested = {}; // A reload of the model replaces its request
        const auto started = m_cache.requestReload(id, true);
        const auto model = assets::AssetTypeName<assets::Model>::value;
        if (std::ranges::contains(started.reloaded, model) || std::ranges::contains(started.requested, model))
            return;
        // A model whose slot was collected while its parts stay loaded is requested again: its upload fills the parts
        // with new objects (the old ones are freed deferred, so it needs no idle) and the rest fall back (reloadParts).
        // Without the GPU assets no part is filled by a model: each reloads on its own (reloadParts)
        const auto& left = m_modelReloads.at(id);
        if (m_cache.hasLoader<assets::Model>() && std::ranges::any_of(left.parts, [this](AssetId part) { return m_cache.loaded(part); }))
            m_modelReloads.at(id).requested = m_cache.request<assets::Model>(id);
        else if (m_cache.hasLoader<assets::Model>())
            m_modelReloads.erase(id);
        else
            reloadParts(id, m_reloaded);
    }

    // Takes the reloads that published since the last call (AssetCache::takeReloaded) into 'result', and once a model's
    // reload (or the request reloadFile made) has published, reloads its parts (reloadParts), until none is left.
    auto takeCacheReloads(ReloadResult& result) -> void
    {
        for (;;)
        {
            const auto reloaded = m_cache.takeReloaded();
            std::vector<AssetId> requested; // The models requested for their parts that published
            for (const auto& [id, reload] : m_modelReloads)
            {
                if (reload.requested.slot() && reload.requested.state() != AssetState::Pending)
                    requested.push_back(id);
            }
            if (reloaded.empty() && requested.empty())
            {
                // A model's reload that was dropped (nothing held it) or superseded at once leaves its parts as they are
                std::erase_if(m_modelReloads, [this](const auto& entry) { return !entry.second.requested.slot() && !m_cache.inFlight(entry.first); });
                return;
            }
            for (const auto& asset : reloaded)
            {
                noteReloaded(result, asset.id, asset.assetType);
                if (asset.assetType == assets::AssetTypeName<assets::Model>::value && m_modelReloads.contains(asset.id))
                    reloadParts(asset.id, result);
            }
            // A new slot of the model, which no user held: only its parts are reloaded
            for (const auto id : requested)
                reloadParts(id, result);
        }
    }

    // Adds a reloaded slot of 'id' as 'assetType' to 'result': a mesh, material or model asks for a resync.
    static auto noteReloaded(ReloadResult& result, AssetId id, std::string_view assetType) -> void
    {
        if (!std::ranges::contains(result.reloaded, id))
            result.reloaded.push_back(id);
        result.resync = result.resync || assetType == assets::AssetTypeName<assets::StaticMesh>::value || assetType == assets::Material::assetType || assetType == assets::Model::assetType;
    }

    // The parts of the model file 'id', whose model's reload published: the parts its upload filled have their new
    // contents (new parts join the database), and a mesh's collision mesh reads the file again. The GPU parts it did not
    // fill fall back at once, quietly when the whole model failed, which was logged; a skeleton, a clip and a collision
    // mesh load from the import on their own, in the background.
    auto reloadParts(AssetId id, ReloadResult& result) -> void
    {
        auto reload = std::move(m_modelReloads.extract(id).mapped());
        const auto model = m_cache.find<assets::Model>(id);
        const bool modelFailed = model && model->state() == AssetState::Failed;
        if (modelFailed)
            reload.filled.clear(); // A failed upload fills no part: what an earlier one filled is not this one's
        m_filledParts = &reload.filled;
        for (const auto part : reload.parts)
        {
            if (reload.filled.contains(part))
            {
                noteReloaded(result, part, assets::AssetTypeName<assets::StaticMesh>::value);
            }
            else
            {
                (void)m_cache.reload<assets::Texture>(part, !modelFailed);
                (void)m_cache.reload<assets::Material>(part, !modelFailed);
                (void)m_cache.reload<assets::StaticMesh>(part, !modelFailed);
            }
            (void)m_cache.requestReload<assets::CollisionMesh>(part, !modelFailed);
            (void)m_cache.requestReload<assets::Skeleton>(part, !modelFailed);
            (void)m_cache.requestReload<assets::AnimationClip>(part, !modelFailed);
        }
        m_filledParts = nullptr;
    }

    // The entry of 'id' for an upload step, which finds it again: it fails if the entry left the database since the
    // request.
    auto uploadEntry(AssetId id) const -> std::expected<assets::AssetEntry, std::string>
    {
        const auto* found = m_store->find(id);
        if (!found)
            return std::unexpected{ "it left the asset database while it loaded" };
        return *found;
    }

    // The main entry of the file 'id' if 'importer' imports it, or why it is none ('what' names the kind of file).
    auto fileEntry(AssetId id, std::string_view importer, std::string_view what) const -> std::expected<assets::AssetEntry, std::string>
    {
        const auto* found = m_store->find(id);
        if (!found)
            return std::unexpected{ "no asset has this ID" };
        if (!found->key.empty() || assets::importerFor(found->path) != importer)
            return std::unexpected{ std::format("'{}' is not {}", found->path, what) };
        return *found;
    }

    // A material file's request reads and converts the file in its job; its upload requests the textures the file names
    // and waits until they have published, so the material is never published with some of them missing. A part of a
    // model file requests its model (requestPart).
    auto requestMaterial(AssetId id) -> std::expected<AssetJob<assets::Material>, std::string>
    {
        const auto* found = m_store->find(id);
        if (!found || !isMaterialFile(*found))
            return loaders().requestPart<assets::Material>(id, "material");
        return AssetJob<assets::Material>{
            .run = [this, id, entry = *found, pbrTemplate = m_gpu.templates.pbr]() -> std::expected<AssetUpload<assets::Material>, std::string> {
                auto prepared = prepareMaterialFile(*m_store, entry, pbrTemplate);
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
            .run = [this, id, entry = *entry]() -> std::expected<AssetUpload<assets::AudioClip>, std::string> {
                auto clip = prepareAudioClip(entry);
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

    // Whether a part's slot has its contents: while a reload runs, only the parts its model's new load filled.
    [[nodiscard]] auto partFilled(AssetId id) const -> bool
    {
        return !m_filledParts || m_filledParts->contains(id);
    }

    [[nodiscard]] auto loaders() -> AssetLoaderContext { return AssetLoaderContext{ *this, m_cache }; }

    // The whole load of the audio file 'entry': a clip has no GPU objects. The file's bytes come from the import cache
    // unchanged and are decoded into memory on every load.
    auto prepareAudioClip(const assets::AssetEntry& entry) const -> Prepared<std::shared_ptr<assets::AudioClip>>
    {
        auto loaded = m_store->loadAudio(entry);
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

    // What a model part's loader reads (see modelPartLoader): copies of the part's entry, its model file's and its sidecar.
    struct ModelPartSource
    {
        assets::AssetEntry part;
        assets::AssetEntry owner;
        assets::Sidecar sidecar;
    };

    auto modelPartSource(AssetId id, std::string_view type, std::string_view what) const -> std::expected<ModelPartSource, std::string>
    {
        const auto* found = m_store->find(id);
        if (!found)
            return std::unexpected{ "no asset has this ID" };
        const auto& part = *found;
        if (part.key.empty())
            return std::unexpected{ std::format("'{}' is a file, not {}", part.path, what) };
        if (part.type != type)
            return std::unexpected{ std::format("'{}' / {} is a {} part, not {}", part.path, part.key, part.type, what) };
        const auto ownerId = m_store->find(part.root, part.path);
        const auto* owner = ownerId ? m_store->find(*ownerId) : nullptr;
        if (!owner || !isModelFile(*owner))
            return std::unexpected{ std::format("'{}' is not a model file", part.path) };
        return ModelPartSource{ .part = part, .owner = *owner, .sidecar = readModelSidecar(*owner).sidecar };
    }

    // The import of the model file of 'source' and the keys the library gives its parts.
    struct ImportedParts
    {
        assets::ModelData model;
        detail::ModelPartKeys keys;
    };

    auto importParts(const ModelPartSource& source) const -> Prepared<ImportedParts>
    {
        auto imported = m_store->loadModel(source.owner, m_jobs);
        if (!imported)
            return std::unexpected{ assets::describe(imported.error()) };
        // The keys loadModel gives the parts, named by its sidecar's settings as it reads them
        assets::SubAssetKeys keys{ source.sidecar.settings.strictNames };
        auto imageKeys = assets::embeddedImageKeys(imported->model, keys);
        if (!imageKeys)
            return std::unexpected{ assets::describe(imageKeys.error()) };
        auto partKeys = detail::modelPartKeys(*imageKeys, detail::modelShape(imported->model), keys);
        if (!partKeys)
            return std::unexpected{ assets::describe(partKeys.error()) };
        return ImportedParts{ .model = std::move(imported->model), .keys = std::move(*partKeys) };
    }

    // A mesh part's triangles, found by the key its StaticMesh has.
    auto prepareCollisionMesh(const ModelPartSource& source) const -> Prepared<std::shared_ptr<assets::CollisionMesh>>
    {
        const auto imported = importParts(source);
        if (!imported)
            return std::unexpected{ imported.error() };
        const auto& meshKeys = imported->keys.meshes;
        for (std::size_t i = 0; i < meshKeys.size(); ++i)
        {
            const auto primitive = std::ranges::find(meshKeys[i], source.part.key);
            if (primitive == meshKeys[i].end())
                continue;
            const auto& mesh = imported->model.meshes[i].primitives[static_cast<std::size_t>(primitive - meshKeys[i].begin())].mesh;
            auto collision = std::make_shared<assets::CollisionMesh>();
            collision->positions.reserve(mesh.vertices.size());
            for (const auto& vertex : mesh.vertices)
                collision->positions.push_back(vertex.position);
            collision->indices = mesh.indices;
            return collision;
        }
        return std::unexpected{ std::format("'{}' has no mesh '{}'", source.part.path, source.part.key) };
    }

    // A skin's skeleton, found by its key, with the sockets its sidecar gives the part: they are read here, not
    // imported, so a socket edit needs no reimport and the import cache never holds them.
    auto prepareSkeleton(const ModelPartSource& source) const -> Prepared<std::shared_ptr<assets::Skeleton>>
    {
        auto imported = importParts(source);
        if (!imported)
            return std::unexpected{ std::move(imported.error()) };
        const auto& skeletonKeys = imported->keys.skeletons;
        const auto found = std::ranges::find(skeletonKeys, source.part.key);
        if (found == skeletonKeys.end())
            return std::unexpected{ std::format("'{}' has no skeleton '{}'", source.part.path, source.part.key) };
        auto skeleton = std::make_shared<assets::Skeleton>(std::move(imported->model.skeletons[static_cast<std::size_t>(found - skeletonKeys.begin())]));
        if (const auto sockets = source.sidecar.partSockets.find(source.part.key); sockets != source.sidecar.partSockets.end())
            skeleton->sockets = sockets->second;
        return skeleton;
    }

    // An animation of the model file, found by its key.
    auto prepareAnimationClip(const ModelPartSource& source) const -> Prepared<std::shared_ptr<assets::AnimationClip>>
    {
        auto imported = importParts(source);
        if (!imported)
            return std::unexpected{ std::move(imported.error()) };
        const auto& clipKeys = imported->keys.clips;
        const auto found = std::ranges::find(clipKeys, source.part.key);
        if (found == clipKeys.end())
            return std::unexpected{ std::format("'{}' has no animation clip '{}'", source.part.path, source.part.key) };
        return std::make_shared<assets::AnimationClip>(std::move(imported->model.animations[static_cast<std::size_t>(found - clipKeys.begin())]));
    }

    // A scene file, or a model file's scene, read against the types loadScene was given.
    auto loadSceneAsset(AssetId id) -> Loaded<serialize::Scene>
    {
        if (const auto* entry = m_store->find(id); entry && isModelFile(*entry))
            return loadModelScene(id, *m_types);
        auto scene = readSceneFile(id, *m_types);
        if (!scene)
            return std::unexpected{ describe(scene.error()) };
        return sharedScene(std::move(*scene));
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
        const auto* entry = m_store->find(id);
        if (!entry || !isModelFile(*entry))
            return AssetJob<serialize::Scene>{};
        if (const auto model = m_cache.find<assets::Model>(id); model && model->state() != AssetState::Pending)
            return AssetJob<serialize::Scene>{};
        // No CPU work: the upload waits for the model in the queue, with no job
        return AssetJob<serialize::Scene>{
            .upload = AssetUpload<serialize::Scene>{
                .request = [this, id] {
                    (void)m_cache.request<assets::Model>(id);
                    return std::vector{ TypedAssetId::of<assets::Model>(id) }; },
                .upload = [this, id, types = m_types]() -> Loaded<serialize::Scene> {
                    const auto* outer = std::exchange(m_types, types);
                    auto scene = loadModelScene(id, *types);
                    const auto model = m_cache.find<assets::Model>(id);
                    if (!scene && model && model->state() == AssetState::Failed && id != assets::engine::cube)
                        (void)m_cache.load<serialize::Scene>(assets::engine::cube); // The fallback (sceneFallback) reads it
                    m_types = outer;
                    return scene;
                },
            },
        };
    }

    // Reads the scene file 'id', checked against 'types'.
    auto readSceneFile(AssetId id, const reflect::TypeRegistry& types) -> std::expected<serialize::Scene, AssetLibraryError>
    {
        const auto* entry = m_store->find(id);
        if (!entry)
            return makeError(AssetLibraryErrorCode::NotFound, std::format("no asset has the ID {}", id));
        if (entry->type != "Scene")
            return makeError(AssetLibraryErrorCode::WrongType, std::format("{} ('{}') is not a scene file", id, entry->path));
        auto text = m_store->read(*entry);
        if (!text)
            return makeError(AssetLibraryErrorCode::ReadFailed, text.error(), std::format("cannot read '{}'", entry->path));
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

        const auto entry = *m_store->find(id);
        auto [sidecar, keepReason] = readModelSidecar(entry);
        const auto known = sidecar.subAssets.size();
        auto scene = serialize::modelScene(*model, id.value, types, [&sidecar](const std::string& key) { return sidecar.subAssetId(key).value; }, sidecar.settings.strictNames);
        if (!scene)
            return std::unexpected{ std::format("'{}': {}", entry.path, serialize::describe(scene.error())) };
        saveModelSidecar(entry, sidecar, sidecar.subAssets.size() - known, keepReason);
        return sharedScene(std::move(*scene));
    }

    // The material file 'entry' of 'store', read and converted for its template, 'pbrTemplate' being the PBR template
    // (detail::prepareMaterialFile): the template's parameters with the file's values. A bad file, an unknown template
    // or a value the template's parameter cannot take fails the whole material (the checker fallback). It loads no
    // texture and calls no device, so it can run on a worker.
    static auto prepareMaterialFile(const assets::AssetStore& store, const assets::AssetEntry& entry,
        std::shared_ptr<const assets::MaterialTemplate> pbrTemplate) -> Prepared<detail::PreparedMaterialFile>
    {
        if (!pbrTemplate)
            return std::unexpected{ std::format("cannot load '{}': the asset library has no material templates (no GPU assets)", entry.path) };
        auto text = store.read(entry);
        if (!text)
            return std::unexpected{ std::format("cannot read '{}': {}", entry.path, assets::describe(text.error())) };
        auto file = serialize::parseMaterial(*text);
        if (!file)
            return std::unexpected{ std::format("'{}' {}", entry.path, serialize::describe(file.error())) };
        auto prepared = detail::prepareMaterialFile(*file, std::move(pbrTemplate));
        if (!prepared)
            return std::unexpected{ std::format("'{}': {}", entry.path, prepared.error()) };
        return std::move(*prepared);
    }

    // Creates the material of a prepared material file. Its textures are the ones its request step requested, published
    // by now (the checker if one failed).
    auto uploadMaterialFile(const assets::AssetEntry& entry, const detail::PreparedMaterialFile& prepared) -> Loaded<assets::Material>
    {
        auto material = assets::Material::create(prepared.materialTemplate);
        for (const auto& parameter : prepared.parameters)
        {
            auto value = core::match(
                parameter.value,
                [](const assets::MaterialValue& converted) { return converted; },
                [this](assets::AssetId texture) {
                    const auto published = m_cache.find<assets::Texture>(texture);
                    return assets::MaterialValue{ published ? published->shared() : nullptr };
                });
            if (auto set = material->setParameter(parameter.key, std::move(value)); !set)
                return std::unexpected{ std::format("'{}': line {}: {}", entry.path, parameter.line, assets::describe(set.error())) };
        }
        material->setAlphaMode(prepared.alphaMode);
        material->setCullMode(prepared.cullMode);
        return material;
    }

    // The template a material file names (detail::materialFileTemplate).
    auto fileTemplate(const serialize::MaterialFile& file) const -> std::expected<std::shared_ptr<const assets::MaterialTemplate>, std::string>
    {
        return detail::materialFileTemplate(file, m_gpu.templates.pbr);
    }

    // A material file's value of the parameter 'value.key' (detail::materialFileValue). A texture loads by its ID (the
    // checker if it fails).
    auto convertParameter(const assets::MaterialTemplate& materialTemplate, const reflect::Node& value) -> std::expected<assets::MaterialValue, std::string>
    {
        return detail::materialFileValue(materialTemplate, value, [this](AssetId id) { return m_cache.load<assets::Texture>(id).shared(); });
    }

    // Every missing material shares one fallback, like the other types share their engine content.
    auto fallbackMaterial() -> std::shared_ptr<assets::Material>
    {
        if (!m_fallbackMaterial)
        {
            if (auto material = m_gpu.createDefaultMaterial ? m_gpu.createDefaultMaterial() : nullptr)
            {
                m_fallbackMaterial = std::move(material);
                if (const auto checker = m_cache.load<assets::Texture>(assets::engine::checker).shared())
                    (void)m_fallbackMaterial->setParameter(assets::pbr::albedoMap, checker);
            }
        }
        return m_fallbackMaterial;
    }

    // Reads the sidecar registerParts adds new parts to. It is rewritten only when it is in the exact form
    // writeSidecar gives (line endings aside): comments, keys this version does not know and hand edits are
    // never lost, and an unreadable sidecar is never replaced by a fresh one.
    auto readModelSidecar(const assets::AssetEntry& entry) const -> ModelSidecar
    {
        ModelSidecar result{ .sidecar = { .id = entry.id, .importer = "model" }, .keepReason = {} };
        if (!m_project)
            result.keepReason = "its asset store is read-only";
        else if (m_project->readOnly(entry))
            result.keepReason = "its folder is read-only";

        auto text = m_store->sidecar(entry);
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
        const auto path = assets::sidecarPath(entry.path).generic_string();
        if (!keepReason.empty() || !m_project)
        {
            log::warn("'{}' lacks {} ID(s) and is not rewritten ({}); they are new every run", path, added, keepReason);
            return;
        }
        if (auto written = m_project->writeSidecar(entry, sidecar); !written)
            log::warn("The sidecar '{}' is not rewritten ({}); the parts and entities of this model may get new IDs next run", path, assets::describe(written.error()));
    }

    // Gives the parts of a freshly loaded model their IDs from the file's sidecar (new parts get new IDs,
    // recorded in it), fills their slots, and points the model's primitives at those slots and its skeletons at their IDs. 'keys' already has
    // the embedded images' keys, 'imageKeys' (see assets::embeddedImageKeys); 'shape' is the import's
    // (detail::modelShape), which the parts' keys depend on.
    auto registerParts(const assets::AssetEntry& entry, AssetLoaderContext::ModelSidecar modelSidecar, assets::SubAssetKeys& keys,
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
        // The parts the load fills; the skeletons and clips get their IDs here but load from the import on their own (no device)
        const auto filledCount = parts.size();
        for (std::size_t i = 0; i < partKeys->skeletons.size(); ++i) // In the order of model.skeletons
            model.skeletons[i].skeleton = AssetRef<assets::Skeleton>{ addPart(partKeys->skeletons[i]) };
        for (const auto& key : partKeys->clips)
            addPart(key);

        saveModelSidecar(entry, sidecar, sidecar.subAssets.size() - known, keepReason);
        // Another store has every part already
        if (m_project)
        {
            if (auto added = m_project->database().addSubAssets(entry.root, entry.path, parts); !added)
                return std::unexpected{ std::move(added.error()) };
        }

        // While a reload of the file runs, it learns which parts the new load has; the skeletons and clips reload on their own
        if (const auto reload = m_modelReloads.find(entry.id); reload != m_modelReloads.end())
        {
            reload->second.filled.clear();
            for (std::size_t i = 0; i < filledCount; ++i)
                reload->second.filled.insert(parts[i].second);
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

    AssetLoaderContext::Gpu m_gpu; // What registerGpuAssets gave; empty without it
    std::unique_ptr<assets::AssetStore> m_store;
    assets::ProjectStore* m_project; // m_store if it is the development store, else null
    core::JobSystem* m_jobs;         // Imports a model's parts in parallel and runs the requests' jobs; null on the calling thread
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
    const reflect::TypeRegistry* m_types{ nullptr }; // While loadScene runs: the types its scenes are read against
    // A model file's reload in flight (reloadFile): its parts in the database when it began, the parts its model's upload
    // filled (registerParts), and the request of its model if it had none loaded
    struct ModelReload
    {
        std::vector<AssetId> parts;
        std::unordered_set<AssetId> filled;
        AssetRef<assets::Model> requested;
    };
    std::unordered_map<AssetId, ModelReload> m_modelReloads; // By the model file's ID, until its parts reloaded
    std::unordered_set<AssetId>* m_filledParts{ nullptr };   // While reloadParts runs: the parts the model's load filled
    ReloadResult m_reloaded;                                 // The reloads that published since the last takeReloaded
    AssetCache m_cache;                                      // Last, so it goes first: it waits for its jobs, which read the store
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
    m_store{ &m_impl->store() },
    m_project{ m_impl->projectStore() }
{
}

AssetLibrary::AssetLibrary(AssetLibrary&&) noexcept = default;
auto AssetLibrary::operator=(AssetLibrary&&) noexcept -> AssetLibrary& = default;
AssetLibrary::~AssetLibrary() = default;

auto openProjectStore(const AssetLibrary::Sources& sources, const assets::Importer* importer)
    -> std::expected<std::unique_ptr<assets::ProjectStore>, AssetLibraryError>
{
    auto store = assets::ProjectStore::open({
        .scan = {
            .roots = { { paths::projectContent(sources.project) }, { sources.engineContent, true } },
            .indexFile = sources.indexFile,
            .createSidecars = true,
        },
        .importCache = sources.importCache,
        .evict = true,
        .importer = importer,
    });
    if (!store)
        return makeError(AssetLibraryErrorCode::ReadFailed, store.error(), "failed to scan the assets");
    return std::move(*store);
}

auto AssetLibrary::create(std::unique_ptr<assets::AssetStore> store, core::JobSystem* jobs) -> std::expected<AssetLibrary, AssetLibraryError>
{
    return create(std::move(store), jobs, Desc{});
}

auto AssetLibrary::create(std::unique_ptr<assets::AssetStore> store, core::JobSystem* jobs, const Desc& desc) -> std::expected<AssetLibrary, AssetLibraryError>
{
    auto impl = std::make_unique<Impl>(std::move(store), jobs, desc.loadsInFlight);
    if (auto registered = impl->registerLoaders(); !registered)
        return std::unexpected{ std::move(registered.error()) };
    (void)impl->defaultEnvironment();
    return AssetLibrary{ std::move(impl) };
}

auto AssetLibrary::templates() const -> const MaterialTemplates&
{
    return m_impl->templates();
}

auto AssetLibrary::loaders() -> AssetLoaderContext
{
    return AssetLoaderContext{ *m_impl, *m_cache };
}

auto AssetLoaderContext::install(Gpu gpu) -> void
{
    m_impl->install(std::move(gpu));
}

auto AssetLoaderContext::store() const -> const assets::AssetStore&
{
    return m_impl->store();
}

auto AssetLoaderContext::jobs() const -> core::JobSystem*
{
    return m_impl->jobs();
}

auto AssetLoaderContext::uploadEntry(AssetId id) const -> std::expected<assets::AssetEntry, std::string>
{
    return m_impl->uploadEntry(id);
}

auto AssetLoaderContext::fileEntry(AssetId id, std::string_view importer, std::string_view what) const
    -> std::expected<assets::AssetEntry, std::string>
{
    return m_impl->fileEntry(id, importer, what);
}

auto AssetLoaderContext::isModelFile(const assets::AssetEntry& entry) -> bool
{
    return AssetLibrary::Impl::isModelFile(entry);
}

auto AssetLoaderContext::modelSidecar(const assets::AssetEntry& entry) const -> ModelSidecar
{
    return m_impl->readModelSidecar(entry);
}

auto AssetLoaderContext::registerModelParts(const assets::AssetEntry& entry, ModelSidecar sidecar, assets::SubAssetKeys& keys,
    std::span<const std::string> imageKeys, const detail::ModelShape& shape, assets::Model& model) -> std::expected<void, assets::Error>
{
    return m_impl->registerParts(entry, std::move(sidecar), keys, imageKeys, shape, model);
}

auto AssetLoaderContext::resolveExternalImages(const assets::AssetEntry& entry, assets::ModelData& model) const -> void
{
    assets::resolveExternalImages(m_impl->store(), entry, model);
}

auto AssetLoaderContext::externalTextures(const assets::AssetEntry& entry) const -> std::vector<TypedAssetId>
{
    return assets::externalTextures(m_impl->store(), entry) | std::views::transform([](assets::AssetId id) { return TypedAssetId::of<assets::Texture>(id); }) | std::ranges::to<std::vector>();
}

auto AssetLoaderContext::requestOwner(AssetId id, std::string_view what) -> std::expected<PartOwner, std::string>
{
    const auto* found = m_impl->store().find(id);
    if (!found)
        return std::unexpected{ "no asset has this ID" };
    if (found->key.empty())
        return std::unexpected{ std::format("it is a file, not a {}", what) };
    PartOwner part{ .path = found->path, .key = found->key, .owner = {} };
    // Its request may load a model (without a job system), which moves the database's entries
    if (const auto owner = m_impl->store().find(found->root, found->path))
        part.owner = *owner;
    (void)requestModel(part.owner);
    return part;
}

auto AssetLoaderContext::requestModel(AssetId owner) const -> std::vector<TypedAssetId>
{
    if (!owner.valid())
        return {};
    (void)m_cache->request<assets::Model>(owner);
    return { TypedAssetId::of<assets::Model>(owner) };
}

auto AssetLoaderContext::partFilled(AssetId id) const -> bool
{
    return m_impl->partFilled(id);
}

auto AssetLibrary::rescan() -> std::expected<assets::SourceChanges, AssetLibraryError>
{
    if (!m_project)
        return makeError(AssetLibraryErrorCode::Unsupported, "cannot rescan the assets: the asset store is not the development store");
    auto scanned = m_project->database().rescan();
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

auto AssetLibrary::waitForAssets() -> void
{
    m_impl->waitForAssets();
}

auto AssetLibrary::takeReloaded() -> ReloadResult
{
    return m_impl->takeReloaded();
}

auto AssetLibrary::takeReadied() -> ReloadResult
{
    ReloadResult result;
    for (const auto& readied : m_cache->takeReadied())
    {
        if (!std::ranges::contains(result.reloaded, readied.id))
            result.reloaded.push_back(readied.id);
        result.resync = result.resync || readied.assetType == assets::AssetTypeName<assets::StaticMesh>::value || readied.assetType == assets::Material::assetType;
    }
    return result;
}

auto AssetLibrary::find(std::string_view path, std::string_view key) const -> std::optional<AssetId>
{
    return m_store->find(assets::AssetStore::projectRoot, path, key);
}

auto AssetLibrary::addFile(std::string_view view) -> std::expected<AssetId, AssetLibraryError>
{
    // A copy: 'view' may name an entry's path, which adding the file moves
    const std::string path{ view };
    if (!m_project)
        return makeError(AssetLibraryErrorCode::Unsupported, std::format("cannot add '{}': the asset store is not the development store", path));
    auto& database = m_project->database();
    if (auto added = database.addFile(assets::AssetStore::projectRoot, path); !added)
        return makeError(AssetLibraryErrorCode::ReadFailed, added.error(), std::format("cannot add '{}'", path));
    const auto found = database.find(assets::AssetStore::projectRoot, path);
    if (!found)
        return makeError(AssetLibraryErrorCode::NotFound, std::format("'{}' holds no asset", path));
    return *found;
}

auto AssetLibrary::read(AssetId id) const -> std::expected<std::string, AssetLibraryError>
{
    const auto* entry = m_store->find(id);
    if (!entry)
        return makeError(AssetLibraryErrorCode::NotFound, std::format("no asset has the ID {}", id));
    auto bytes = m_store->read(*entry);
    if (!bytes)
        return makeError(AssetLibraryErrorCode::ReadFailed, bytes.error(), std::format("cannot read '{}'", entry->path));
    return std::move(*bytes);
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
    if (const auto* entry = m_store->find(scene))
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

auto AssetLibrary::setSkeletonSockets(assets::AssetId skeleton, std::vector<assets::Socket> sockets) -> std::expected<void, AssetLibraryError>
{
    return m_impl->setSkeletonSockets(skeleton, std::move(sockets));
}

auto AssetLibrary::modelSidecar(assets::AssetId model) const -> std::expected<ModelSidecar, AssetLibraryError>
{
    return m_impl->modelSidecar(model);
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
