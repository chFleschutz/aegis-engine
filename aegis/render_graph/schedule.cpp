module aegis.render_graph;

import std;

namespace aegis::render_graph::detail
{
auto sortPasses(std::span<const PassDecl> passes, std::span<const EntryDecl> entries)
    -> std::expected<std::vector<std::uint32_t>, std::string>
{
    // dependencies[p] lists the passes p must run after.
    std::vector<std::vector<std::uint32_t>> dependencies(passes.size());

    // Per created entry: its creator, and the state in declaration order (the pass that wrote it last
    // and the readers since that write). Passes declared before the creator still run after it.
    struct Chain
    {
        std::uint32_t creator{ 0 };
        std::uint32_t lastWriter{ 0 };
        std::vector<std::uint32_t> readers;
    };
    std::unordered_map<std::uint32_t, Chain> chains;
    for (std::uint32_t p = 0; p < passes.size(); ++p)
    {
        for (const auto write : passes[p].writes)
        {
            if (!entries[write].referenceTo)
                chains[write] = Chain{ .creator = p, .lastWriter = p };
        }
    }

    const auto dependOn = [&](std::uint32_t pass, std::uint32_t other) {
        if (pass != other)
            dependencies[pass].push_back(other);
    };

    // A reader runs after the writer before it in declaration order and before the next writer.
    for (std::uint32_t p = 0; p < passes.size(); ++p)
    {
        for (const auto read : passes[p].reads)
        {
            const auto& target = entries[read].referenceTo;
            if (!target)
                continue;
            const auto chain = chains.find(*target);
            if (chain == chains.end())
                continue;
            dependOn(p, chain->second.lastWriter);
            chain->second.readers.push_back(p);
        }

        for (const auto write : passes[p].writes)
        {
            const auto& target = entries[write].referenceTo;
            if (!target)
                continue;
            const auto chain = chains.find(*target);
            if (chain == chains.end())
                continue;
            dependOn(p, chain->second.lastWriter);
            for (const auto reader : chain->second.readers)
                dependOn(p, reader);
            chain->second.lastWriter = p;
            chain->second.readers.clear();
        }
    }

    // Kahn's algorithm, always taking the lowest pass index among the ready passes: independent
    // passes keep their add order.
    std::vector<std::uint32_t> pending(passes.size(), 0);
    std::vector<std::vector<std::uint32_t>> dependents(passes.size());
    for (std::uint32_t p = 0; p < passes.size(); ++p)
    {
        pending[p] = static_cast<std::uint32_t>(dependencies[p].size());
        for (const auto dependency : dependencies[p])
            dependents[dependency].push_back(p);
    }

    std::priority_queue<std::uint32_t, std::vector<std::uint32_t>, std::greater<>> ready;
    for (std::uint32_t p = 0; p < passes.size(); ++p)
    {
        if (pending[p] == 0)
            ready.push(p);
    }

    std::vector<std::uint32_t> order;
    order.reserve(passes.size());
    while (!ready.empty())
    {
        const auto p = ready.top();
        ready.pop();
        order.push_back(p);
        for (const auto dependent : dependents[p])
        {
            if (--pending[dependent] == 0)
                ready.push(dependent);
        }
    }

    if (order.size() != passes.size())
        return std::unexpected{ std::string{ "The frame graph has a dependency cycle" } };

    return order;
}

namespace
{
// Accesses are tracked per image: a history pair has two, the current one and the previous frame's.
auto slot(std::uint32_t resource, bool previous) -> std::size_t
{
    return std::size_t{ resource } * 2 + (previous ? 1 : 0);
}

// Whether the access is the GPU's, rather than the CPU's through the buffer's mapping.
auto isGpuAccess(Access access) -> bool
{
    return access.usage != Usage::HostWrite && access.usage != Usage::HostRead;
}

// The last GPU access of each image or buffer in the frame.
auto lastAccesses(std::span<const std::vector<PassAccess>> passes, std::size_t resourceCount) -> std::vector<std::optional<Access>>
{
    std::vector<std::optional<Access>> last(resourceCount * 2);
    for (const auto& accesses : passes)
    {
        for (const auto& access : accesses)
        {
            if (isGpuAccess(access.access))
                last[slot(access.resource, access.previous)] = access.leftAs.value_or(access.access);
        }
    }
    return last;
}

// What the planner knows of one image or buffer between two accesses. Accesses are kept one per state.
struct SlotState
{
    std::optional<Access> last; // The last GPU access
    // The reads the last write was made visible to, by the barriers since it. A barrier makes earlier writes visible
    // to the access it names alone. Every state here has the current layout: a layout change resets the set.
    std::vector<Access> visible;
    // The reads since the last barrier, which the next barrier waits for: a read that needed no barrier of its own
    // is not covered by a barrier that comes from another state.
    std::vector<Access> readsSinceBarrier;
};

auto containsState(std::span<const Access> accesses, Access access) -> bool
{
    return std::ranges::any_of(accesses, [&](Access other) { return toResourceState(other) == toResourceState(access); });
}

auto addState(std::vector<Access>& accesses, Access access) -> void
{
    if (!containsState(accesses, access))
        accesses.push_back(access);
}

// The reads since the last barrier that a barrier from 'state.last' does not wait for already.
auto alsoAfter(const SlotState& state) -> std::vector<Access>
{
    std::vector<Access> others;
    if (!state.last)
        return others;
    for (const auto read : state.readsSinceBarrier)
    {
        if (toResourceState(read) != toResourceState(*state.last))
            others.push_back(read);
    }
    return others;
}

// A read needs no barrier when a barrier since the last write made it visible to the read's state, which then also
// has the current layout.
auto needsBarrier(const SlotState& state, Access access) -> bool
{
    return isWrite(access.usage) || !containsState(state.visible, access);
}

// Records an access that got a barrier. 'relayout': the barrier may change the image's layout, which writes the
// image and makes that visible to 'access' alone.
auto afterBarrier(SlotState& state, Access access, bool relayout) -> void
{
    state.last = access;
    if (isWrite(access.usage))
    {
        state.visible.clear();
        state.readsSinceBarrier.clear();
        return;
    }
    if (relayout)
        state.visible.clear();
    addState(state.visible, access);
    state.readsSinceBarrier = { access };
}

auto afterSkippedBarrier(SlotState& state, Access access) -> void
{
    state.last = access;
    addState(state.readsSinceBarrier, access);
}

// The barrier from 'state' to 'access', if it needs one, and the state after it. 'state.last' is set.
auto step(SlotState& state, const PassAccess& access, bool isImage, bool crossFrame) -> std::optional<Transition>
{
    if (!needsBarrier(state, access.access))
    {
        afterSkippedBarrier(state, access.access);
        return std::nullopt;
    }
    Transition transition{ .resource = access.resource, .from = state.last, .to = access.access, .previous = access.previous, .crossFrame = crossFrame, .alsoAfter = alsoAfter(state) };
    afterBarrier(state, access.access, isImage && layoutClass(state.last->usage) != layoutClass(access.access.usage));
    return transition;
}

// A barrier that is always planned, since the image may come from undefined, and the state after it.
auto alwaysBarrier(SlotState& state, const SlotState& before, const PassAccess& access, bool crossFrame) -> Transition
{
    Transition transition{ .resource = access.resource, .from = before.last, .to = access.access, .previous = access.previous, .crossFrame = crossFrame, .alsoAfter = alsoAfter(before) };
    afterBarrier(state, access.access, true);
    return transition;
}

struct FramePlan
{
    std::vector<std::vector<Transition>> transitions;
    std::vector<SlotState> end; // Each image's or buffer's state after the frame's last pass
};

// Plans one frame whose previous frame ended in 'previousEnd'.
auto planFrame(std::span<const std::vector<PassAccess>> passes, std::span<const PlannedResource> resources,
    std::span<const SlotState> previousEnd) -> FramePlan
{
    FramePlan plan{ .transitions = std::vector<std::vector<Transition>>(passes.size()), .end = std::vector<SlotState>(resources.size() * 2) };

    // The barrier before the first access of the frame, if it needs one.
    const auto first = [&](SlotState& state, const PassAccess& access) -> std::optional<Transition> {
        const auto& [resource, declared, previous, leftAs] = access;
        const auto& info = resources[resource];
        const bool isImage = info.kind == ResourceKind::Image;
        if (info.imported)
        {
            if (info.before)
            {
                state.last = info.before;
                if (!isWrite(info.before->usage))
                    state.visible = state.readsSinceBarrier = { *info.before };
                return step(state, access, isImage, false);
            }
            if (isImage)
                return alwaysBarrier(state, {}, access, false);
            afterBarrier(state, declared, false); // Nothing precedes the frame
            return std::nullopt;
        }
        if (!isImage)
        {
            state = previousEnd[slot(resource, false)];
            return step(state, access, false, true);
        }
        switch (info.lifetime)
        {
        case Lifetime::Frame:
            break;
        case Lifetime::Persistent:
            // Always planned, also for a read already visible: a fresh image comes from undefined.
            return alwaysBarrier(state, previousEnd[slot(resource, false)], access, true);
        case Lifetime::History:
            // The images swap: this one was the other of the pair a frame ago.
            if (const auto& other = previousEnd[slot(resource, !previous)]; other.last)
                return alwaysBarrier(state, other, access, true);
            break;
        }
        return alwaysBarrier(state, {}, access, false);
    };

    for (std::size_t p = 0; p < passes.size(); ++p)
    {
        for (const auto& access : passes[p])
        {
            if (!isGpuAccess(access.access))
                continue; // A host read's barrier is at the end of the frame

            auto& state = plan.end[slot(access.resource, access.previous)];
            const auto transition = state.last
                                        ? step(state, access, resources[access.resource].kind == ResourceKind::Image, false)
                                        : first(state, access);
            if (transition)
                plan.transitions[p].push_back(*transition);
            // The pass's own barriers moved the texture on, and made what it wrote visible to that access.
            if (access.leftAs)
                afterBarrier(state, *access.leftAs, true);
        }
    }
    return plan;
}

// Plans a frame that follows a frame like it. The first round starts with no read visible, so every first access of
// a buffer gets a barrier. Its end state is the second round's where the buffer is written, since frames are alike
// from the write on; a buffer only read ends it with every read state visible, so the second round plans it none.
auto planSteadyFrame(std::span<const std::vector<PassAccess>> passes, std::span<const PlannedResource> resources) -> FramePlan
{
    const auto lastInFrame = lastAccesses(passes, resources.size());
    std::vector<SlotState> unknownEnd(lastInFrame.size());
    for (std::size_t s = 0; s < lastInFrame.size(); ++s)
        unknownEnd[s].last = lastInFrame[s];
    const auto firstRound = planFrame(passes, resources, unknownEnd);
    return planFrame(passes, resources, firstRound.end);
}
}

auto planTransitions(std::span<const std::vector<PassAccess>> passes, std::span<const PlannedResource> resources)
    -> std::vector<std::vector<Transition>>
{
    return planSteadyFrame(passes, resources).transitions;
}

auto planEndOfFrame(std::span<const std::vector<PassAccess>> passes, std::span<const PlannedResource> resources)
    -> std::vector<Transition>
{
    std::vector<Transition> transitions;
    const auto end = planSteadyFrame(passes, resources).end;

    // A buffer the CPU reads is made visible to the host after its last GPU access, which follows every pass
    // writing it: the pass declaring the HostRead may write the buffer too (its CPU reads at the start of execute).
    std::vector<bool> hostRead(resources.size(), false);
    for (const auto& accesses : passes)
    {
        for (const auto& access : accesses)
            hostRead[access.resource] = hostRead[access.resource] || access.access.usage == Usage::HostRead;
    }
    for (std::uint32_t resource = 0; resource < resources.size(); ++resource)
    {
        if (const auto& state = end[slot(resource, false)]; hostRead[resource] && state.last)
            transitions.push_back({ .resource = resource, .from = state.last, .to = render_graph::access::hostRead, .alsoAfter = alsoAfter(state) });
    }

    for (std::uint32_t resource = 0; resource < resources.size(); ++resource)
    {
        const auto& info = resources[resource];
        const auto& state = end[slot(resource, false)];
        if (!info.imported || !info.after || !state.last)
            continue;
        // Also planned when reads that skipped their barrier are not covered yet: what follows the frame waits
        // for the 'after' access alone.
        const auto last = *state.last;
        auto others = alsoAfter(state);
        if (isWrite(last.usage) || isWrite(info.after->usage) || toResourceState(last) != toResourceState(*info.after) || !others.empty())
            transitions.push_back({ .resource = resource, .from = last, .to = *info.after, .alsoAfter = std::move(others) });
    }
    return transitions;
}
}
