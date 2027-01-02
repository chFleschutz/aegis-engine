module;

#include <cassert>

export module aegis.asset_library:asset_cache;

import std;
import aegis.assets.data;
import aegis.core;
import :error;
import :load_queue;
import :typed_asset_id;

namespace aegis
{
template<Asset T>
class TypedPendingLoad;
}

export namespace aegis
{
/// @brief What a loader's load or upload step gives: the asset, or why it failed. The cache turns the error into text
///        once (describe), for the failed slot's message and the log.
template<class T>
using Loaded = std::expected<std::shared_ptr<T>, AssetLibraryError>;

/// @brief The main thread's part of a background load (AssetJob::run gives it, or AssetJob::upload is it): what
///        publishes the asset.
template<class T>
struct AssetUpload
{
    /// @brief Runs on the main thread once the job finished, before 'upload': requests the assets the upload takes (a
    ///        model's external textures) and names them; the upload waits until they have published. Empty for none.
    std::function<std::vector<TypedAssetId>()> request;
    /// @brief Uploads the next part of a large asset (a model's mesh, texture or material) on the main thread, before
    ///        'upload': an update with a budget (AssetCache::update) calls it while the budget lasts, resuming in the
    ///        next update, until it returns true (no part left, or one failed, which 'upload' then returns). 'upload'
    ///        uploads the parts left itself, so an update without a budget, or a load that waits, skips this step.
    ///        Empty: 'upload' is one part.
    std::function<bool()> stage;
    /// @brief Whether 'upload' can run now without waiting (for GPU work that 'stage' started: an environment's bake),
    ///        asked on the main thread before each part and before the upload: an update (AssetCache::update) skips the
    ///        request while it says no, as one that waits for the assets 'request' named, and goes on with the rest. A
    ///        load, a reload, and the requests a load finishes don't ask: 'upload' then waits itself. Empty: always ready.
    std::function<bool()> ready;
    /// @brief Makes the asset on the main thread at the safe point (AssetCache::update): its GPU objects and the
    ///        bookkeeping. The database may have changed since the request: it finds what it needs again by ID.
    std::function<Loaded<T>()> upload;
};

/// @brief A background load of one asset, as an asset loader's prepare step starts it.
template<class T>
struct AssetJob
{
    /// @brief The CPU work (reading the import cache, decoding), run as a job on a worker on copies of what the
    ///        prepare step read. It must not call the device or touch a slot, the asset database or the profiler
    ///        (docs/adr/0014-main-thread-owns-the-device.md). Empty: the request starts no job (see AssetLoader::prepare).
    std::function<std::expected<AssetUpload<T>, AssetLibraryError>()> run;
    /// @brief The upload of a request with no CPU work (a model file's scene, built from its model), instead of 'run':
    ///        the request starts no job and its upload waits in the queue as if a job had given it. At most one of 'run'
    ///        and 'upload' is set.
    std::optional<AssetUpload<T>> upload;
    /// @brief Other slots, reserved pending by the prepare step, that the upload fills (a model's parts). Those it
    ///        leaves pending fail with their loader's fallback once it published.
    std::vector<TypedAssetId> fills;
    /// @brief Assets the upload will wait for that the prepare step knows before the job runs (a model's external
    ///        textures, which its request step names once its import is done): the cache requests them right after it
    ///        queues the job, so they load beside it and take room among the loads in flight behind it (a load or a
    ///        reload requests them before it runs the job). The load holds them until it publishes or is dropped.
    std::vector<TypedAssetId> early;
};

/// @brief The asset loader of the asset type T: how an AssetCache makes an asset of it from its ID, and what a
///        failed one holds instead.
template<class T>
struct AssetLoader
{
    /// @brief Makes the asset 'id' names on the calling thread, or says why it cannot (makeError, with the cause and
    ///        the file's path in the message), for a type without a prepare step, or an ID its prepare step gives no
    ///        work for (a scene file). It may load other assets, and fill the slots of parts it makes along the way
    ///        (AssetCache::fill).
    std::function<Loaded<T>(assets::AssetId id)> load;
    /// @brief Starts a load of 'id', on the main thread: it reads what the job needs (copies of database entries), may
    ///        request or reserve other assets, and gives the job, or why 'id' cannot load (a failed slot with the
    ///        fallback). A request (AssetCache::request) runs the job on a worker and publishes it later; a load or a
    ///        reload runs the same steps at once, the job on the calling thread. A job without a run or upload step starts
    ///        nothing: 'id' gets the slot the prepare step reserved (a part, which its model's request reserves and its
    ///        upload fills), and otherwise loads through 'load'. Empty: every load goes through 'load'.
    std::function<std::expected<AssetJob<T>, AssetLibraryError>(assets::AssetId id)> prepare;
    /// @brief What a failed load of 'id' holds instead (engine content, so a broken reference still draws); empty or
    ///        returning null for none.
    std::function<std::shared_ptr<T>(assets::AssetId id)> fallback;
    /// @brief Whether a failure is logged, once, when the cache keeps it (its slot is filled). Off for a type whose
    ///        failures the caller returns as an error instead.
    bool logFailures{ true };
    /// @brief Whether a reload (AssetCache::reload, requestReload) loads a slot of this type again. Off for a type
    ///        whose loaded objects stay as they are when their source changes (a scene: its instances are placed); a
    ///        failed slot of it still loads again through AssetCache::retryFailed, without the hook of
    ///        AssetCache::setBeforeReload, so nothing a frame in flight draws may depend on such a slot.
    bool reloads{ true };
    /// @brief How a reload (AssetCache::reload) gives a loaded asset its new contents, for a type whose users hold the
    ///        object itself instead of its slot (a material holds a texture's descriptor): it updates 'loaded' from
    ///        'fresh', a new load of it, or for a reload that failed from an object of the fallback it makes itself (a null
    ///        'fresh'; the loader's fallback is shared, so its contents are not taken). A slot that holds the fallback (a
    ///        failed first load) gets the new object instead. Empty: the slot gets the new object (or the fallback),
    ///        which its users see through their references.
    std::function<std::expected<void, AssetLibraryError>(T& loaded, std::shared_ptr<T> fresh)> update;
};

/// @brief A slot that left Pending after its users got it (AssetCache::takeReadied), or that a reload gave new contents
///        (AssetCache::takeReloaded).
struct ReadiedAsset
{
    assets::AssetId id;
    std::string_view assetType; // assets::AssetTypeName<T>::value of the slot's type
};

/// @brief What AssetCache::requestReload did with the slots of an ID, by the names of their asset types.
struct ReloadRequest
{
    std::vector<std::string_view> reloaded;  // Reloaded at once, as AssetCache::reload does
    std::vector<std::string_view> requested; // Reloading in the background, until an update publishes them
};

/// @brief The loaded assets of every asset type, one slot per type and ID, and the asset loader of each type, by
///        the asset type's name. Needs no device: AssetLibrary registers its loaders for the engine's types, a game
///        registers its own.
///
/// Loading an ID twice returns the same slot. A failed load is filled too, with its loader's fallback, so it fails
/// once; only a load that could not run (a type without a loader) is not kept. Loading the same ID as two types (a
/// model file as a Model and as a Scene) gives two slots. A reload loads an ID again into the slots it has, so every
/// reference sees the new contents (hot reload).
///
/// A slot can also be reserved before its asset exists (reserve): it stays Pending until a fill (or a failure) outside
/// a load of its own ID gives it the asset, and the cache records that it left Pending for takeReadied, so the users
/// that skipped it meanwhile look again.
///
/// A request (request) returns at once: with a job system, an unknown ID gets a Pending slot and its loader's prepare
/// step starts a job that does the CPU work on a worker; update() publishes the finished jobs at the frame's safe
/// point. A load is a request that finishes at once: it runs the same steps, its job on the calling thread. A load of
/// an ID whose job is in flight waits for that job and publishes it at once.
///
/// A reload in the background (requestReload) is a request of a slot that is ready or failed: the slot keeps what it
/// holds until update() publishes the reload, which gives it the new contents as a reload at once (reload) does.
///
/// Slots are strong: a loaded asset stays until collect() erases the slots nothing outside the cache holds (a scene
/// switch calls it), and loading a collected ID again loads it anew under the same ID.
///
/// Only the thread that created the cache writes its slots (a load, fill or reload): the main thread, which publishes
/// what workers made at the safe point. A debug build asserts it (docs/adr/0014-main-thread-owns-the-device.md).
class AssetCache
{
public:
    /// @brief A cache whose requests load in the background on 'jobs'; null: a request is a load. At most
    ///        'loadsInFlight' requests run their jobs or wait to upload at once (0: twice the job system's workers); the
    ///        rest wait Queued, in request order. The destructor waits for the jobs still running, so 'jobs' must outlive
    ///        the cache, or go first (which finishes every job).
    explicit AssetCache(core::JobSystem* jobs = nullptr, std::size_t loadsInFlight = 0) :
        m_queue{ *this, jobs, loadsInFlight }
    {
    }
    ~AssetCache() = default;

    // The requests in flight publish into this cache
    AssetCache(const AssetCache&) = delete;
    auto operator=(const AssetCache&) -> AssetCache& = delete;
    AssetCache(AssetCache&&) = delete;
    auto operator=(AssetCache&&) -> AssetCache& = delete;

    /// @brief Registers how assets of the type T load.
    /// @return AlreadyRegistered if T, or another C++ type of the same asset type name, has a loader; nothing changes then.
    template<Asset T>
    [[nodiscard]] auto registerLoader(AssetLoader<T> loader) -> std::expected<void, AssetLibraryError>
    {
        auto& entry = typeEntry<T>();
        if (auto taken = claimName(assets::AssetTypeName<T>::value, typeid(T*), entry.loader != nullptr); !taken)
            return std::unexpected{ std::move(taken.error()) };
        entry.loader = std::make_shared<const AssetLoader<T>>(std::move(loader));
        entry.reload = [](AssetCache& cache, assets::AssetId id, bool log, bool background) { return cache.reloadAs<T>(id, log, background); };
        return {};
    }

    /// @brief Makes T known by its asset type name without a loader, so loadSlot and requestSlot give a failed slot of
    ///        it (as load<T> does) instead of none until a loader is registered.
    template<Asset T>
    auto declare() -> void
    {
        (void)typeEntry<T>();
    }

    /// @brief Whether a load in flight fills a slot of 'id', of any asset type (its own, or a part it fills), a reload
    ///        in the background included.
    [[nodiscard]] auto inFlight(assets::AssetId id) const -> bool { return m_queue.fills(id); }

    /// @brief Whether any asset type has a slot of 'id' that is ready or failed, or a load in flight fills a slot of
    ///        'id' (its own, or a part it fills): what a reload of it would touch.
    [[nodiscard]] auto loaded(assets::AssetId id) const -> bool
    {
        if (m_queue.fills(id))
            return true;
        return std::ranges::any_of(m_types, [id](const auto& type) {
            const auto slot = type.second.slots.find(id);
            return slot != type.second.slots.end() && !type.second.pending(slot->second.get());
        });
    }

    /// @brief Loads 'id' again for every asset type that has a slot of it, ready or failed, through the type's loader,
    ///        and gives that slot the new contents: the new object, or the loaded one updated by the loader's update
    ///        hook. A failed load gives the slot the loader's fallback (or, with an update hook, updates the loaded object
    ///        to it) and logs it, like a first load (unless 'logFailures' is false: a part whose owner's failure was
    ///        logged). A job of 'id' in flight is waited for and published first; a reload of it in the background
    ///        (requestReload) is superseded: it publishes nothing. A type whose loader does not reload
    ///        (AssetLoader::reloads), or a pending slot that no job fills, is skipped. The hook setBeforeReload gave
    ///        runs first. takeReloaded reports the slots.
    /// @return The names of the asset types it reloaded 'id' as.
    auto reload(assets::AssetId id, bool logFailures = true) -> std::vector<std::string_view>
    {
        return reloadTypes(id, logFailures, false).reloaded;
    }

    /// @brief reload of 'id' as the type T only.
    /// @return Whether it reloaded it: false if T has no slot of 'id', or a pending one, or its loader does not reload.
    template<Asset T>
    auto reload(assets::AssetId id, bool logFailures = true) -> bool
    {
        return reloadAs<T>(id, logFailures, false) == Reload::Done;
    }

    /// @brief reload in the background: for each asset type whose loader has a prepare step, with a job system, it
    ///        returns at once, and the reload is a request of the slot (see request) that keeps it as it is, ready or
    ///        failed, until update() publishes it: that gives the slot its new contents as reload does, the parts its
    ///        upload fills included, and takeReloaded then reports it. The prepare step runs here; a failure of it
    ///        publishes in the same order. A newer reload of the slot, or one at once, supersedes it: it publishes
    ///        nothing and is dropped once its job is done. A reload of a pending slot that a request in flight fills
    ///        publishes after that request; another pending slot is skipped. It is dropped as a request is once nothing
    ///        outside the cache holds its slot, its asset or the parts it reloads. The other types reload at once
    ///        (reload). A type whose loader does not reload is skipped, its failed slots too (see retryFailed).
    auto requestReload(assets::AssetId id, bool logFailures = true) -> ReloadRequest
    {
        return reloadTypes(id, logFailures, true);
    }

    /// @brief requestReload of 'id' as the type T only.
    /// @return Whether it reloaded it or requested its reload: false if T has no slot of 'id', or a pending one no
    ///         request fills, or its loader does not reload.
    template<Asset T>
    auto requestReload(assets::AssetId id, bool logFailures = true) -> bool
    {
        return reloadAs<T>(id, logFailures, true) != Reload::Skipped;
    }

    /// @brief requestReload of 'id' as the type T only if its slot is failed, also for a T whose loader does not reload
    ///        (AssetLoader::reloads): an asset that failed loads once its source is fixed, into the slot its users hold,
    ///        and a ready or pending one stays as it is. A load that fails again leaves the slot failed, with the new
    ///        message.
    /// @return Whether it reloaded it or requested its reload.
    template<Asset T>
    auto retryFailed(assets::AssetId id) -> bool
    {
        const auto ref = find<T>(id);
        return ref && ref->state() == assets::AssetState::Failed && reloadAs<T>(id, true, true, true) != Reload::Skipped;
    }

    /// @brief The slots that a reload gave new contents (or its fallback) since the last call, in that order: at once
    ///        (reload) or as update() published it (requestReload). An ID reloaded as two types is listed for each.
    auto takeReloaded() -> std::vector<ReadiedAsset>
    {
        m_mainThread.assertSameThread();
        return std::exchange(m_reloaded, {});
    }

    /// @brief What runs before a reload gives a loaded slot its new contents: no frame may still draw what is swapped
    ///        out (the device idles). It runs once until the end of the next update() (or waitForAll), then again
    ///        before the next reload, so an update that publishes many reloads runs it once. A host that draws frames
    ///        calls update() once per frame, or reloads after the first between frames skip it.
    auto setBeforeReload(std::function<void()> hook) -> void { m_beforeReload = std::move(hook); }

    /// @brief Whether the type T has a loader.
    template<Asset T>
    [[nodiscard]] auto hasLoader() const -> bool
    {
        const auto it = m_types.find(typeid(T*));
        return it != m_types.end() && it->second.loader;
    }

    /// @brief The asset 'id' names as a T, loaded by T's loader on first use: a request that finishes at once, its job
    ///        run on the calling thread, the assets its upload waits for finished first, and its upload with no budget.
    ///        A failed load fills a failed slot with the loader's fallback, if any. A T without a loader gives a
    ///        failed reference of its own, with no fallback, that the cache does not keep. A slot
    ///        that a job in flight fills (of 'id', or of the model 'id' is a part of) is waited for and published at
    ///        once, out of the requests' order. What the load logs is about 'id' (log::SubjectScope), as is what a
    ///        reload logs.
    template<Asset T>
    auto load(assets::AssetId id) -> assets::AssetRef<T>
    {
        if (auto pending = m_queue.filler(TypedAssetId::of<T>(id)))
            m_queue.finish(pending);
        if (auto ref = find<T>(id))
            return *ref;
        const log::SubjectScope subject{ log::Subject::asset(id.value) }; // What the loader and its failure log is about
        const auto loader = std::static_pointer_cast<const AssetLoader<T>>(typeEntry<T>().loader);
        if (!loader || (!loader->load && !loader->prepare))
            return notLoaded<T>(id, { .code = AssetLibraryErrorCode::Unsupported, .message = std::format("no asset loader for the asset type '{}'", assets::AssetTypeName<T>::value) }, true);

        const Loading loading{ *this, TypedAssetId::of<T>(id) };
        if (!loader->prepare)
            return loadStep<T>(id, *loader);
        auto job = loader->prepare(id);
        if (auto ref = find<T>(id))
        {
            // Reserved by the prepare step: a part, which the request of its model fills
            if (auto pending = m_queue.filler(TypedAssetId::of<T>(id)))
                m_queue.finish(pending);
            return *ref;
        }
        if (!job)
            return failLoad<T>(id, *loader, job.error());
        if (!job->run && !job->upload)
            return loadStep<T>(id, *loader);
        // Before its job runs here, so they load on the workers meanwhile
        auto early = requestEarly(job->early);
        const auto pending = pendingLoad<T>(id, loader, std::move(*job), true, false);
        pending->early = std::move(early);
        m_queue.push(pending);
        m_queue.finish(pending);
        return assets::AssetRef<T>{ id, slotOf<T>(id) };
    }

    /// @brief Requests the asset 'id' names as a T: returns at once. A known ID gives its slot as it is. An unknown one,
    ///        with a job system and a loader with a prepare step, gets a Pending slot, and the prepare step's job runs on a
    ///        worker (one per type and ID) once fewer than the cache's loads in flight run or wait to upload (Queued until
    ///        then), or its upload waits without a job (AssetJob::upload); update() publishes it.
    ///        A prepare step that fails gives a failed slot, with the fallback. Without a job system or a prepare step, it
    ///        is load.
    template<Asset T>
    auto request(assets::AssetId id) -> assets::AssetRef<T>
    {
        m_mainThread.assertSameThread();
        if (auto ref = find<T>(id))
            return *ref;
        const auto loader = std::static_pointer_cast<const AssetLoader<T>>(typeEntry<T>().loader);
        if (!m_queue.jobs() || !loader || !loader->prepare)
            return load<T>(id);
        const log::SubjectScope subject{ log::Subject::asset(id.value) };
        auto job = loader->prepare(id);
        if (auto ref = find<T>(id))
            return *ref; // Reserved by the prepare step: a part, which its model's upload fills
        if (!job)
            return failLoad<T>(id, *loader, job.error());
        if (!job->run && !job->upload)
        {
            const Loading loading{ *this, TypedAssetId::of<T>(id) };
            return loadStep<T>(id, *loader);
        }
        const auto early = std::move(job->early);
        const auto pending = pendingLoad<T>(id, loader, std::move(*job), false, false);
        m_queue.push(pending);
        pending->early = requestEarly(early); // Behind it in the queue
        return assets::AssetRef<T>{ id, slotOf<T>(id) };
    }

    /// @brief The frame's safe point for requests: publishes the jobs that finished, in the order they were requested,
    ///        once the assets their uploads wait for (AssetUpload::request) have published and their uploads are ready
    ///        (AssetUpload::ready); it goes on with the rest meanwhile. A finished job whose slots
    ///        nothing outside the cache holds any more is dropped instead: it uploads nothing and its pending slots are
    ///        erased, so a later request starts a fresh load. The published slots are reported by takeReadied, the
    ///        published reloads (requestReload) by takeReloaded; a superseded reload is dropped once its job is done.
    ///
    ///        A queued request nothing outside the cache holds is dropped before its job ran. Once the update is through, it
    ///        starts the queued requests' jobs while there is room among the loads in flight.
    ///
    ///        'withinBudget', if given, is asked before each upload and before each part of one (AssetUpload::stage):
    ///        once it says no, the update uploads nothing more (it still drops), and the jobs left, a partly uploaded one
    ///        included, go on in the next update. An upload whose last part is done publishes at once, so its slots
    ///        leave Pending together.
    /// @return How many jobs it published or dropped.
    auto update(const std::function<bool()>& withinBudget = {}) -> std::size_t;

    /// @brief Runs update() until no job is in flight, helping run the jobs meanwhile.
    auto waitForAll() -> void;

    /// @brief How many requested loads have not published yet, queued ones and reloads included.
    [[nodiscard]] auto jobsInFlight() const -> std::size_t { return m_queue.size(); }

    /// @brief How many requests may run their jobs or wait to upload at once (see the constructor).
    [[nodiscard]] auto loadsInFlight() const -> std::size_t { return m_queue.loadsInFlight(); }

    /// @brief request for the asset type named 'assetType', known only at run time (see loadSlot).
    /// @return Null for a type the cache never saw.
    auto requestSlot(std::string_view assetType, assets::AssetId id) -> std::shared_ptr<void>
    {
        const auto entry = std::ranges::find(m_types, assetType, [](const auto& type) { return type.second.name; });
        if (entry == m_types.end() || !entry->second.request)
            return nullptr;
        return entry->second.request(*this, id);
    }

    /// @brief The slot of 'id' as a T, whatever its state; one it doesn't have yet is created Pending, for an asset that
    ///        becomes ready later (a fill, or a load that finishes later). A load of 'id' then returns this slot as it is.
    template<Asset T>
    auto reserve(assets::AssetId id) -> assets::AssetRef<T>
    {
        return assets::AssetRef<T>{ id, slotOf<T>(id) };
    }

    /// @brief The slots that left Pending through a fill or a failure outside a load of their own ID since the last
    ///        call, in that order: the assets whose users skipped them while they were pending. An ID that left Pending
    ///        as two types is listed for each.
    auto takeReadied() -> std::vector<ReadiedAsset>
    {
        m_mainThread.assertSameThread();
        return std::exchange(m_readied, {});
    }

    /// @brief load for the asset type named 'assetType', known only at run time (a reflected AssetRef field's,
    ///        reflect::FieldInfo::assetType): the slot of the reference load<T> returns, type-erased (an AssetSlot<T>).
    /// @return Null for a type the cache never saw (no loader, load or fill of it), for which it can make no AssetSlot<T>.
    auto loadSlot(std::string_view assetType, assets::AssetId id) -> std::shared_ptr<void>
    {
        const auto entry = std::ranges::find(m_types, assetType, [](const auto& type) { return type.second.name; });
        if (entry == m_types.end() || !entry->second.load)
            return nullptr;
        return entry->second.load(*this, id);
    }

    /// @brief The slot of 'id' as a T, if it was loaded, failed, filled or reserved.
    template<Asset T>
    [[nodiscard]] auto find(assets::AssetId id) const -> std::optional<assets::AssetRef<T>>
    {
        const auto type = m_types.find(typeid(T*));
        if (type == m_types.end())
            return std::nullopt;
        const auto slot = type->second.slots.find(id);
        if (slot == type->second.slots.end())
            return std::nullopt;
        return assets::AssetRef<T>{ id, std::static_pointer_cast<assets::AssetSlot<T>>(slot->second) };
    }

    /// @brief Puts 'value' in the slot of 'id' as a T, ready: an asset made at run time, or a part a loader made
    ///        (a model's meshes), or one that became ready later. A slot that exists keeps its references and gets the new
    ///        value. A pending (reserved) slot filled outside a load of 'id' is recorded for takeReadied.
    template<Asset T>
    auto fill(assets::AssetId id, std::shared_ptr<T> value) -> assets::AssetRef<T>
    {
        recordReadied<T>(id);
        const auto slot = slotOf<T>(id);
        slot->state = assets::AssetState::Ready;
        slot->value = std::move(value);
        slot->message.clear();
        slot->missing = false;
        return assets::AssetRef<T>{ id, slot };
    }

    /// @brief Erases the slots, of every asset type, that nothing outside the cache holds, and repeats until none is
    ///        left: the assets they hold are freed once their last user lets go, and the slots they held (a model's
    ///        meshes) may go in the next round. A slot is kept while a reference holds it, and a ready one also while
    ///        anything else holds its asset (a texture that a kept material holds), so a later load of its ID does
    ///        not make a second copy and a reload still reaches it. A failed slot's asset is its loader's shared
    ///        fallback, which keeps it no longer than its references do.
    /// @return How many slots it erased.
    auto collect() -> std::size_t
    {
        m_mainThread.assertSameThread();
        std::size_t erased = 0;
        for (std::size_t round = 1; round != 0;)
        {
            round = 0;
            for (auto& [index, type] : m_types)
            {
                round += std::erase_if(type.slots, [&type](const auto& slot) {
                    return slot.second.use_count() == 1 && !type.valueHeld(slot.second.get());
                });
            }
            erased += round;
        }
        return erased;
    }

    /// @brief How many slots the cache holds, of every asset type: what collect() erases from.
    [[nodiscard]] auto slotCount() const -> std::size_t
    {
        std::size_t count = 0;
        for (const auto& [index, type] : m_types)
            count += type.slots.size();
        return count;
    }

    /// @brief How many slots are Pending, of every asset type: requests in flight, the parts they reserved and reserved
    ///        slots not filled yet.
    [[nodiscard]] auto pendingCount() const -> std::size_t
    {
        std::size_t count = 0;
        for (const auto& [index, type] : m_types)
            count += static_cast<std::size_t>(std::ranges::count_if(type.slots, [&type](const auto& slot) { return type.pending(slot.second.get()); }));
        return count;
    }

private:
    // What reloadAs did with a slot.
    enum class Reload
    {
        Skipped,   // Nothing: no slot, a pending one no request fills, or a loader that does not reload
        Done,      // Reloaded at once
        Requested, // Reloading in the background
    };

    struct TypeEntry
    {
        std::shared_ptr<const void> loader;                                        // An AssetLoader<T>, or null
        std::unordered_map<assets::AssetId, std::shared_ptr<void>> slots;          // AssetSlot<T>s
        std::string_view name;                                                     // assets::AssetTypeName<T>::value
        std::function<Reload(AssetCache&, assets::AssetId, bool, bool)> reload;    // reloadAs<T>, once T has a loader
        bool (*pending)(const void* slot){ nullptr };                              // Whether an AssetSlot<T> is pending
        bool (*valueHeld)(const void* slot){ nullptr };                            // Whether a ready AssetSlot<T>'s asset has other owners
        bool (*valueShared)(const void* slot){ nullptr };                          // Whether an AssetSlot<T>'s asset, of any state, has
        std::shared_ptr<void> (*load)(AssetCache&, assets::AssetId){ nullptr };    // load<T>, giving its slot
        std::shared_ptr<void> (*request)(AssetCache&, assets::AssetId){ nullptr }; // request<T>, giving its slot
        // Fails the slot of an ID with the loader's fallback, logging it if the loader does
        void (*fail)(AssetCache&, assets::AssetId, AssetLibraryError error, bool log){ nullptr };
    };

    friend class LoadQueue; // Reads and erases the slots its loads fill
    template<Asset T>
    friend class TypedPendingLoad; // Fills or fails the slot of its asset

    // Marks a load or a reload running on the calling thread while it lives: a slot of its own that it fills, and a slot
    // it creates (m_loadCreated), were never handed out pending, so neither is readied.
    class Loading
    {
    public:
        Loading(AssetCache& cache, const TypedAssetId& asset) :
            m_cache{ cache }
        {
            m_cache.m_loading.push_back(asset);
        }
        ~Loading()
        {
            m_cache.m_loading.pop_back();
            if (m_cache.m_loading.empty())
                m_cache.m_loadCreated.clear(); // What a request made meanwhile is handed out from now on
        }
        Loading(const Loading&) = delete;
        auto operator=(const Loading&) -> Loading& = delete;
        Loading(Loading&&) = delete;
        auto operator=(Loading&&) -> Loading& = delete;

    private:
        AssetCache& m_cache;
    };

    // Loads 'id' as a T through its loader's load step, for a loader without a prepare step or a job that does no work.
    // A Loading of it runs.
    template<Asset T>
    auto loadStep(assets::AssetId id, const AssetLoader<T>& loader) -> assets::AssetRef<T>
    {
        if (!loader.load)
            return failLoad<T>(id, loader, noLoadStep());
        auto loaded = loader.load(id);
        if (!loaded)
            return failLoad<T>(id, loader, loaded.error());
        return fill<T>(id, std::move(*loaded));
    }

    // Fails the slot of 'id' as a T with its loader's fallback, logged if the loader logs failures.
    template<Asset T>
    auto failLoad(assets::AssetId id, const AssetLoader<T>& loader, const AssetLibraryError& error) -> assets::AssetRef<T>
    {
        auto fallback = loader.fallback ? loader.fallback(id) : nullptr;
        return fail<T>(id, error, std::move(fallback), loader.logFailures);
    }

    // The new contents of 'id' as a T for a reload, made as a load makes them but published into no slot: through the
    // prepare step, with the job run on the calling thread, or the load step. A Loading of it runs.
    template<Asset T>
    auto loadContents(assets::AssetId id, const std::shared_ptr<const AssetLoader<T>>& loader) -> Loaded<T>
    {
        if (!loader->prepare)
            return loader->load(id);
        auto job = loader->prepare(id);
        if (!job)
            return std::unexpected{ std::move(job.error()) };
        if (!job->run && !job->upload)
        {
            if (!loader->load)
                return std::unexpected{ noLoadStep() };
            return loader->load(id);
        }
        auto early = requestEarly(job->early);
        const auto pending = pendingLoad<T>(id, loader, std::move(*job), true, false);
        pending->early = std::move(early);
        m_queue.settle(*pending);
        auto loaded = pending->upload();
        m_queue.releaseFills(*pending, loaded ? std::nullopt : std::optional{ loaded.error() });
        return loaded;
    }

    // A load of 'id' as a T on its slot, Pending if it is new: its job Queued for a request (the queue starts it), or
    // run on the calling thread ('here') for a load, or its upload at once (AssetJob::upload). A request or a load puts
    // it in the queue. A 'reload' (requestReload) publishes into the slot as it is, and also holds the slots of the fills
    // that are not pending (a model's loaded parts), which keep it wanted.
    template<Asset T>
    auto pendingLoad(assets::AssetId id, std::shared_ptr<const AssetLoader<T>> loader, AssetJob<T> job, bool here, bool reload)
        -> std::shared_ptr<TypedPendingLoad<T>>
    {
        const auto slot = slotOf<T>(id);
        const auto result = std::make_shared<typename TypedPendingLoad<T>::Result>();
        auto load = std::make_shared<TypedPendingLoad<T>>(std::move(loader), result);
        load->asset = TypedAssetId::of<T>(id);
        load->reload = reload;
        load->held.push_back(slot);
        for (const auto& fill : job.fills)
        {
            if (auto filled = m_queue.pendingSlot(fill); filled && !m_queue.filler(fill) && !std::ranges::contains(load->fills, fill))
            {
                load->fills.push_back(fill);
                load->held.push_back(std::move(filled));
            }
            else if (auto loaded = reload && !filled ? anySlot(fill) : nullptr)
            {
                load->held.push_back(std::move(loaded));
            }
        }
        assert((!job.run || !job.upload) && "An asset job has a run step or an upload, not both");
        if (job.upload)
        {
            // No CPU work: prepared at once, with a handle that is done
            *result = std::move(*job.upload);
            load->state = PendingLoad::State::Prepared;
        }
        else if (here)
        {
            // Never behind other requests' jobs; what it logs is about 'id', as a job's is
            const log::SubjectScope subject{ log::Subject::asset(id.value) };
            *result = job.run();
            load->state = PendingLoad::State::Prepared;
        }
        else
        {
            // What the job logs is about 'id', on a worker or on a thread that finishes it
            load->work = [result, id, run = std::move(job.run)] {
                const log::SubjectScope subject{ log::Subject::asset(id.value) };
                *result = run();
            };
            load->state = PendingLoad::State::Queued;
        }
        return load;
    }

    template<Asset T>
    auto typeEntry() -> TypeEntry&
    {
        auto [found, created] = m_types.try_emplace(typeid(T*));
        auto& entry = found->second;
        if (!created)
            return entry;
        entry.name = assets::AssetTypeName<T>::value;
        entry.pending = [](const void* slot) { return static_cast<const assets::AssetSlot<T>*>(slot)->state == assets::AssetState::Pending; };
        entry.valueHeld = [](const void* slot) {
            const auto* typed = static_cast<const assets::AssetSlot<T>*>(slot);
            return typed->state == assets::AssetState::Ready && typed->value.use_count() > 1;
        };
        entry.valueShared = [](const void* slot) { return static_cast<const assets::AssetSlot<T>*>(slot)->value.use_count() > 1; };
        entry.load = [](AssetCache& cache, assets::AssetId id) -> std::shared_ptr<void> { return cache.load<T>(id).slot(); };
        entry.request = [](AssetCache& cache, assets::AssetId id) -> std::shared_ptr<void> { return cache.request<T>(id).slot(); };
        entry.fail = [](AssetCache& cache, assets::AssetId id, AssetLibraryError error, bool log) {
            const auto loader = std::static_pointer_cast<const AssetLoader<T>>(cache.typeEntry<T>().loader);
            auto fallback = loader && loader->fallback ? loader->fallback(id) : nullptr;
            cache.fail<T>(id, error, std::move(fallback), log && (!loader || loader->logFailures));
        };
        return entry;
    }

    // reloadAs of 'id' for every asset type that has a loader: at once, or with 'background' as requestReload.
    auto reloadTypes(assets::AssetId id, bool log, bool background) -> ReloadRequest
    {
        ReloadRequest request;
        // A copy: a loader may load assets of a type that has no entry yet, which adds one
        std::vector<std::pair<std::string_view, std::function<Reload(AssetCache&, assets::AssetId, bool, bool)>>> types;
        for (const auto& [index, entry] : m_types)
        {
            if (entry.reload)
                types.emplace_back(entry.name, entry.reload);
        }
        for (const auto& [name, reloadAs] : types)
        {
            const auto done = reloadAs(*this, id, log, background);
            if (done == Reload::Done)
                request.reloaded.push_back(name);
            else if (done == Reload::Requested)
                request.requested.push_back(name);
        }
        return request;
    }

    // Reloads the slot of 'id' as a T, if it has one that is not pending and T's loader reloads: at once, or with
    // 'background', a job system and a prepare step, as a request that publishes into it (requestReload). A pending slot
    // is reloaded only in the background, behind the request that fills it. 'always': also if T's loader does not reload
    // (retryFailed).
    template<Asset T>
    auto reloadAs(assets::AssetId id, bool log, bool background, bool always = false) -> Reload
    {
        m_mainThread.assertSameThread();
        const auto asset = TypedAssetId::of<T>(id);
        auto& type = typeEntry<T>();
        const auto loader = std::static_pointer_cast<const AssetLoader<T>>(type.loader);
        const bool queued = background && m_queue.jobs() && loader && loader->prepare;
        if (!queued)
        {
            if (auto pending = m_queue.filler(asset))
                m_queue.finish(pending);
        }
        const auto found = type.slots.find(id);
        if (found == type.slots.end())
            return Reload::Skipped;
        const auto slot = std::static_pointer_cast<assets::AssetSlot<T>>(found->second);
        if (!loader || (!loader->load && !loader->prepare) || (!loader->reloads && !always))
            return Reload::Skipped;
        if (slot->state == assets::AssetState::Pending && !(queued && m_queue.filler(asset)))
            return Reload::Skipped;
        // This one gives the slot its contents, whatever an older one in flight read
        m_queue.supersede(asset);
        const log::SubjectScope subject{ log::Subject::asset(id.value) };

        if (queued)
        {
            auto job = loader->prepare(id);
            if (!job)
            {
                // Published in order, as a job that failed
                job = AssetJob<T>{ .upload = AssetUpload<T>{ .upload = [error = std::move(job.error())]() -> Loaded<T> { return std::unexpected{ error }; } } };
            }
            if (job->run || job->upload)
            {
                const auto early = std::move(job->early);
                const auto pending = pendingLoad<T>(id, loader, std::move(*job), false, true);
                pending->quiet = !log;
                m_queue.push(pending);
                pending->early = requestEarly(early); // Behind it in the queue
                return Reload::Requested;
            }
            // No work: its load step, at once, after the request ahead of it publishes (which would overwrite it)
            if (auto ahead = m_queue.filler(asset))
                m_queue.finish(ahead);
            beforeReload(loader->reloads);
            const Loading loading{ *this, asset };
            applyReload<T>(id, slot, *loader, loader->load ? loader->load(id) : Loaded<T>{ std::unexpected{ noLoadStep() } }, log);
            return Reload::Done;
        }
        beforeReload(loader->reloads);
        const Loading loading{ *this, asset };
        applyReload<T>(id, slot, *loader, loadContents<T>(id, loader), log);
        return Reload::Done;
    }

    // Gives the slot of 'id' as a T its new contents 'loaded' from a reload, or its fallback if that failed (logged if
    // 'log' and the loader logs failures; the slot's message is the same text), and records it for takeReloaded: the
    // new object, or the loaded one updated in place by the loader's update hook.
    template<Asset T>
    auto applyReload(assets::AssetId id, const std::shared_ptr<assets::AssetSlot<T>>& slot, const AssetLoader<T>& loader, Loaded<T> loaded, bool log) -> void
    {
        m_reloaded.push_back({ id, assets::AssetTypeName<T>::value });
        // A slot that a request in flight left pending (a reload behind it that publishes first) leaves Pending now
        if (slot->state == assets::AssetState::Pending)
            recordReadied<T>(id);
        // Only an object of this ID's own is updated in place, never the fallback a failed first load shares
        bool inPlace = loader.update && slot->value;
        if (inPlace && slot->state == assets::AssetState::Failed && loader.fallback)
            inPlace = loader.fallback(id) != slot->value;
        if (loaded)
        {
            if (inPlace)
            {
                if (auto updated = loader.update(*slot->value, *loaded); updated)
                {
                    slot->state = assets::AssetState::Ready;
                    slot->message.clear();
                    slot->missing = false;
                    return;
                }
                else
                {
                    logReloadFailure(assets::AssetTypeName<T>::value, id, describe(updated.error()));
                }
            }
            slot->state = assets::AssetState::Ready;
            slot->value = std::move(*loaded);
            slot->message.clear();
            slot->missing = false;
            return;
        }

        auto message = describe(loaded.error());
        if (log && loader.logFailures)
            logFailure(assets::AssetTypeName<T>::value, id, message, inPlace || loader.fallback);
        if (inPlace)
        {
            if (auto updated = loader.update(*slot->value, nullptr); !updated)
                logReloadFailure(assets::AssetTypeName<T>::value, id, describe(updated.error()));
        }
        else
        {
            slot->value = loader.fallback ? loader.fallback(id) : nullptr;
        }
        slot->state = assets::AssetState::Failed;
        slot->message = std::move(message);
        slot->missing = isMissing(loaded.error());
    }

    // Runs the hook of setBeforeReload, once until the end of the next update. Not for a type that does not reload
    // ('reloads'), whose retry swaps nothing a frame draws: run between two updates, it would use up the next one's.
    auto beforeReload(bool reloads) -> void
    {
        if (reloads && m_beforeReload && !std::exchange(m_reloadPrepared, true))
            m_beforeReload();
    }

    // Records that the slot of 'id' as a T leaves Pending, if it has one that is pending (reserved) and the load running
    // is not of 'id' as a T. Called before the slot changes: a slot that fill or fail creates was never handed out.
    template<Asset T>
    void recordReadied(assets::AssetId id)
    {
        const auto type = m_types.find(typeid(T*));
        if (type == m_types.end())
            return;
        const auto slot = type->second.slots.find(id);
        if (slot == type->second.slots.end() || !type->second.pending(slot->second.get()))
            return;
        if (std::ranges::contains(m_loading, TypedAssetId::of<T>(id)) || m_loadCreated.contains(slot->second.get()))
            return;
        m_readied.push_back({ id, assets::AssetTypeName<T>::value });
    }

    template<Asset T>
    auto slotOf(assets::AssetId id) -> std::shared_ptr<assets::AssetSlot<T>>
    {
        m_mainThread.assertSameThread();
        auto& slot = typeEntry<T>().slots[id];
        if (!slot)
        {
            slot = std::make_shared<assets::AssetSlot<T>>();
            if (!m_loading.empty())
                m_loadCreated.insert(slot.get());
        }
        return std::static_pointer_cast<assets::AssetSlot<T>>(slot);
    }

    // Fails the slot of 'id' as a T, with 'fallback' as its asset. This is where a load's error becomes text, once:
    // what is logged (if 'log') and the slot's message.
    template<Asset T>
    auto fail(assets::AssetId id, const AssetLibraryError& error, std::shared_ptr<T> fallback, bool log) -> assets::AssetRef<T>
    {
        auto message = describe(error);
        if (log)
            logFailure(assets::AssetTypeName<T>::value, id, message, fallback != nullptr);
        recordReadied<T>(id);
        const auto slot = slotOf<T>(id);
        slot->state = assets::AssetState::Failed;
        slot->value = std::move(fallback);
        slot->message = std::move(message);
        slot->missing = isMissing(error);
        return assets::AssetRef<T>{ id, slot };
    }

    // A failure that is not the asset's: a slot of its own, not kept.
    template<Asset T>
    static auto notLoaded(assets::AssetId id, const AssetLibraryError& error, bool log) -> assets::AssetRef<T>
    {
        auto message = describe(error);
        if (log)
            logFailure(assets::AssetTypeName<T>::value, id, message, false);
        return assets::AssetRef<T>{ id, std::make_shared<assets::AssetSlot<T>>(assets::AssetSlot<T>{ assets::AssetState::Failed, nullptr, std::move(message), isMissing(error) }) };
    }

    // AssetSlot::missing of a load that failed with 'error'.
    [[nodiscard]] static auto isMissing(const AssetLibraryError& error) -> bool { return error.code == AssetLibraryErrorCode::NotFound; }

    // Requests the assets of AssetJob::early, as their types' requests; their slots, which the load holds. A type the
    // cache never saw is left out.
    auto requestEarly(std::span<const TypedAssetId> early) -> std::vector<std::shared_ptr<void>>;
    // The slot 'asset', whatever its state, or null if it has none.
    [[nodiscard]] auto anySlot(const TypedAssetId& asset) const -> std::shared_ptr<void>;
    // Records 'name' as the asset type name of 'type', unless another type has it or 'type' has a loader already.
    auto claimName(std::string_view name, std::type_index type, bool hasLoader) -> std::expected<void, AssetLibraryError>;
    // Logs a failed load, 'message' being its error's text (describe), which the slot keeps too.
    static void logFailure(std::string_view assetType, assets::AssetId id, const std::string& message, bool fallback);
    // Why a load of a loader whose prepare step gives no work fails without a load step.
    [[nodiscard]] static auto noLoadStep() -> AssetLibraryError;
    // An update hook that failed, 'message' being its error's text: the slot's users keep what they had.
    static void logReloadFailure(std::string_view assetType, assets::AssetId id, const std::string& message);

    std::unordered_map<std::type_index, TypeEntry> m_types;
    std::map<std::string, std::type_index, std::less<>> m_names; // The asset type names that have a loader
    std::vector<TypedAssetId> m_loading;                         // The loads and reloads running on this thread (Loading)
    std::unordered_set<const void*> m_loadCreated;               // The slots created while one ran (Loading)
    std::vector<ReadiedAsset> m_readied;                         // Since the last takeReadied
    std::vector<ReadiedAsset> m_reloaded;                        // Since the last takeReloaded
    std::function<void()> m_beforeReload;                        // setBeforeReload's hook, or empty
    bool m_reloadPrepared{ false };                              // The hook ran, and update() has not ended since
    core::ThreadCheck m_mainThread;                              // The thread that created the cache
    // The requests in flight; null jobs: a request loads. Last, so it goes first: it waits for the jobs still running.
    LoadQueue m_queue;
};
}

namespace aegis
{
/// @brief A request of an asset of the type T in flight: what its job gave, and the steps of its upload.
template<Asset T>
class TypedPendingLoad final : public PendingLoad
{
public:
    /// @brief What the job gives: the upload, or why it failed; empty until the job ran.
    using Result = std::optional<std::expected<AssetUpload<T>, AssetLibraryError>>;

    /// @brief A load whose job writes 'result' on a worker; the upload reads it on the main thread once the job is done.
    TypedPendingLoad(std::shared_ptr<const AssetLoader<T>> loader, std::shared_ptr<Result> result) :
        m_loader{ std::move(loader) },
        m_result{ std::move(result) }
    {
    }

    [[nodiscard]] auto request() -> std::vector<TypedAssetId> override
    {
        const auto& prepared = *m_result;
        return prepared && *prepared && (*prepared)->request ? (*prepared)->request() : std::vector<TypedAssetId>{};
    }

    [[nodiscard]] auto stage() -> bool override
    {
        const auto& prepared = *m_result;
        return !(prepared && *prepared && (*prepared)->stage) || (*prepared)->stage();
    }

    [[nodiscard]] auto ready() -> bool override
    {
        const auto& prepared = *m_result;
        return !(prepared && *prepared && (*prepared)->ready) || (*prepared)->ready();
    }

    /// @brief Runs the upload step, once the job is done and what it waits for has published: the asset, or why it failed.
    [[nodiscard]] auto upload() -> Loaded<T>
    {
        auto& prepared = *m_result;
        if (!prepared)
            return makeError(AssetLibraryErrorCode::ReadFailed, "its job did not run");
        if (!*prepared)
            return std::unexpected{ std::move(prepared->error()) };
        if (!(*prepared)->upload)
            return makeError(AssetLibraryErrorCode::ReadFailed, "its job gave no upload step");
        return (*prepared)->upload();
    }

    [[nodiscard]] auto publish(AssetCache& cache) -> std::optional<AssetLibraryError> override
    {
        if (reload)
        {
            // Into the slot it reloads, whatever the cache's table holds now
            cache.beforeReload(m_loader->reloads);
            auto loaded = upload();
            auto failure = loaded ? std::nullopt : std::optional{ loaded.error() };
            cache.applyReload<T>(asset.id, std::static_pointer_cast<assets::AssetSlot<T>>(held.front()), *m_loader, std::move(loaded), !quiet);
            return failure;
        }
        auto loaded = upload();
        if (loaded)
        {
            cache.fill<T>(asset.id, std::move(*loaded));
            return std::nullopt;
        }
        auto fallback = m_loader->fallback ? m_loader->fallback(asset.id) : nullptr;
        cache.fail<T>(asset.id, loaded.error(), std::move(fallback), m_loader->logFailures);
        return std::move(loaded.error());
    }

private:
    std::shared_ptr<const AssetLoader<T>> m_loader;
    std::shared_ptr<Result> m_result; // Shared with the job, which may outlive the load on a worker
};
}
