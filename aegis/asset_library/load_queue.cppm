export module aegis.asset_library:load_queue;

import std;
import aegis.assets.data;
import aegis.core;
import :error;
import :typed_asset_id;

export namespace aegis
{
class AssetCache;
}

namespace aegis
{
/// @brief A requested load that has not published yet: its job, then its upload (AssetUpload). AssetCache's request
///        makes one (a TypedPendingLoad<T>) with its job not started, and its LoadQueue runs it to its end; a load makes
///        one with its job done and finishes it at once, and a reload at once settles one outside the queue
///        (LoadQueue::settle). A reload in the background (AssetCache::requestReload) is a request of a slot that is
///        ready or failed already, which keeps its contents until the load publishes.
struct PendingLoad
{
    /// @brief Where a request in flight is, in order. Only the main thread reads or sets it.
    enum class State
    {
        Queued,   // Its job waits in the queue for room among the loads in flight (LoadQueue::loadsInFlight): not started
        Running,  // Its job runs on a worker, or waits to: no upload yet
        Prepared, // Its job finished (or it had none): its request step has not run
        Waiting,  // Its request step ran: it waits for the assets that step named to publish
        Staging,  // An update with a budget uploads its parts (AssetUpload::stage), then waits until it is ready to publish
        Done,     // Published or dropped: no longer in the queue
    };

    PendingLoad() = default;
    virtual ~PendingLoad() = default;

    PendingLoad(const PendingLoad&) = delete;
    auto operator=(const PendingLoad&) -> PendingLoad& = delete;
    PendingLoad(PendingLoad&&) = delete;
    auto operator=(PendingLoad&&) -> PendingLoad& = delete;

    /// @brief AssetUpload::request, once the job is done: requests the assets the upload waits for and names them.
    [[nodiscard]] virtual auto request() -> std::vector<TypedAssetId> = 0;
    /// @brief AssetUpload::stage: uploads the next part; true once no part is left, or without a stage step.
    [[nodiscard]] virtual auto stage() -> bool = 0;
    /// @brief AssetUpload::ready: whether the upload can run without waiting; true without a ready step.
    [[nodiscard]] virtual auto ready() -> bool = 0;
    /// @brief Fills the slot of 'asset' in 'cache', or fails it with its loader's fallback.
    /// @return The failure; none once it filled the slot.
    [[nodiscard]] virtual auto publish(AssetCache& cache) -> std::optional<AssetLibraryError> = 0;

    TypedAssetId asset;
    std::vector<TypedAssetId> fills; // The other pending slots its upload fills (AssetJob::fills)
    // The slots of 'asset' and 'fills', first 'asset''s, which collect leaves while they are here, and for a reload the
    // slots of AssetJob::fills that are ready already (a model's loaded parts). The load is wanted while one of them has
    // an owner besides the cache's table and this, or the asset of the first one has another owner (LoadQueue::wanted).
    std::vector<std::shared_ptr<void>> held;
    // The slots of the assets requested with it (AssetJob::early), which it keeps wanted until it is Done: its request
    // step names those its upload waits for
    std::vector<std::shared_ptr<void>> early;
    std::function<void()> work;                                        // Its job's body while it is Queued
    core::JobHandle job;                                               // Done from the start for a load without one
    std::vector<std::pair<TypedAssetId, std::shared_ptr<void>>> waits; // What 'request' named, and their slots
    State state{ State::Running };
    // 'stage' returned true: every part is uploaded, and a later update that finds it ready publishes it without staging
    bool staged{ false };
    // A reload (AssetCache::requestReload): 'asset''s slot keeps what it holds until the load publishes, which gives it
    // the new contents, and it fills that slot only for 'fills'' sake (filler)
    bool reload{ false };
    // A reload that logs no failure (AssetCache::reload's 'logFailures')
    bool quiet{ false };
    // A newer reload of 'asset' was requested, or one ran at once: this one publishes nothing and is dropped once its job
    // is done, or at once while it is queued
    bool superseded{ false };
};

/// @brief An AssetCache's requests in flight, in the order they were requested: runs their jobs on the job system,
///        then publishes them into the cache at its safe point (AssetCache::update), drops the ones nobody wants any
///        more, and publishes one out of order for a load that waits for it (finish). Main thread only, as the cache.
class LoadQueue
{
public:
    /// @brief The queue of 'cache', whose jobs run on 'jobs' (null: the cache's requests are loads, which pass
    ///        through the queue only while they run), at most 'loadsInFlight' of them at once (0: twice the job
    ///        system's workers).
    LoadQueue(AssetCache& cache, core::JobSystem* jobs, std::size_t loadsInFlight);
    /// @brief Waits for the jobs still running: their closures read the loaders' owner (the library's import cache).
    ~LoadQueue();

    // The loads hold the cache's slots, and their jobs write into them
    LoadQueue(const LoadQueue&) = delete;
    auto operator=(const LoadQueue&) -> LoadQueue& = delete;
    LoadQueue(LoadQueue&&) = delete;
    auto operator=(LoadQueue&&) -> LoadQueue& = delete;

    /// @brief The job system the loads' jobs run on, or null.
    [[nodiscard]] auto jobs() const -> core::JobSystem* { return m_jobs; }

    /// @brief How many loads may run or wait to publish at once: the rest stay Queued (see start).
    [[nodiscard]] auto loadsInFlight() const -> std::size_t { return m_limit; }

    /// @brief Puts a request at the end of the queue: Queued with its job, which starts once there is room, or
    ///        Prepared without a job.
    auto push(std::shared_ptr<PendingLoad> load) -> void;

    /// @brief AssetCache::update: publishes or drops the loads whose jobs finished, drops the queued ones nobody wants
    ///        any more without running them, then starts queued ones while there is room.
    /// @return How many it published or dropped.
    auto update(const std::function<bool()>& withinBudget) -> std::size_t;

    /// @brief AssetCache::waitForAll: updates until the queue is empty, waiting for the jobs meanwhile.
    auto waitForAll() -> void;

    /// @brief Waits for a load's job and what its upload waits for, then publishes it, out of order.
    auto finish(const std::shared_ptr<PendingLoad>& load) -> void;

    /// @brief finish without the publish, for a load that may be outside the queue (a reload, which gives the slot its
    ///        new contents itself): waits for its job, runs its request step and finishes the loads it waits for.
    auto settle(PendingLoad& load) -> void;

    /// @brief What a load does with the slots its upload left pending (AssetJob::fills), once it ran: one that nothing
    ///        outside the cache and the load holds is erased, as a drop does; another fails with its loader's fallback:
    ///        with 'failure' (the upload's, logged by its owner), its message saying whose it is, or with NotFound for a
    ///        part the upload did not make.
    auto releaseFills(PendingLoad& load, const std::optional<AssetLibraryError>& failure) -> void;

    /// @brief The load in flight that fills the slot 'asset' (its own, or one of its fills), or null. A reload fills only
    ///        its fills (its own slot is not pending), and a superseded one nothing.
    [[nodiscard]] auto filler(const TypedAssetId& asset) const -> std::shared_ptr<PendingLoad>;

    /// @brief Marks the reloads of 'asset' in flight superseded: they publish nothing (PendingLoad::superseded).
    auto supersede(const TypedAssetId& asset) -> void;

    /// @brief Whether a load in flight fills a slot of 'id', of any asset type.
    [[nodiscard]] auto fills(assets::AssetId id) const -> bool;

    /// @brief The cache's slot 'asset' if it is pending, or null.
    [[nodiscard]] auto pendingSlot(const TypedAssetId& asset) const -> std::shared_ptr<void>;

    /// @brief How many requested loads have not published yet.
    [[nodiscard]] auto size() const -> std::size_t { return m_loads.size(); }

private:
    // Whether a load in flight is wanted: a slot of it has an owner besides the cache, or the asset of its own slot has
    // (a texture that a material holds), ready or failed.
    [[nodiscard]] auto wanted(const PendingLoad& load) const -> bool;
    // Whether a load's upload can run: its job finished (Running becomes Prepared) and it is not Queued or Done.
    [[nodiscard]] static auto prepared(PendingLoad& load) -> bool;
    // Whether a load takes room among the loads in flight: its job runs, or its output waits to upload. A Waiting load
    // does not: it waits for loads that may still be queued, which room it held would keep from starting.
    [[nodiscard]] static auto inFlight(const PendingLoad& load) -> bool;
    // Submits the jobs of queued loads, in request order, while fewer than m_limit loads are in flight.
    auto start() -> void;
    // Submits a queued load's job, whatever the room: Queued becomes Running.
    auto submit(PendingLoad& load) -> void;
    // Runs a queued load's job on the calling thread, for a finish that cannot wait for room: Queued becomes Prepared.
    static auto runHere(PendingLoad& load) -> void;
    // Runs a prepared load's request step once, recording what its upload waits for: Prepared becomes Waiting.
    auto requestWaits(PendingLoad& load) -> void;
    // Whether a load's upload still waits for an asset that another load in flight fills; a reload also for the request
    // of its own asset ahead of it, which publishes first.
    [[nodiscard]] auto waiting(const PendingLoad& load) const -> bool;
    // Publish, drop and remove take the load by value: they erase it from m_loads, where a caller's reference may
    // point (m_loads.front()).
    // Publishes a load whose job finished and whose waits have published, then fails the fills it left pending.
    auto publish(std::shared_ptr<PendingLoad> load) -> void;
    // Erases an unwanted or superseded load whose job finished, and the pending slots it filled that no other load
    // fills (a reload's own slot is not pending).
    auto drop(std::shared_ptr<PendingLoad> load) -> void;
    // Takes a load out of the queue: it is Done.
    auto remove(std::shared_ptr<PendingLoad> load) -> void;

    AssetCache& m_cache;
    core::JobSystem* m_jobs{ nullptr };
    std::size_t m_limit{ 0 };                          // Loads in flight at most (inFlight)
    std::vector<std::shared_ptr<PendingLoad>> m_loads; // In the order they were requested
    // The loads whose finish is running, innermost last: a finish skips them among what it waits for, which breaks a
    // cycle of uploads that wait for each other
    std::vector<const PendingLoad*> m_finishing;
};
}
