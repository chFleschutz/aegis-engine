export module aegis.asset_library;

import std;
import aegis.assets.data;
import aegis.assets.store;
import aegis.core;
import aegis.reflect;
import aegis.serialize;
import aegis.world;

export import :asset_cache;
export import :error;
export import :material_file;
export import :model_parts;
export import :staged_loader;
export import :typed_asset_id;

export namespace aegis
{
class AssetLoaderContext;

/// @brief What AssetLibrary::reload changed at once, what AssetLibrary::takeReloaded found published, or what
///        AssetLibrary::takeReadied found ready.
struct ReloadResult
{
    std::vector<assets::AssetId> reloaded; // The loaded assets and parts that got new contents or fell back (or left Pending)
    /// @brief A mesh or a material got a new object: the worlds' static sets must be read again
    ///        (world::Registry::invalidateStatic), or their static instances keep drawing the old one.
    bool resync{ false };
};

/// @brief Loads assets by ID and keeps what it loaded: one slot per ID, so loading an ID twice returns the
///        same asset and the parts of a model file (its meshes, materials, textures) are shared with
///        anything that loads them by their own ID.
///
/// Where an ID lives, and its imported data, come from the library's assets::AssetStore: the development store
/// (assets::ProjectStore, openProjectStore: the project's assets and the engine content, imported on a miss) or another
/// (a shipped game's), whichever create is given.
/// Foreign files load from their imports, material (`.material`) and scene (`.scene`) files through aegis.serialize. Each asset
/// type loads through its asset loader in the library's AssetCache: the library registers the engine's types that need
/// no device (assets::Material, assets::AudioClip, assets::CollisionMesh, assets::Skeleton, assets::AnimationClip and serialize::Scene); the GPU types
/// (assets::Texture, assets::StaticMesh, assets::Environment, assets::Model) come from registerGpuAssets
/// (aegis.asset_library.gpu), which the engine calls with its device; a game registers its own (registerLoader).
/// Without the GPU types' loaders, their loads fail with no fallback. A load returns a ready or
/// failed AssetRef. A request returns at once: with a job system (create's 'jobs'), an unknown asset comes back pending,
/// its CPU work runs as a job, and update() publishes it at the frame's safe point; without one, a request is a load.
/// A failed or missing asset is logged once and replaced by engine content (the checker texture, the default cube, a
/// material with the checker), so a scene with a broken reference still draws.
///
/// A loaded asset is shared: changing it (a material's parameters, say) changes it for every user, in every
/// scene of this library. To change one object only, give it its own asset first (copyMaterial,
/// createMaterial).
///
/// A loaded or added asset stays until collect() finds nothing holding it (the engine collects on a scene switch);
/// loading its ID again then loads it anew.
///
/// Failures of setup are returned; failures of loading are not (see AssetRef::state).
class AssetLibrary
{
public:
    /// @brief The folders the development store reads.
    struct Sources
    {
        std::filesystem::path project;       // Its content/ folder is scanned; sidecars are created for new sources
        std::filesystem::path engineContent; // Read-only
        std::filesystem::path indexFile;     // The database's index cache; empty for none
        std::filesystem::path importCache;   // The import cache's folder (assets::ImportCache); empty for none

        /// @brief The sample project (the games/examples/project/ submodule), the engine's content folder, and the index and the
        ///        import cache in the build tree (see aegis.paths).
        [[nodiscard]] static auto standard() -> Sources;
    };

    /// @brief How a library loads, besides its store, types and job system.
    struct Desc
    {
        // How many requests may run their jobs, or hold their output until it uploads, at once; the rest wait in
        // request order. It bounds the memory and the workers that opening a large scene takes. 0: twice the job
        // system's workers.
        std::uint32_t loadsInFlight{ 0 };
    };

    /// @brief A library that loads from 'store': the development store (openProjectStore) or a shipped game's. It
    ///        registers the loaders of the engine's types that need no device. 'types' names the components and scripts
    ///        its scene files may hold: the library keeps the reference and reads it whenever it reads a scene or
    ///        resolves a component, on the main thread, so a type registered later (a game's) is seen, and the
    ///        registry must outlive the library's last scene read. Until registerGpuAssets gives it the GPU
    ///        types, those fail to load, with no fallback, templates() is empty, so createMaterial and copyMaterial fail
    ///        without a template, and defaultEnvironment() holds none. Without the development store, projectStore() is
    ///        null: rescan and addFile fail with Unsupported, and beginRescan, finishRescan and reload do nothing.
    ///        'jobs' loads requested assets in the background and runs the parts of a model's import in parallel (the
    ///        engine's); null: a request loads at once and imports on the calling thread. The library waits for its jobs
    ///        still running when it goes, so 'jobs' must outlive it, or go first (which finishes every job, as the
    ///        engine's does).
    [[nodiscard]] static auto create(std::unique_ptr<assets::AssetStore> store, const reflect::TypeRegistry& types, core::JobSystem* jobs = nullptr)
        -> std::expected<AssetLibrary, AssetLibraryError>;
    /// @brief create, loading as 'desc' says.
    [[nodiscard]] static auto create(std::unique_ptr<assets::AssetStore> store, const reflect::TypeRegistry& types, core::JobSystem* jobs, const Desc& desc)
        -> std::expected<AssetLibrary, AssetLibraryError>;

    /// @brief The ID of the asset made from a file of the project ('path' relative to the project's content/ folder,
    ///        with '/') and a sub-asset key ("" for the file's main asset).
    [[nodiscard]] auto find(std::string_view path, std::string_view key = {}) const -> std::optional<assets::AssetId>;

    /// @brief Like find, for code that reports a missing asset instead of skipping it.
    /// @return NotFound, naming the path and key, for an unknown path.
    [[nodiscard]] auto id(std::string_view path, std::string_view key = {}) const -> std::expected<assets::AssetId, AssetLibraryError>;

    /// @brief The asset 'id' names, loaded on first use by the asset loader of T: assets::Texture, assets::StaticMesh,
    ///        assets::Material (a part of a model file, or a material file), assets::Environment, assets::Model,
    ///        assets::AudioClip, assets::CollisionMesh (a mesh part's triangles on the CPU, by the part's ID, with or
    ///        without a device), assets::Skeleton (a skin of a model file, with or without a device), assets::AnimationClip (an animation of
    ///        a model file, with or without a device), or a type
    ///        registered with registerLoader. A serialize::Scene (a scene file, or a model file's scene) is read
    ///        against the library's types. A T without a loader fails.
    ///        An asset that was requested and has not published yet is waited for and published at once.
    template<Asset T>
    [[nodiscard]] auto load(assets::AssetId id) -> assets::AssetRef<T>
    {
        return m_cache->load<T>(id);
    }

    /// @brief Requests the asset 'id' names as a T (AssetCache::request): returns at once. A known ID gives its slot as
    ///        it is. With a job system, an unknown one comes back pending, its CPU work runs as a job, and update()
    ///        publishes it; a model's parts (meshes, materials, embedded textures) are reserved with it and published by
    ///        its upload, and a part requests its model. A material file's upload waits until the textures it names have
    ///        published, a model file's scene until its model has. Without a job system, or for a type without a prepare
    ///        step (scene files, a game's type that has none), it is load.
    template<Asset T>
    [[nodiscard]] auto request(assets::AssetId id) -> assets::AssetRef<T>
    {
        return m_cache->request<T>(id);
    }

    /// @brief Publishes the requests whose jobs finished, in the order they were requested, and drops those nothing
    ///        holds any more (AssetCache::update); takeReadied then reports what published, takeReloaded the reloads.
    ///        With the GPU assets it uploads no more than their upload budget per call (GpuAssetsDesc::uploadBudget and
    ///        uploadTime), resuming a model's upload where the last call stopped, and the device idles once before the
    ///        first reload it publishes. The engine calls it at the frame's safe point.
    auto update() -> void;

    /// @brief Publishes every request and reload, waiting for their jobs, regardless of the upload budget: what a
    ///        headless run does after loading its scene, or after a reload.
    auto waitForAssets() -> void;

    /// @brief How many requests and reloads have not published yet.
    [[nodiscard]] auto jobsInFlight() const -> std::size_t { return m_cache->jobsInFlight(); }

    /// @brief The slot of 'id' as a T, created Pending if it has none (AssetCache::reserve): what a load that finishes
    ///        later hands out first. Its users skip it until a fill (or a failed load) gives it the asset; takeReadied
    ///        then reports it.
    template<Asset T>
    [[nodiscard]] auto reserve(assets::AssetId id) -> assets::AssetRef<T>
    {
        return m_cache->reserve<T>(id);
    }

    /// @brief Puts 'value' in the slot of 'id' as a T, ready (AssetCache::fill): a reserved slot's asset, once it exists.
    template<Asset T>
    auto fill(assets::AssetId id, std::shared_ptr<T> value) -> assets::AssetRef<T>
    {
        return m_cache->fill<T>(id, std::move(value));
    }

    /// @brief The assets that left Pending since the last call (AssetCache::takeReadied), each ID once: the users that
    ///        skipped them meanwhile look again. 'resync' is set when a mesh or material is among them, whose static
    ///        instances the worlds' static sets only read again after world::Registry::invalidateStatic (the engine
    ///        calls it at the safe point, before the worlds update).
    [[nodiscard]] auto takeReadied() -> ReloadResult;

    /// @brief The reloads that reload started in the background and that published since the last call (update,
    ///        waitForAssets, or a load that waited for one), each ID once, as reload reports what it changed at once:
    ///        a reloaded slot stayed ready (or failed), so the users that hold its object (a static instance's mesh, an
    ///        editor's document of a material file) see it here, not in takeReadied.
    [[nodiscard]] auto takeReloaded() -> ReloadResult;

    /// @brief Registers how assets of the type T load (load<T>): a game's own asset type, registered once (in its
    ///        onStartup, say), before a scene whose components reference it is instantiated (resolve).
    /// @return AlreadyRegistered if T has a loader (the engine's types have) or another C++ type has its asset type name.
    template<Asset T>
    [[nodiscard]] auto registerLoader(AssetLoader<T> loader) -> std::expected<void, AssetLibraryError>
    {
        return m_cache->registerLoader<T>(std::move(loader));
    }

    /// @brief The typed forms of load (the examples avoid naming the assets namespace, which a local called
    ///        'assets' hides).
    auto loadTexture(assets::AssetId id) -> assets::AssetRef<assets::Texture>;
    auto loadMesh(assets::AssetId id) -> assets::AssetRef<assets::StaticMesh>;
    auto loadMaterial(assets::AssetId id) -> assets::AssetRef<assets::Material>;
    auto loadEnvironment(assets::AssetId id) -> assets::AssetRef<assets::Environment>;
    auto loadModel(assets::AssetId id) -> assets::AssetRef<assets::Model>;
    auto loadAudioClip(assets::AssetId id) -> assets::AssetRef<assets::AudioClip>;

    /// @brief Adds the file at 'path' in the project's content folder, written after the scan (a scene the editor
    ///        saved under a new name), to the development store's database, or reads it again if it was there.
    /// @return The ID of its main asset, or why the file is no asset (ReadFailed, with assets::AssetDatabase::addFile's
    ///         error); Unsupported without the development store.
    [[nodiscard]] auto addFile(std::string_view path) -> std::expected<assets::AssetId, AssetLibraryError>;

    /// @brief Reads the scene file 'scene' (or a model file's scene, see below) and creates its entities in 'world'
    ///        with the IDs the file gives them (a world's root scene keeps its local IDs). The file may hold the components and
    ///        scripts of the library's types. The assets a MeshRenderer or Sky names are requested before the component joins its entity (see
    ///        resolve); waitForAssets() then waits for them. A Sky without an environment keeps none (the renderer
    ///        draws it with defaultEnvironment()); a mesh renderer without a mesh or material is not drawn. The scenes its
    ///        SceneInstance components name are instantiated under their holders (see the overload below); a model
    ///        file's is requested, and its holder gets its entities once it has published. A model file as 'scene'
    ///        itself loads at once.
    /// @return Why the scene could not be read or instantiated (the file and line); 'world' is then unchanged.
    ///         NotFound or WrongType if 'scene' names no scene file, ReadFailed if it cannot be read or parsed,
    ///         InstantiateFailed if its entities cannot be created.
    [[nodiscard]] auto instantiateScene(world::World& world, assets::AssetId scene) -> std::expected<void, AssetLibraryError>;

    /// @brief Creates an instance of the scene file or model file 'scene' in 'world' (a prefab, a model, or a
    ///        scene a script spawns): a new entity with the ID 'holderId' (a random one for 0), named after the file,
    ///        holds it as a child of 'parent' (a root entity for a null 'parent'), and the scene's entities derive
    ///        their IDs from the holder's (serialize::deriveEntityId). Instantiating a scene twice gives two sets of entities that
    ///        share their meshes and materials. Scene files are read once and kept.
    ///
    ///        A model file's main asset is the scene of its nodes (serialize::modelScene): its entities' local IDs
    ///        are kept in its sidecar next to its parts' IDs, so they survive reimports. A model that fails to
    ///        load is replaced by the default cube. With a job system, a model file's scene is requested: until its
    ///        model has published, the holder has none of its entities (serialize::PendingInstance), and the engine
    ///        creates them at the safe point (serialize::placePendingInstances). A model loaded first (loadModel)
    ///        gives the entities at once.
    /// @return The holder, or why the scene could not be read or instantiated; 'world' is then unchanged.
    ///        A 'holderId' already in use fails with InstantiateFailed.
    [[nodiscard]] auto instantiateScene(world::World& world, assets::AssetId scene, world::Entity parent, std::uint64_t holderId = 0)
        -> std::expected<world::Entity, AssetLibraryError>;

    /// @brief Requests the asset references of 'component', an instance of 'type', that are IDs without a slot: what
    ///        instantiateScene does to each component and script it reads. Every AssetRef field of the type, a member's
    ///        or a property's, is requested through the asset loader of its asset type (a SceneInstance's scene file is read
    ///        against the library's types); a field of a type without a loader keeps its ID without a slot and is logged,
    ///        once per asset type and ID, however often and for whatever component it is resolved. A Sky without an
    ///        environment keeps none and is drawn with defaultEnvironment(). The editor calls it after assigning an asset
    ///        by ID, the canvas system for every control in every update (UiCanvasSystem).
    void resolve(const reflect::TypeInfo& type, void* component);

    /// @brief Registers an asset made at run time under a new ID, so it can be referenced like a loaded one.
    ///        It is not in the database: nothing finds it by path and a scene file could not load it again.
    template<Asset T>
    auto add(std::shared_ptr<T> asset) -> assets::AssetRef<T>
    {
        return m_cache->fill<T>(assets::AssetId::generate(), std::move(asset));
    }

    /// @brief A new instance of 'materialTemplate' (by default the PBR template).
    /// @return CreateFailed if there is no template: none given, in a library without the GPU assets (no templates()).
    [[nodiscard]] auto createMaterial(std::shared_ptr<const assets::MaterialTemplate> materialTemplate = nullptr)
        -> std::expected<assets::AssetRef<assets::Material>, AssetLibraryError>;

    /// @brief A copy of 'material' (its template and parameters) under a new ID, for an object that changes
    ///        its material without changing the shared one. A null 'material' gives a new PBR material.
    /// @return CreateFailed if 'material' is null in a library without the GPU assets (createMaterial).
    [[nodiscard]] auto copyMaterial(const assets::AssetRef<assets::Material>& material)
        -> std::expected<assets::AssetRef<assets::Material>, AssetLibraryError>;

    /// @brief Gives the loaded material file 'material' the parameters, alpha mode and cull mode of 'file' (the editor's
    ///        edited copy of it), loading it first if needed: the parameters 'file' leaves out take the template's
    ///        default again. Every user of the material sees the change; the file on disk is not written.
    /// @return NotFound or WrongType if 'material' names no material file, ReadFailed if it failed to load (its
    ///         fallback is shared, so it stays as it is), InvalidValue if 'file' names another template or a value the
    ///         template does not take; the material is unchanged then.
    [[nodiscard]] auto applyMaterialFile(assets::AssetId material, const serialize::MaterialFile& file) -> std::expected<void, AssetLibraryError>;

    /// @brief Gives the loaded skeleton 'skeleton' (a model file's Skeleton part) the sockets 'sockets' in place (the
    ///        editor's edited copy of its sidecar's), loading it first if needed. Every attachment reads them on its
    ///        next update (they are looked up by name), and no Pose rebuilds: a socket changes no joint. The sidecar on
    ///        disk is not written, and a reload of the model reads it again.
    /// @return NotFound or WrongType if 'skeleton' names no skeleton part, ReadFailed if it failed to load, InvalidValue
    ///         for an empty or repeated socket name; the skeleton is unchanged then.
    [[nodiscard]] auto setSkeletonSockets(assets::AssetId skeleton, std::vector<assets::Socket> sockets) -> std::expected<void, AssetLibraryError>;

    /// @brief The sidecar of the foreign file 'file' as it is now on disk, and why it must not be rewritten (FileSidecar):
    ///        what the editor changes a skeleton's sockets in before it writes it (assets::ProjectStore::writeSidecar), or
    ///        the import settings (saveSidecar).
    /// @return NotFound for an unknown ID, WrongType if 'file' is no foreign file's main asset (a part, a native file).
    [[nodiscard]] auto fileSidecar(assets::AssetId file) const -> std::expected<FileSidecar, AssetLibraryError>;

    /// @brief Writes 'sidecar' (fileSidecar's, with other import settings) as the foreign file 'file''s and imports the
    ///        file again: the loaded assets of the file get their new contents as with a changed source (reload), since a
    ///        rescan doesn't report the library's own write.
    /// @return What the reload changed at once (the rest comes from takeReloaded). NotFound or WrongType as fileSidecar,
    ///         Unsupported without the development store, ReadFailed for a sidecar with a keep reason (FileSidecar) or a
    ///         write that failed; nothing is reloaded then.
    [[nodiscard]] auto saveSidecar(assets::AssetId file, const FileSidecar& sidecar) -> std::expected<ReloadResult, AssetLibraryError>;

    /// @brief Whether the model file 'model' would load with strict names (assets::ImportSettings::strictNames): the names
    ///        of its parts, from its import, and of the entities of its scene, from the loaded model, which it loads if
    ///        needed. It changes nothing.
    /// @return NotFound or WrongType if 'model' names no model file; ReadFailed if it does not load, or for the first name
    ///         that is missing or used twice, which the cause names.
    [[nodiscard]] auto checkStrictNames(assets::AssetId model) -> std::expected<void, AssetLibraryError>;

    /// @brief Scans the asset folders of the development store again, picking up files added, changed or removed since
    ///        (new sources get sidecars). Assets already loaded stay as they are until reload is given the changes; on
    ///        failure the database is unchanged. Cheap enough to poll (assets::AssetDatabase::rescan).
    /// @return The sources changed, added or removed since the last scan; Unsupported without the development store.
    [[nodiscard]] auto rescan() -> std::expected<assets::SourceChanges, AssetLibraryError>;

    /// @brief Begins a rescan whose walk of the asset folders (assets::AssetDatabase::walk) runs as a job of the
    ///        library's job system (on the calling thread without one), so a poll costs the main thread only
    ///        finishRescan. Does nothing while one is pending, and without the development store.
    auto beginRescan() -> void;

    /// @brief Whether a rescan that beginRescan began waits for finishRescan.
    [[nodiscard]] auto rescanPending() const -> bool;

    /// @brief Takes the rescan that beginRescan began into the database once its walk is done, as rescan does (the
    ///        sidecars it writes, the files it reads and its result), on the calling thread.
    /// @return None while the walk runs or with no rescan pending. A walk that began before a write to the database
    ///         (addFile, a model's new parts) may miss that write, so it is dropped and begun again: none then too.
    [[nodiscard]] auto finishRescan() -> std::optional<std::expected<assets::SourceChanges, AssetLibraryError>>;

    /// @brief Hot reload: gives the loaded assets of the sources in 'changes' (from rescan) their new contents, through
    ///        each asset type's loader, so every reference sees them. A changed source is imported again through the
    ///        import cache. With a job system, the types whose loaders have a prepare step reload in the background
    ///        (AssetCache::requestReload): it returns at once, their slots keep their contents until update() publishes
    ///        the reloads, and takeReloaded then reports them; a newer reload of a slot supersedes one in flight. The
    ///        rest reload at once and are returned: the IDs that left the database (SourceChanges::gone), which fall
    ///        back, and the types loaded without a prepare step (a game's). A model file's loaded parts get the parts of
    ///        the new import that have their sub-asset keys once its model's reload publishes; a part the file no longer
    ///        has, a removed source and a source that fails to import fall back to engine content with one warning each,
    ///        and come back with their IDs once restored. A texture keeps its object and its descriptors
    ///        (assets::Texture::adopt), so the materials that hold it need no update; a mesh or material gets a new
    ///        object (see ReloadResult::resync). A source with nothing loaded only updates the index. A changed file that
    ///        is no asset (a glTF's `.bin`) reloads the loaded models whose import read it, as the import cache's
    ///        manifests list them; a moved source keeps its slots as they are (its IDs stay) and reloads only if it
    ///        changed too. Does nothing without the development store. The device idles before a reload swaps a slot's
    ///        contents, once per update() that publishes reloads (twice when a model's reload leaves a loaded part to
    ///        fall back), and old GPU objects are freed once their last user lets go
    ///        (deferred). A loaded scene, a scene file's or a model file's (its node tree), is not read again, so new
    ///        instances of it keep the old tree, and placed scenes are not updated entity by entity. A failed one loads
    ///        again into its slot, a model file's once its model has published: new instances get its entities, and
    ///        those placed as the fallback cube stay the cube.
    /// @return What changed at once.
    auto reload(const assets::SourceChanges& changes) -> ReloadResult;

    /// @brief Releases the assets that only the library still holds (AssetCache::collect): their slots go, and their
    ///        GPU objects are freed once their last user lets go (deferred), so call it once what referenced them is gone
    ///        (Engine::newScene, after the old world is reset). The library's own references go first when nothing
    ///        else uses them (the fallback material); defaultEnvironment() and the GPU assets' defaults stay.
    ///        A collected ID loads again on its next load, under the same ID.
    /// @return How many slots it erased.
    auto collect() -> std::size_t;

    /// @brief How many asset slots the library holds, of every asset type (AssetCache::slotCount).
    [[nodiscard]] auto slotCount() const -> std::size_t { return m_cache->slotCount(); }
    /// @brief How many asset slots are Pending (AssetCache::pendingCount): none after waitForAssets(), but for reserved
    ///        slots nothing filled.
    [[nodiscard]] auto pendingCount() const -> std::size_t { return m_cache->pendingCount(); }

    /// @brief The engine's material templates, from registerGpuAssets; null without it.
    [[nodiscard]] auto templates() const -> const MaterialTemplates&;
    /// @brief Where the library finds assets by ID and reads them: what game code looks entries up in (find, entries).
    [[nodiscard]] auto store() const -> const assets::AssetStore& { return *m_store; }
    /// @brief The development store (the project's database and import cache), or null for another store: what the
    ///        editor and hot reload use.
    [[nodiscard]] auto projectStore() -> assets::ProjectStore* { return m_project; }
    [[nodiscard]] auto projectStore() const -> const assets::ProjectStore* { return m_project; }
    /// @brief The job system it loads on (the 'jobs' create took), or null: what the cook's walk imports models on.
    [[nodiscard]] auto jobs() const -> core::JobSystem*;

    /// @brief The bytes of the asset 'id' as the store holds them (assets::AssetStore::read): a native file (a scene,
    ///        material, UI document or theme) or a file the engine reads as it is (a font).
    /// @return NotFound for an unknown ID, ReadFailed if it cannot be read.
    [[nodiscard]] auto read(assets::AssetId id) const -> std::expected<std::string, AssetLibraryError>;

    /// @brief A black sky; scenes replace it with an environment loaded by ID. Its slot is never collected. It is
    ///        ready from the start, under its own ID; registerGpuAssets gives it its maps, and it holds none (null)
    ///        until then.
    [[nodiscard]] auto defaultEnvironment() -> assets::AssetRef<assets::Environment>;

    /// @brief What the loaders of the GPU types (registerGpuAssets) build on: the library's bookkeeping, which a
    ///        game never calls.
    [[nodiscard]] auto loaders() -> AssetLoaderContext;

    AssetLibrary(AssetLibrary&&) noexcept;
    auto operator=(AssetLibrary&&) noexcept -> AssetLibrary&;
    ~AssetLibrary();

private:
    friend class AssetLoaderContext;
    class Impl;
    explicit AssetLibrary(std::unique_ptr<Impl> impl);

    std::unique_ptr<Impl> m_impl;
    AssetCache* m_cache;
    const assets::AssetStore* m_store;
    assets::ProjectStore* m_project; // Null for another store
};

/// @brief The development store of 'sources' (assets::ProjectStore): it scans the project's content/ folder, creating
///        sidecars for new sources, and the engine content, and imports on a miss into the import cache, whose entries
///        unused for long, or past the size limit, it deletes. The engine's launcher gives it as AppDesc::assetStore.
///        'importer' imports on a miss (assets::importer() from aegis.assets.importers) and outlives the store; null
///        for none, so only what the import cache holds loads.
/// @return ReadFailed if the sources cannot be scanned.
[[nodiscard]] auto openProjectStore(const AssetLibrary::Sources& sources, const assets::Importer* importer)
    -> std::expected<std::unique_ptr<assets::ProjectStore>, AssetLibraryError>;

/// @brief What makes a library's store from the folders the engine picked (AppDesc::assetStore): openProjectStore, or a
///        store that doesn't need them (a shipped game's pak) and ignores them.
using AssetStoreFactory = std::function<std::expected<std::unique_ptr<assets::AssetStore>, AssetLibraryError>(const AssetLibrary::Sources&)>;

/// @brief Where the cook (`<Name>-Cook`, docs/asset-system.md "Import cache and cooking") starts: every scene file
///        (`.scene`) of the project, the engine content (code loads it by constant, assets::engine) without its editor/
///        folder (assets for the editor alone, cooked only if another asset names them), and the project's assets that
///        'include' names by their paths in its content/ folder (the project file's cook.include: assets only code loads
///        by path), a folder meaning every asset under it. What 'exclude' names (cook.exclude, cookExcludes) is left out,
///        be it a scene or from a folder of 'include'; a file 'include' names itself stays. Sorted by ID, each once.
/// @return NotFound, naming every path of 'include' and 'exclude' that is neither an asset of the project nor a folder of
///         assets.
[[nodiscard]] auto cookRoots(const AssetLibrary& library, std::span<const std::string> include, std::span<const std::string> exclude)
    -> std::expected<std::vector<assets::AssetId>, AssetLibraryError>;

/// @brief Whether 'exclude', a list of files and folders of the project's content (a '/' at a folder's end is optional),
///        names the file 'path' or a folder it is in.
[[nodiscard]] auto cookExcludes(std::span<const std::string> exclude, std::string_view path) -> bool;

/// @brief The assets a cook puts into the pak: 'roots' and every asset reachable from them, sorted by ID. It follows the
///        AssetRef fields of the components and scripts of a scene file (its instances' overrides too), as 'types' (the
///        engine's and the game's) registers them, so a scene instance's scene and a game's own references count; a
///        material file's template and textures; a UI document's controls' AssetRef fields and their theme overrides'
///        fonts and textures; a theme's fonts and textures. A part of a model file takes the file, and a model file
///        takes every part and the external images it names. A model file is imported if the import cache lacks it, its
///        parts in parallel on the library's job system. A part its import gives that its sidecar lacks is recorded there
///        and in the database, as a load of the model does, so this may write into the project's sources. Needs no device.
/// @return Every failure, one per line, naming the asset and the file that references it: a reference no asset has
///         (NotFound), a file that cannot be read or parsed or a model that fails to import (ReadFailed), a material file
///         whose template ID names no material template or a parameter of it that its template cannot take, with its line
///         (InvalidValue, detail::materialFileParameter), a model whose
///         sidecar lacks parts and must not or cannot be written (ReadFailed: the engine content's, or one with hand
///         edits, FileSidecar). Then a line per sidecar it wrote all the same.
[[nodiscard]] auto collectCookSet(AssetLibrary& library, const reflect::TypeRegistry& types, std::span<const assets::AssetId> roots)
    -> std::expected<std::vector<assets::AssetId>, AssetLibraryError>;

/// @brief A model file's sidecar a cook wrote, since it lacked parts the model's import gives.
struct RecordedSidecar
{
    std::string file;               // The sidecar's path in the project's content/ folder
    std::vector<std::string> parts; // The keys of the parts it got
};

/// @brief "Recorded new parts in the sidecar '<file>': <parts>".
[[nodiscard]] auto describe(const RecordedSidecar& sidecar) -> std::string;

/// @brief What a cook has to tell besides its pak.
struct CookReport
{
    std::vector<RecordedSidecar> sidecars; // Changes in the project's sources, to commit
    std::vector<std::string> warnings;
};

/// @brief The pak of a cook, yet to be written, and the cook's report.
struct CookedPak
{
    assets::PakWriter pak;
    CookReport report;
};

/// @brief The pak 'pak' of what collectCookSet takes from 'roots', in a writer that has yet to write it
///        (assets::PakWriter::write), as the development store holds it: a model file's import cache entry with its
///        embedded images' texture blobs, a texture's or an environment's texture blob, an audio file's or a native
///        file's bytes, each foreign file with its sidecar, and a model's parts without blobs. It packs each asset as the walk visits it, so a model file loads once, and its load goes
///        before the next asset's. Imports what the import cache lacks. The same store and roots give the same pak,
///        a cook that recorded parts and the next one too: the pak holds the sidecars as the cook wrote them.
///        'exclude' is what cookRoots left out: a file it names that an asset still references is packed all the same, with
///        a warning in the report that names both, once per file; none for a file that a root is in.
/// @return Unsupported without the development store (AssetLibrary::projectStore); else every failure of the walk
///         (collectCookSet's) and of the packing (ReadFailed: an asset that cannot be imported, read or written), one
///         per line, naming the asset. The walk stops at an asset that cannot be written: the disk is full. ReadFailed
///         too if the pak's temporary file cannot be created.
[[nodiscard]] auto cookPak(AssetLibrary& library, const reflect::TypeRegistry& types, std::span<const assets::AssetId> roots,
    const std::filesystem::path& pak, std::span<const std::string> exclude = {}) -> std::expected<CookedPak, AssetLibraryError>;

/// @brief What the asset loaders of the GPU types (aegis.asset_library.gpu) need of an AssetLibrary besides its public
///        calls: its cache and store, the entries a load or an upload step finds, a model file's sidecar and the registration of
///        its parts, and the hooks a device gives the library. It refers to the library's state, which stays where it is
///        when the library moves, so a loader may keep it; it must not outlive the library. Main thread only, like the
///        library's slot writes (docs/adr/0014-main-thread-owns-the-device.md).
class AssetLoaderContext
{
public:
    using FileSidecar = aegis::FileSidecar;

    /// @brief What a device gives the library (install).
    struct Gpu
    {
        MaterialTemplates templates;
        /// @brief A new instance of the PBR template with the default material's look: what the fallback material
        ///        (the checker) starts from.
        std::function<std::shared_ptr<assets::Material>()> createDefaultMaterial;
        /// @brief Called once per update(): what it gives is asked before each upload whether the update may go on
        ///        (AssetCache::update's 'withinBudget'). Empty: no budget.
        std::function<std::function<bool()>()> beginUpdate;
        /// @brief Called before a reload swaps loaded assets, once per update() that publishes reloads (again for the
        ///        loaded parts a model's reload lacks, which fall back after the update) and once before the reloads
        ///        that swap at once: no frame may still draw what is swapped out (the device idles).
        std::function<void()> beforeReload;
    };

    explicit AssetLoaderContext(AssetLibrary::Impl& impl, AssetCache& cache) :
        m_impl{ &impl },
        m_cache{ &cache }
    {
    }

    /// @brief Gives the library what a device provides; replaces what an earlier call gave.
    auto install(Gpu gpu) -> void;

    [[nodiscard]] auto cache() const -> AssetCache& { return *m_cache; }
    /// @brief The library's store, which the loaders read their entries and imports from.
    [[nodiscard]] auto store() const -> const assets::AssetStore&;
    /// @brief The library's job system (the 'jobs' AssetLibrary::create took), or null.
    [[nodiscard]] auto jobs() const -> core::JobSystem*;

    /// @brief The entry of 'id' for an upload step, which finds it again: it fails with NotFound if the entry left the
    ///        database since the request.
    [[nodiscard]] auto uploadEntry(assets::AssetId id) const -> std::expected<assets::AssetEntry, AssetLibraryError>;
    /// @brief The main entry of the file 'id' if 'importer' imports it, or why it is none ('what' names the kind of
    ///        file): NotFound for an unknown ID, WrongType for a part or another importer's file.
    [[nodiscard]] auto fileEntry(assets::AssetId id, std::string_view importer, std::string_view what) const
        -> std::expected<assets::AssetEntry, AssetLibraryError>;
    /// @brief Whether 'entry' is the main asset of a .gltf, .glb or .obj file, which loads as a Model and as a Scene.
    [[nodiscard]] static auto isModelFile(const assets::AssetEntry& entry) -> bool;

    /// @brief The prepare step of a part of a model file (a mesh, a material or an embedded texture) as a T ('what'
    ///        names the kind of part): it requests its model, whose request reserves its parts' slots and whose upload
    ///        fills them, so the cache then gives the part's slot. A part the model's request does not reserve (its model
    ///        published already, or the part is of another type) gets an upload with no job that waits for the model and
    ///        takes the part it filled: while a reload runs, only a part its model's new load filled.
    /// @return NotFound for an unknown ID, WrongType for a file; the upload fails with NotFound for a part its model
    ///         did not fill, and with ReadFailed if the model failed.
    template<Asset T>
    auto requestPart(assets::AssetId id, std::string_view what) -> std::expected<AssetJob<T>, AssetLibraryError>
    {
        auto part = requestOwner(id, what);
        if (!part)
            return std::unexpected{ std::move(part.error()) };
        return AssetJob<T>{
            .upload = AssetUpload<T>{
                .request = [context = *this, owner = part->owner] { return context.requestModel(owner); },
                .upload = [context = *this, id, owner = part->owner, what = std::format("'{}' has no {} '{}'", part->path, what, part->key)]() -> Loaded<T> {
                    if (auto ref = context.m_cache->find<T>(id); ref && ref->state() == assets::AssetState::Ready && context.partFilled(id))
                        return ref->shared();
                    if (const auto model = context.m_cache->find<assets::Model>(owner); model && model->state() == assets::AssetState::Failed)
                        return makeError(AssetLibraryErrorCode::ReadFailed, std::format("its model failed to load: {}", model->slot()->message));
                    return makeError(AssetLibraryErrorCode::NotFound, what);
                },
            },
        };
    }

    /// @brief Reads the sidecar registerModelParts adds new parts to. It is rewritten only when it is in the exact
    ///        form assets::writeSidecar gives (line endings aside): comments, unknown keys and hand edits are never
    ///        lost, and an unreadable sidecar is never replaced by a fresh one.
    [[nodiscard]] auto fileSidecar(const assets::AssetEntry& entry) const -> FileSidecar;

    /// @brief Gives the parts of a freshly loaded model their IDs from the file's sidecar (new parts get new IDs,
    ///        recorded in it), fills their slots, and points the model's primitives at those slots. 'keys' already has
    ///        the embedded images' keys, 'imageKeys' (see assets::embeddedImageKeys); 'shape' is the import's
    ///        (detail::modelShape), which the parts' keys depend on.
    [[nodiscard]] auto registerModelParts(const assets::AssetEntry& entry, FileSidecar sidecar, assets::SubAssetKeys& keys,
        std::span<const std::string> imageKeys, const detail::ModelShape& shape, assets::Model& model) -> std::expected<void, assets::Error>;

    /// @brief Resolves the external images of the model file 'entry' to their textures' IDs (assets::resolveExternalImages).
    auto resolveExternalImages(const assets::AssetEntry& entry, assets::ModelData& model) const -> void;

    /// @brief The textures the external images of the model file 'entry' name, read from the store without importing
    ///        it (assets::externalTextures): what a model's request requests with it (AssetJob::early).
    [[nodiscard]] auto externalTextures(const assets::AssetEntry& entry) const -> std::vector<TypedAssetId>;

private:
    // A part of a model file, as requestOwner finds it.
    struct PartOwner
    {
        std::string path;      // Of its file
        std::string key;       // Of the part in it
        assets::AssetId owner; // The file's main asset, invalid if the database has none
    };
    // Requests the model file the part 'id' belongs to; the part, or why it is none ('what' names the kind of part).
    auto requestOwner(assets::AssetId id, std::string_view what) -> std::expected<PartOwner, AssetLibraryError>;
    // Requests the model 'owner' (none if invalid) and names it: what a part's upload waits for.
    auto requestModel(assets::AssetId owner) const -> std::vector<TypedAssetId>;
    // Whether a part's slot has its contents: always, but while a reload runs, only if its model's new load filled it.
    [[nodiscard]] auto partFilled(assets::AssetId id) const -> bool;

    AssetLibrary::Impl* m_impl;
    AssetCache* m_cache;
};
}
