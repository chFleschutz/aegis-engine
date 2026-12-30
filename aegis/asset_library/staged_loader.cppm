module;

#include <cassert>

export module aegis.asset_library:staged_loader;

import std;
import aegis.assets.data;
import aegis.assets.store;
import :asset_cache;
import :error;
import :typed_asset_id;

export namespace aegis
{
/// @brief The steps of the load of an asset of the type T from a file, whose CPU work runs as a job (stagedJob): what
///        a loader's prepare hook (AssetLoader::prepare) gives for an asset that loads in two steps. 'Source' is what
///        the job reads, copied out of the store (an entry, a model part's entries and sidecar), and 'Data' what it
///        makes for the upload. 'source', 'prepare' and 'upload' are required. The job copies the steps on the worker
///        that runs it, 'request' and 'upload' included, so a step captures only what may be copied and destroyed
///        there.
template<class T, class Source, class Data>
struct StagedLoad
{
    /// @brief Main thread: what the job reads, copied out of the store, or why 'id' is no asset of this kind.
    std::function<std::expected<Source, AssetLibraryError>(assets::AssetId id)> source;
    /// @brief Any thread: the CPU work, on the copy alone. It may call the store's loads and reads
    ///        (assets::AssetStore), never its lookups, the device, a slot or the profiler
    ///        (docs/adr/0014-main-thread-owns-the-device.md).
    std::function<std::expected<Data, AssetLibraryError>(const Source& source)> prepare;
    /// @brief Main thread, once the job is done: requests what the upload takes and names it (AssetUpload::request).
    ///        Empty for none.
    std::function<std::vector<TypedAssetId>(Data& data)> request;
    /// @brief Main thread: the asset, with the entry of 'id' found again (a copy, as the database has it now).
    std::function<Loaded<T>(const assets::AssetEntry& entry, Data& data)> upload;
};

/// @brief The job of a load of 'id' in 'steps': what a loader's prepare hook returns. It calls 'source' at once. The
///        job's run step calls 'prepare' on the source's copy and keeps the data for the upload; it never touches
///        'store', whose lookups are main-thread only. The upload step finds the entry of 'id' in 'store' again, since
///        the database may have changed since the request (a rescan, AssetLibrary::addFile), and calls 'upload' with
///        it. 'store' must outlive the job and its upload (the library's cache waits for its jobs before its store
///        goes); 'steps' is copied.
/// @return The error of 'source'. The job fails with the error of 'prepare'; the upload with NotFound if the entry
///         left the database while it loaded, or with the error of 'upload'.
template<class T, class Source, class Data>
[[nodiscard]] auto stagedJob(const assets::AssetStore& store, assets::AssetId id, const StagedLoad<T, Source, Data>& steps)
    -> std::expected<AssetJob<T>, AssetLibraryError>
{
    assert(steps.source && steps.prepare && steps.upload && "stagedJob: a staged load has a source, a prepare and an upload step");
    auto source = steps.source(id);
    if (!source)
        return std::unexpected{ std::move(source.error()) };
    return AssetJob<T>{
        .run = [&store, id, source = std::make_shared<const Source>(std::move(*source)), prepare = steps.prepare, request = steps.request,
                   upload = steps.upload]() -> std::expected<AssetUpload<T>, AssetLibraryError> {
            auto prepared = prepare(*source);
            if (!prepared)
                return std::unexpected{ std::move(prepared.error()) };
            auto data = std::make_shared<Data>(std::move(*prepared));
            AssetUpload<T> staged{
                .upload = [&store, id, data, upload]() -> Loaded<T> {
                    const auto* found = store.find(id);
                    if (!found)
                        return makeError(AssetLibraryErrorCode::NotFound, "it left the asset database while it loaded");
                    // A copy: the upload may load an asset, which moves the database's entries
                    const assets::AssetEntry entry{ *found };
                    return upload(entry, *data);
                },
            };
            if (request)
                staged.request = [data, request] { return request(*data); };
            return staged;
        },
    };
}
}
