module aegis.asset_library;

import std;
import aegis.assets.data;
import aegis.core;

namespace aegis
{
LoadQueue::LoadQueue(AssetCache& cache, core::JobSystem* jobs, std::size_t loadsInFlight) :
    m_cache{ cache },
    m_jobs{ jobs },
    m_limit{ loadsInFlight != 0 ? loadsInFlight : 2 * std::size_t{ jobs ? jobs->threads() : 1 } }
{
}

LoadQueue::~LoadQueue()
{
    // A job's closures read the loaders' owner (the library's import cache). A job system that went first finished
    // every job. A queued load's job never started.
    for (const auto& load : m_loads)
    {
        if (!load->job.done())
            core::wait(m_jobs, load->job);
    }
}

auto LoadQueue::push(std::shared_ptr<PendingLoad> load) -> void
{
    m_loads.push_back(std::move(load));
    start();
}

auto LoadQueue::update(const std::function<bool()>& withinBudget) -> std::size_t
{
    std::size_t handled = 0;
    bool spent = false; // The budget ran out: the rest only drops what nobody wants, which uploads nothing
    // A copy: a publish may request more, or finish others (an upload that loads)
    const auto loads = m_loads;
    for (const auto& load : loads)
    {
        if (load->superseded)
        {
            // A newer reload gives its asset its contents: dropped unrun, or once its job is done. Never past this: its
            // job may finish after the check, and a later one would publish it.
            if (load->state == PendingLoad::State::Queued || prepared(*load))
            {
                drop(load);
                ++handled;
            }
            continue;
        }
        if (load->state == PendingLoad::State::Queued && !wanted(*load))
        {
            // Never started: dropped without running its job
            drop(load);
            ++handled;
            continue;
        }
        if (!prepared(*load))
            continue;
        if (!wanted(*load))
        {
            drop(load);
            ++handled;
            continue;
        }
        if (spent)
            continue;
        requestWaits(*load);
        if (waiting(*load) || !load->ready())
            continue;
        if (withinBudget)
        {
            // Part by part while the budget lasts; an upload without parts is one. What a part logs is about its asset.
            const log::SubjectScope subject{ log::Subject::asset(load->asset.id.value) };
            load->state = PendingLoad::State::Staging;
            while (!load->staged && load->state != PendingLoad::State::Done && !spent && load->ready())
            {
                spent = !withinBudget();
                if (!spent)
                    load->staged = load->stage();
            }
            if (spent)
                continue;
        }
        if (load->state != PendingLoad::State::Done)
        {
            // A part may have started GPU work its upload waits for (an environment's bake): it publishes in a later
            // update, once that is done
            if (!load->ready())
                continue;
            publish(load);
        }
        ++handled;
    }
    start();
    return handled;
}

auto LoadQueue::waitForAll() -> void
{
    const auto runningJob = [this] {
        return std::ranges::find_if(m_loads, [](const auto& load) { return !load->job.done(); });
    };
    while (!m_loads.empty())
    {
        // Looked at before the update: a job that finishes while it runs was skipped, and the next update handles it
        const bool running = runningJob() != m_loads.end();
        if (update({}) != 0)
            continue;
        // Nothing could publish: wait for the oldest job still running, or, if every job had finished (an upload waits
        // for one that waits too), publish the oldest out of order
        if (running)
        {
            if (const auto load = runningJob(); load != m_loads.end())
            {
                const auto job = (*load)->job;
                core::wait(m_jobs, job);
            }
        }
        else
        {
            finish(m_loads.front());
        }
    }
}

auto LoadQueue::finish(const std::shared_ptr<PendingLoad>& load) -> void
{
    m_cache.m_mainThread.assertSameThread();
    if (load->state == PendingLoad::State::Done)
        return;
    // A copy: the load leaves m_loads, where the caller's reference may point (m_loads.front())
    const auto finishing = load;
    if (finishing->superseded)
    {
        // A newer reload gives its asset its contents: a queued job never runs, and a running one is only waited for
        if (finishing->state != PendingLoad::State::Queued && !finishing->job.done())
            core::wait(m_jobs, finishing->job);
        drop(finishing);
        return;
    }
    m_finishing.push_back(finishing.get());
    settle(*finishing);
    if (finishing->state != PendingLoad::State::Done)
        publish(finishing);
    m_finishing.pop_back();
}

auto LoadQueue::settle(PendingLoad& load) -> void
{
    m_cache.m_mainThread.assertSameThread();
    // A reload publishes after the request of its own asset ahead of it
    if (load.reload)
    {
        if (auto ahead = filler(load.asset); ahead && !std::ranges::contains(m_finishing, ahead.get()))
            finish(ahead);
    }
    if (load.state == PendingLoad::State::Queued)
        runHere(load);
    else if (!load.job.done())
        core::wait(m_jobs, load.job);
    (void)prepared(load);
    requestWaits(load);
    const bool outer = !std::ranges::contains(m_finishing, &load);
    if (outer)
        m_finishing.push_back(&load);
    // A copy: finishing one may finish others, which changes nothing here but the queue
    const auto waits = load.waits;
    // What it waits for is needed now: the queued ones start on the workers past the limit, as a load ignores the upload
    // budget, rather than one after another on this thread
    for (const auto& [asset, slot] : waits)
    {
        if (auto other = filler(asset); other && other->state == PendingLoad::State::Queued)
            submit(*other);
    }
    for (const auto& [asset, slot] : waits)
    {
        if (auto other = filler(asset); other && !std::ranges::contains(m_finishing, other.get()))
            finish(other);
    }
    if (outer)
        m_finishing.pop_back();
}

auto LoadQueue::releaseFills(PendingLoad& load, const std::optional<AssetLibraryError>& failure) -> void
{
    for (const auto& fill : load.fills)
    {
        auto slot = pendingSlot(fill);
        if (!slot)
            continue;
        // Its owners are the cache's table, the load and 'slot': no user waits for it (a part that a load of its model
        // reserved for its database entry, and the model's new import no longer has)
        if (slot.use_count() <= 3)
        {
            m_cache.m_types.at(fill.type).slots.erase(fill.id);
            continue;
        }
        // A part of a model that failed, logged by the model: the model's error, cause included, under the part's
        // context. Or one its new import no longer has
        auto error = failure ? *failure : AssetLibraryError{ .code = AssetLibraryErrorCode::NotFound, .message = std::format("the asset {} it is a part of does not have it", load.asset.id) };
        if (failure)
            error.message = std::format("the asset {} it is a part of failed to load: {}", load.asset.id, failure->message);
        m_cache.m_types.at(fill.type).fail(m_cache, fill.id, std::move(error), !failure);
    }
}

auto LoadQueue::filler(const TypedAssetId& asset) const -> std::shared_ptr<PendingLoad>
{
    const auto found = std::ranges::find_if(m_loads, [&asset](const auto& load) {
        return !load->superseded && ((load->asset == asset && !load->reload) || std::ranges::contains(load->fills, asset));
    });
    return found != m_loads.end() ? *found : nullptr;
}

auto LoadQueue::supersede(const TypedAssetId& asset) -> void
{
    for (const auto& load : m_loads)
    {
        if (load->reload && load->asset == asset)
            load->superseded = true;
    }
}

auto LoadQueue::fills(assets::AssetId id) const -> bool
{
    return std::ranges::any_of(m_loads, [id](const auto& load) {
        return load->asset.id == id || std::ranges::contains(load->fills, id, &TypedAssetId::id);
    });
}

auto LoadQueue::pendingSlot(const TypedAssetId& asset) const -> std::shared_ptr<void>
{
    const auto type = m_cache.m_types.find(asset.type);
    if (type == m_cache.m_types.end())
        return nullptr;
    const auto slot = type->second.slots.find(asset.id);
    if (slot == type->second.slots.end() || !type->second.pending(slot->second.get()))
        return nullptr;
    return slot->second;
}

auto LoadQueue::wanted(const PendingLoad& load) const -> bool
{
    // One owner is the cache's table, one this load
    if (std::ranges::any_of(load.held, [](const auto& slot) { return slot.use_count() > 2; }))
        return true;
    // A pending slot holds no asset. A failed one may hold an object of its own that its users hold (a texture that a
    // failed reload updated in place), or the loader's shared fallback, which keeps a reload no one needs: harmless.
    const auto type = m_cache.m_types.find(load.asset.type);
    return !load.held.empty() && type != m_cache.m_types.end() && type->second.valueShared(load.held.front().get());
}

auto LoadQueue::prepared(PendingLoad& load) -> bool
{
    if (load.state == PendingLoad::State::Running && load.job.done())
        load.state = PendingLoad::State::Prepared;
    return load.state != PendingLoad::State::Queued && load.state != PendingLoad::State::Running && load.state != PendingLoad::State::Done;
}

auto LoadQueue::inFlight(const PendingLoad& load) -> bool
{
    return load.state == PendingLoad::State::Running || load.state == PendingLoad::State::Prepared || load.state == PendingLoad::State::Staging;
}

auto LoadQueue::start() -> void
{
    const auto taken = static_cast<std::size_t>(std::ranges::count_if(m_loads, [](const auto& load) { return inFlight(*load); }));
    auto room = m_limit - std::min(m_limit, taken);
    for (auto load = m_loads.begin(); room != 0 && load != m_loads.end(); ++load)
    {
        if ((*load)->state != PendingLoad::State::Queued)
            continue;
        submit(**load);
        --room;
    }
}

auto LoadQueue::submit(PendingLoad& load) -> void
{
    load.job = core::submit(m_jobs, std::exchange(load.work, {}));
    load.state = PendingLoad::State::Running;
}

auto LoadQueue::runHere(PendingLoad& load) -> void
{
    // Never behind other requests' jobs, as a load's own
    const auto work = std::exchange(load.work, {});
    work();
    load.state = PendingLoad::State::Prepared;
}

auto LoadQueue::requestWaits(PendingLoad& load) -> void
{
    if (load.state != PendingLoad::State::Prepared)
        return;
    load.state = PendingLoad::State::Waiting;
    for (const auto& asset : load.request())
    {
        const auto type = m_cache.m_types.find(asset.type);
        if (type == m_cache.m_types.end())
            continue;
        if (const auto slot = type->second.slots.find(asset.id); slot != type->second.slots.end())
            load.waits.emplace_back(asset, slot->second);
    }
}

auto LoadQueue::waiting(const PendingLoad& load) const -> bool
{
    if (load.reload && filler(load.asset))
        return true;
    return std::ranges::any_of(load.waits, [this, &load](const auto& wait) {
        const auto& [asset, slot] = wait;
        if (!m_cache.m_types.at(asset.type).pending(slot.get()))
            return false;
        // A pending slot that no load fills never publishes: the upload does without it
        const auto other = filler(asset);
        return other && other.get() != &load;
    });
}

auto LoadQueue::remove(std::shared_ptr<PendingLoad> load) -> void
{
    load->state = PendingLoad::State::Done;
    load->early.clear();
    std::erase(m_loads, load);
}

auto LoadQueue::publish(std::shared_ptr<PendingLoad> load) -> void
{
    // Out of the queue first: what the upload loads must not wait for this load
    remove(load);
    const log::SubjectScope subject{ log::Subject::asset(load->asset.id.value) };
    const auto failure = load->publish(m_cache);
    releaseFills(*load, failure);
    load->waits.clear();
}

auto LoadQueue::drop(std::shared_ptr<PendingLoad> load) -> void
{
    remove(load);
    // Out of the queue: 'filler' finds only the others. A newer reload may fill the parts a superseded one reserved.
    for (const auto& asset : load->fills)
    {
        if (pendingSlot(asset) && !filler(asset))
            m_cache.m_types.at(asset.type).slots.erase(asset.id);
    }
    if (!load->reload && pendingSlot(load->asset))
        m_cache.m_types.at(load->asset.type).slots.erase(load->asset.id);
    load->waits.clear();
}
}
