export module aegis.asset_library;

import std;
import aegis.assets;
import aegis.core;
import aegis.reflect;
import aegis.rhi;
import aegis.serialize;
import aegis.world;

export import :asset_cache;
export import :error;
export import :material_file;
export import :model_parts;

export namespace aegis
{
/// @brief Reads the engine content's material templates (pbr.template and unlit.template in 'engineContent') with
///        their surface shaders' parameter blocks, which the build reflects into 'shaders'
///        (surfaces/<surface>.layout.json): what assets::DefaultAssets::create builds the default templates from.
/// @return The file that could not be read or parsed, and why (AssetLibraryErrorCode::ReadFailed).
[[nodiscard]] auto loadEngineTemplates(const std::filesystem::path& engineContent, const std::filesystem::path& shaders)
    -> std::expected<assets::EngineTemplates, AssetLibraryError>;

/// @brief What AssetLibrary::reload changed, or what AssetLibrary::takeReadied found ready.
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
/// Where an ID lives comes from the AssetDatabase (the project's assets and the engine content): foreign files
/// load through their importers, material (`.material`) and scene (`.scene`) files through aegis.serialize. Each asset
/// type loads through its asset loader in the library's AssetCache: the library registers the engine's types
/// (assets::Texture, assets::StaticMesh, assets::Material, assets::Environment, assets::Model, assets::AudioClip,
/// assets::CollisionMesh and serialize::Scene), a game registers its own (registerLoader). A load returns a ready or
/// failed AssetRef. A request returns at once: with a job system (Desc::jobs), an unknown asset comes back pending,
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
    /// @brief The folders the library reads.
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

    /// @brief Makes an environment from its equirectangular texture: the cube and its lighting maps, baked on the
    ///        GPU (render_passes::Ibl, in the render passes the library doesn't link). The message says why it failed.
    using EnvironmentBaker = std::function<std::expected<std::shared_ptr<assets::Environment>, std::string>(const assets::Texture& equirect)>;

    /// @brief What a library with a device is created from.
    struct Desc
    {
        rhi::Device& device;
        /// @brief Bakes the environments it loads (the engine creates it); empty: environment files fail to load and
        ///        get the black environment.
        EnvironmentBaker bakeEnvironment;
        Sources sources{ Sources::standard() };
        /// @brief Loads requested assets in the background and runs the parts of a model's import in parallel (the
        ///        engine's); null: a request loads at once and imports on the calling thread. The library waits for its
        ///        jobs still running when it goes, so 'jobs' must outlive it, or go first (which finishes every job, as
        ///        the engine's does).
        core::JobSystem* jobs{ nullptr };
        /// @brief The bytes update() uploads per call at most: it stops publishing requests once the uploads it queued
        ///        reach it (rhi::Device::queuedUploadBytes, the staging bytes, so it is the same on every machine), and
        ///        the rest go on in the next update. A model uploads part by part (assets::ModelUpload) and publishes
        ///        once its last part is done. A part larger than the budget still uploads whole, in an update of its
        ///        own if it comes first. waitForAssets() and a load ignore it. The default is the staging ring's size.
        std::uint64_t uploadBudget{ 64ull * 1024 * 1024 };
    };

    /// @brief Scans the sources and creates the default assets.
    /// @return ReadFailed if the sources cannot be scanned or the engine templates read, CreateFailed if the default
    ///         assets cannot be created.
    [[nodiscard]] static auto create(const Desc& desc) -> std::expected<AssetLibrary, AssetLibraryError>;

    /// @brief A library without a device, for code that needs no GPU asset (the unit tests): it scans 'sources' and
    ///        loads scene files, audio clips and the types registered with registerLoader as one with a device does.
    ///        The GPU types (assets::Texture, assets::StaticMesh, assets::Material, assets::Environment, assets::Model)
    ///        fail to load, with no fallback; defaults() is empty, so createMaterial and copyMaterial fail without a template, and
    ///        defaultEnvironment() has no maps. 'jobs' is Desc::jobs.
    /// @return ReadFailed if the sources cannot be scanned.
    [[nodiscard]] static auto create(const Sources& sources, core::JobSystem* jobs = nullptr) -> std::expected<AssetLibrary, AssetLibraryError>;

    /// @brief The ID of the asset made from a file of the project ('path' relative to the project's content/ folder,
    ///        with '/') and a sub-asset key ("" for the file's main asset).
    [[nodiscard]] auto find(std::string_view path, std::string_view key = {}) const -> std::optional<assets::AssetId>;

    /// @brief Like find, for code that reports a missing asset instead of skipping it.
    /// @return NotFound, naming the path and key, for an unknown path.
    [[nodiscard]] auto id(std::string_view path, std::string_view key = {}) const -> std::expected<assets::AssetId, AssetLibraryError>;

    /// @brief The asset 'id' names, loaded on first use by the asset loader of T: assets::Texture, assets::StaticMesh,
    ///        assets::Material (a part of a model file, or a material file), assets::Environment, assets::Model,
    ///        assets::AudioClip, assets::CollisionMesh (a mesh part's triangles on the CPU, by the part's ID, with or
    ///        without a device), or a type registered with registerLoader. A serialize::Scene loads only through
    ///        instantiateScene and resolve, which name the types its components need. A T without a loader fails.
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
    ///        holds any more (AssetCache::update); takeReadied then reports what published. With a device it uploads
    ///        no more than Desc::uploadBudget per call, resuming a model's upload where the last call stopped. The
    ///        engine calls it at the frame's safe point.
    auto update() -> void;

    /// @brief Publishes every request, waiting for their jobs, regardless of the upload budget: what a headless run
    ///        does after loading its scene.
    auto waitForAssets() -> void { m_cache->waitForAll(); }

    /// @brief How many requests have not published yet.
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
    ///        saved under a new name), to the database, or reads it again if it was there.
    /// @return The ID of its main asset, or why the file is no asset (ReadFailed, with assets::AssetDatabase::addFile's error).
    [[nodiscard]] auto addFile(std::string_view path) -> std::expected<assets::AssetId, AssetLibraryError>;

    /// @brief Reads the scene file 'scene' (or a model file's scene, see below) and creates its entities in 'world'
    ///        with the IDs the file gives them (a world's root scene keeps its local IDs). 'types' names the components and scripts the file may
    ///        hold. The assets a MeshRenderer or Sky names are requested before the component joins its entity (see
    ///        resolve); waitForAssets() then waits for them. A Sky without an environment gets
    ///        defaultEnvironment(); a mesh renderer without a mesh or material is not drawn. The scenes its
    ///        SceneInstance components name are instantiated under their holders (see the overload below); a model
    ///        file's is requested, and its holder gets its entities once it has published. A model file as 'scene'
    ///        itself loads at once.
    /// @return Why the scene could not be read or instantiated (the file and line); 'world' is then unchanged.
    ///         NotFound or WrongType if 'scene' names no scene file, ReadFailed if it cannot be read or parsed,
    ///         InstantiateFailed if its entities cannot be created.
    [[nodiscard]] auto instantiateScene(world::World& world, const reflect::TypeRegistry& types, assets::AssetId scene)
        -> std::expected<void, AssetLibraryError>;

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
    [[nodiscard]] auto instantiateScene(world::World& world, const reflect::TypeRegistry& types, assets::AssetId scene, world::Entity parent,
        std::uint64_t holderId = 0) -> std::expected<world::Entity, AssetLibraryError>;

    /// @brief Requests the asset references of 'component', an instance of 'type', that are IDs without a slot: what
    ///        instantiateScene does to each component and script it reads. Every AssetRef field of the type, a member's
    ///        or a property's, is requested through the asset loader of its asset type (a SceneInstance's scene file is read
    ///        against 'types'); a field of a type without a loader keeps its ID without a slot and is logged. A Sky
    ///        without an environment gets defaultEnvironment(). The editor calls it after assigning an asset by ID.
    void resolve(const reflect::TypeInfo& type, void* component, const reflect::TypeRegistry& types);

    /// @brief Registers an asset made at run time under a new ID, so it can be referenced like a loaded one.
    ///        It is not in the database: nothing finds it by path and a scene file could not load it again.
    template<Asset T>
    auto add(std::shared_ptr<T> asset) -> assets::AssetRef<T>
    {
        return m_cache->fill<T>(assets::AssetId::generate(), std::move(asset));
    }

    /// @brief A new instance of 'materialTemplate' (by default the PBR template).
    /// @return CreateFailed if there is no template: none given, in a library without a device (no defaults()).
    [[nodiscard]] auto createMaterial(std::shared_ptr<const assets::MaterialTemplate> materialTemplate = nullptr)
        -> std::expected<assets::AssetRef<assets::Material>, AssetLibraryError>;

    /// @brief A copy of 'material' (its template and parameters) under a new ID, for an object that changes
    ///        its material without changing the shared one. A null 'material' gives a new PBR material.
    /// @return CreateFailed if 'material' is null in a library without a device (createMaterial).
    [[nodiscard]] auto copyMaterial(const assets::AssetRef<assets::Material>& material)
        -> std::expected<assets::AssetRef<assets::Material>, AssetLibraryError>;

    /// @brief Gives the loaded material file 'material' the parameters, alpha mode and cull mode of 'file' (the editor's
    ///        edited copy of it), loading it first if needed: the parameters 'file' leaves out take the template's
    ///        default again. Every user of the material sees the change; the file on disk is not written.
    /// @return NotFound or WrongType if 'material' names no material file, ReadFailed if it failed to load (its
    ///         fallback is shared, so it stays as it is), InvalidValue if 'file' names another template or a value the
    ///         template does not take; the material is unchanged then.
    [[nodiscard]] auto applyMaterialFile(assets::AssetId material, const serialize::MaterialFile& file) -> std::expected<void, AssetLibraryError>;

    /// @brief Scans the asset folders again, picking up files added, changed or removed since (new sources get
    ///        sidecars). Assets already loaded stay as they are until reload is given the changes; on failure the
    ///        database is unchanged. Cheap enough to poll (assets::AssetDatabase::rescan).
    /// @return The sources changed, added or removed since the last scan.
    [[nodiscard]] auto rescan() -> std::expected<assets::SourceChanges, AssetLibraryError>;

    /// @brief Begins a rescan whose walk of the asset folders (assets::AssetDatabase::walk) runs as a job of the
    ///        library's job system (on the calling thread without one), so a poll costs the main thread only
    ///        finishRescan. Does nothing while one is pending.
    auto beginRescan() -> void;

    /// @brief Whether a rescan that beginRescan began waits for finishRescan.
    [[nodiscard]] auto rescanPending() const -> bool;

    /// @brief Takes the rescan that beginRescan began into the database once its walk is done, as rescan does (the
    ///        sidecars it writes, the files it reads and its result), on the calling thread.
    /// @return None while the walk runs or with no rescan pending. A walk that began before a write to the database
    ///         (addFile, a model's new parts) may miss that write, so it is dropped and begun again: none then too.
    [[nodiscard]] auto finishRescan() -> std::optional<std::expected<assets::SourceChanges, AssetLibraryError>>;

    /// @brief Hot reload: gives the loaded assets of the sources in 'changes' (from rescan) their new contents, through
    ///        each asset type's loader (AssetCache::reload), so every reference sees them. A changed source is imported
    ///        again through the import cache. A model file's loaded parts get the parts of the new import that have their
    ///        sub-asset keys; a part the file no longer has, a removed source and a source that fails to import fall
    ///        back to engine content with one warning each, and come back with their IDs once restored. A texture keeps
    ///        its object and its descriptors (assets::Texture::adopt), so the materials that hold it need no update; a
    ///        mesh or material gets a new object (see ReloadResult::resync). A source with nothing loaded only updates the
    ///        index. A changed file that is no asset (a glTF's `.bin`) reloads the loaded models whose import read it, as
    ///        the import cache's manifests list them; a moved source keeps its slots as they are (its IDs stay) and
    ///        reloads only if it changed too. Call it at the frame's safe point: it waits for the device to idle first, and old GPU objects are
    ///        freed once their last user lets go (deferred). A model file's scene (its node tree) is not read again, so
    ///        new instances of it keep the old tree, and placed scenes are not updated entity by entity.
    auto reload(const assets::SourceChanges& changes) -> ReloadResult;

    /// @brief Releases the assets that only the library still holds (AssetCache::collect): their slots go, and their
    ///        GPU objects are freed once their last user lets go (deferred), so call it once what referenced them is gone
    ///        (Engine::newScene, after the old world is reset). The library's own references go first when nothing
    ///        else uses them (the fallback material); defaultEnvironment() and the default assets (defaults()) stay.
    ///        A collected ID loads again on its next load, under the same ID.
    /// @return How many slots it erased.
    auto collect() -> std::size_t;

    /// @brief How many asset slots the library holds, of every asset type (AssetCache::slotCount).
    [[nodiscard]] auto slotCount() const -> std::size_t { return m_cache->slotCount(); }
    /// @brief How many asset slots are Pending (AssetCache::pendingCount): none after waitForAssets(), but for reserved
    ///        slots nothing filled.
    [[nodiscard]] auto pendingCount() const -> std::size_t { return m_cache->pendingCount(); }

    [[nodiscard]] auto defaults() const -> const assets::DefaultAssets& { return *m_defaults; }
    [[nodiscard]] auto database() const -> const assets::AssetDatabase& { return *m_database; }
    [[nodiscard]] auto importCache() const -> const assets::ImportCache& { return *m_importCache; }

    /// @brief A black sky; scenes replace it with an environment loaded by ID. Its slot is never collected.
    [[nodiscard]] auto defaultEnvironment() -> assets::AssetRef<assets::Environment>;

    AssetLibrary(AssetLibrary&&) noexcept;
    auto operator=(AssetLibrary&&) noexcept -> AssetLibrary&;
    ~AssetLibrary();

private:
    class Impl;
    explicit AssetLibrary(std::unique_ptr<Impl> impl);

    std::unique_ptr<Impl> m_impl;
    AssetCache* m_cache;
    const assets::DefaultAssets* m_defaults;
    const assets::AssetDatabase* m_database;
    const assets::ImportCache* m_importCache;
};
}
