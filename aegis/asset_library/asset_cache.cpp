module aegis.asset_library;

import std;
import aegis.assets.data;
import aegis.core;

namespace aegis
{
auto AssetCache::claimName(std::string_view name, std::type_index type, bool hasLoader) -> std::expected<void, AssetLibraryError>
{
    if (const auto it = m_names.find(name); it != m_names.end() && it->second != type)
        return makeError(AssetLibraryErrorCode::AlreadyRegistered, std::format("another C++ type is the asset type '{}'", name));
    if (hasLoader)
        return makeError(AssetLibraryErrorCode::AlreadyRegistered, std::format("the asset type '{}' has an asset loader", name));
    m_names.emplace(std::string{ name }, type);
    return {};
}

AssetCache::~AssetCache()
{
    // A job's closures read the loaders' owner (the library's import cache). A job system that went first finished
    // every job.
    for (const auto& entry : m_inFlight)
    {
        if (!entry->job.done())
            core::wait(m_jobs, entry->job);
    }
}

auto AssetCache::update(const std::function<bool()>& withinBudget) -> std::size_t
{
    m_mainThread.assertSameThread();
    std::size_t handled = 0;
    bool spent = false; // The budget ran out: the rest only drops what nobody wants, which uploads nothing
    // A copy: a publish may request more, or finish others (an upload that loads)
    const auto entries = m_inFlight;
    for (const auto& entry : entries)
    {
        if (entry->finished || !entry->job.done())
            continue;
        if (!wanted(*entry))
        {
            drop(entry);
            ++handled;
            continue;
        }
        if (spent)
            continue;
        requestWaits(*entry);
        if (waiting(*entry))
            continue;
        if (withinBudget)
        {
            // Part by part while the budget lasts; an upload without parts is one. What a part logs is about its asset.
            const log::SubjectScope subject{ log::Subject::asset(entry->asset.id.value) };
            while (!entry->staged && !entry->finished && !spent)
            {
                spent = !withinBudget();
                if (!spent)
                    entry->staged = entry->stage();
            }
            if (spent)
                continue;
        }
        if (!entry->finished)
            publish(entry);
        ++handled;
    }
    return handled;
}

auto AssetCache::waitForAll() -> void
{
    m_mainThread.assertSameThread();
    const auto runningJob = [this] {
        return std::ranges::find_if(m_inFlight, [](const auto& entry) { return !entry->job.done(); });
    };
    while (!m_inFlight.empty())
    {
        // Looked at before the update: a job that finishes while it runs was skipped, and the next update handles it
        const bool running = runningJob() != m_inFlight.end();
        if (update() != 0)
            continue;
        // Nothing could publish: wait for the oldest job still running, or, if every job had finished (an upload waits
        // for one that waits too), publish the oldest out of order
        if (running)
        {
            if (const auto entry = runningJob(); entry != m_inFlight.end())
            {
                const auto job = (*entry)->job;
                core::wait(m_jobs, job);
            }
        }
        else
        {
            finish(m_inFlight.front());
        }
    }
}

auto AssetCache::filler(const TypedAssetId& asset) const -> std::shared_ptr<InFlight>
{
    const auto found = std::ranges::find_if(m_inFlight, [&asset](const auto& entry) {
        return entry->asset == asset || std::ranges::contains(entry->fills, asset);
    });
    return found != m_inFlight.end() ? *found : nullptr;
}

auto AssetCache::pendingSlot(const TypedAssetId& asset) const -> std::shared_ptr<void>
{
    const auto type = m_types.find(asset.type);
    if (type == m_types.end())
        return nullptr;
    const auto slot = type->second.slots.find(asset.id);
    if (slot == type->second.slots.end() || !type->second.pending(slot->second.get()))
        return nullptr;
    return slot->second;
}

auto AssetCache::wanted(const InFlight& entry) -> bool
{
    // One owner is the cache's table, one this entry
    return std::ranges::any_of(entry.held, [](const auto& slot) { return slot.use_count() > 2; });
}

auto AssetCache::requestWaits(InFlight& entry) -> void
{
    if (std::exchange(entry.requested, true))
        return;
    for (const auto& asset : entry.request())
    {
        const auto type = m_types.find(asset.type);
        if (type == m_types.end())
            continue;
        if (const auto slot = type->second.slots.find(asset.id); slot != type->second.slots.end())
            entry.waits.emplace_back(asset, slot->second);
    }
}

auto AssetCache::waiting(const InFlight& entry) const -> bool
{
    return std::ranges::any_of(entry.waits, [this, &entry](const auto& wait) {
        const auto& [asset, slot] = wait;
        if (!m_types.at(asset.type).pending(slot.get()))
            return false;
        // A pending slot that no load fills never publishes: the upload does without it
        const auto other = filler(asset);
        return other && other.get() != &entry;
    });
}

auto AssetCache::removeInFlight(const std::shared_ptr<InFlight>& entry) -> void
{
    entry->finished = true;
    std::erase(m_inFlight, entry);
}

auto AssetCache::publish(std::shared_ptr<InFlight> entry) -> void
{
    // Out of the table first: what the upload loads must not wait for this load
    removeInFlight(entry);
    const log::SubjectScope subject{ log::Subject::asset(entry->asset.id.value) };
    const auto failure = entry->publish(*this);
    for (const auto& fill : entry->fills)
    {
        if (!pendingSlot(fill))
            continue;
        // A part of a model that failed, logged by the model; or one its new import no longer has
        auto message = failure ? std::format("the asset {} it is a part of failed to load: {}", entry->asset.id, *failure)
                               : std::format("the asset {} it is a part of does not have it", entry->asset.id);
        m_types.at(fill.type).fail(*this, fill.id, std::move(message), !failure);
    }
    entry->waits.clear();
}

auto AssetCache::drop(std::shared_ptr<InFlight> entry) -> void
{
    removeInFlight(entry);
    for (const auto& asset : entry->fills)
    {
        if (pendingSlot(asset))
            m_types.at(asset.type).slots.erase(asset.id);
    }
    if (pendingSlot(entry->asset))
        m_types.at(entry->asset.type).slots.erase(entry->asset.id);
    entry->waits.clear();
}

auto AssetCache::finish(std::shared_ptr<InFlight> entry) -> void
{
    m_mainThread.assertSameThread();
    if (entry->finished)
        return;
    if (!entry->job.done())
        core::wait(m_jobs, entry->job);
    requestWaits(*entry);
    entry->finishing = true;
    // A copy: finishing one may finish others, which changes nothing here but the table
    const auto waits = entry->waits;
    for (const auto& [asset, slot] : waits)
    {
        if (auto other = filler(asset); other && !other->finishing)
            finish(other);
    }
    if (!entry->finished)
        publish(entry);
}

void AssetCache::logFailure(std::string_view assetType, assets::AssetId id, const std::string& message, bool fallback)
{
    log::warn("Failed to load {} {}: {}{}", assetType, id, message, fallback ? "; using a fallback" : "");
}

void AssetCache::logReloadFailure(std::string_view assetType, assets::AssetId id, const std::string& message)
{
    log::warn("Cannot update {} {} in place on a reload: {}; what holds it keeps the old contents", assetType, id, message);
}
}
