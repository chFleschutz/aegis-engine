module;
#include <cassert>

module aegis.render_graph;
import std;
import aegis.rhi;

namespace aegis::render_graph
{
auto declareFrameTarget(ResourceDeclarations& declarations, Access targetAccess, rhi::Format format) -> ResourceId
{
    if (declarations.find(frameTarget))
        return declarations.addReference(frameTarget, targetAccess);
    return declarations.importTexture(frameTarget, targetAccess,
        { .format = format, .before = access::colorAttachment, .after = access::colorAttachment });
}

FrameGraph::FrameGraph(rhi::Device& device, ResourceDeclarations&& declarations,
    std::vector<std::unique_ptr<RenderPass>>&& passes, rhi::Extent2D output, std::uint32_t framesInFlight) :
    m_declarations{ std::move(declarations) },
    m_passes{ std::move(passes) },
    m_pool{ device, m_declarations, output, framesInFlight }
{
}

auto FrameGraph::create(rhi::Device& device, GraphBuilder&& builder, rhi::Extent2D output, std::uint32_t framesInFlight)
    -> std::expected<std::unique_ptr<FrameGraph>, Error>
{
    // The pool refers to the graph's declarations, so the graph stays where it is created.
    std::unique_ptr<FrameGraph> graph{ new FrameGraph{ device, std::move(builder.m_declarations), std::move(builder.m_passes), output, framesInFlight } };
    if (auto built = graph->build(); !built)
        return std::unexpected{ std::move(built.error()) };
    return graph;
}

auto FrameGraph::build() -> std::expected<void, Error>
{
    auto plan = detail::compilePlan(m_declarations);
    if (!plan)
        return std::unexpected{ std::move(plan.error()) };
    m_order = plan->order;
    m_kinds.clear();
    for (const auto& planned : plan->entries)
        m_kinds.push_back(planned.kind);

    if (auto created = m_pool.createResources(*plan); !created)
        return created;

    for (const auto index : m_order)
    {
        if (auto created = m_passes[index]->createResources(m_pool); !created)
        {
            auto error = created.error();
            error.message = std::format("{}: {}", m_declarations.passName(index), error.message);
            return std::unexpected{ std::move(error) };
        }
    }
    m_target = m_declarations.find(frameTarget);
    m_afterFrame = detail::accessesAfterFrame(m_declarations, *plan);
    m_transitions = std::move(plan->transitions);
    m_endOfFrame = std::move(plan->endOfFrame);

    const auto queryCount = static_cast<std::uint32_t>(2 * m_order.size());
    for (std::uint32_t i = 0; i < m_pool.framesInFlight() && queryCount > 0; ++i)
    {
        auto pool = m_pool.device().createQueryPool({ .name = "FrameGraphTimestamps", .count = queryCount });
        if (!pool)
            return makeError(ErrorCode::ResourceCreationFailed, "Failed to create the frame graph's timestamp queries", pool.error());
        m_timers.push_back({ .pool = std::move(*pool) });
    }
    return {};
}

auto FrameGraph::readTimings(FrameTimer& timer) -> void
{
    timer.pending = false;
    auto timestamps = timer.pool.readTimestamps(0, timer.pool.count());
    if (!timestamps)
        return; // Not ready: keep the previous frame's timings

    m_timings.resize(m_order.size());
    for (std::size_t i = 0; i < m_order.size(); ++i)
    {
        m_timings[i] = {
            .name = std::string{ m_declarations.passName(m_order[i]) },
            .gpuMs = timer.pool.elapsedMs((*timestamps)[2 * i], (*timestamps)[2 * i + 1]),
            .cpuMs = timer.cpuMs[i],
        };
    }
}

auto FrameGraph::resized(rhi::Extent2D output) -> std::expected<void, Error>
{
    return m_pool.resize(output);
}

auto FrameGraph::resized(std::string_view scope, rhi::Extent2D extent) -> std::expected<void, Error>
{
    const auto index = m_declarations.findScope(scope);
    if (!index)
        return makeError(ErrorCode::InvalidGraph, std::format("The frame graph has no scope '{}'", scope));
    return m_pool.resize(*index, extent);
}

auto FrameGraph::resizeTexture(std::string_view name, rhi::Extent2D extent, std::uint32_t arrayLayers) -> std::expected<void, Error>
{
    const auto found = m_declarations.find(name);
    if (!found || !std::holds_alternative<TextureDesc>(m_declarations.entries()[found->index].info))
        return makeError(ErrorCode::InvalidGraph, std::format("The frame graph creates no texture '{}'", name));
    return m_pool.resizeTexture(found->index, extent, arrayLayers);
}

auto FrameGraph::prepare() -> std::expected<void, Error>
{
    for (const auto index : m_order)
    {
        if (auto prepared = m_passes[index]->prepare(m_pool); !prepared)
        {
            auto error = prepared.error();
            error.message = std::format("{}: {}", m_declarations.passName(index), error.message);
            return std::unexpected{ std::move(error) };
        }
    }
    return {};
}

auto FrameGraph::execute(const rhi::CommandBuffer& cmd, std::uint32_t frameIndex, rhi::ImageViewHandle target) -> void
{
    // The swapchain image changes every frame.
    if (m_target)
    {
        assert(target.isValid() && "The frame graph declares the frame target: execute needs the renderer's");
        m_pool.bind(*m_target, target);
    }

    // The renderer waited for the frame that last used this slot, so its timestamps are final.
    auto* timer = m_timers.empty() ? nullptr : &m_timers[frameIndex];
    if (timer)
    {
        if (timer->pending)
            readTimings(*timer);
        cmd.resetQueries(timer->pool, 0, timer->pool.count());
        timer->cpuMs.assign(m_order.size(), 0.0);
    }

    m_pool.beginFrame(frameIndex);
    for (std::size_t i = 0; i < m_order.size(); ++i)
    {
        const auto cpuStart = std::chrono::steady_clock::now();
        const auto index = m_order[i];
        auto& pass = *m_passes[index];
        cmd.beginLabel(m_declarations.passName(index));
        if (timer)
            cmd.writeTimestamp(timer->pool, static_cast<std::uint32_t>(2 * i), rhi::TimestampStage::TopOfPipe);

        recordTransitions(cmd, m_transitions[i]);
        const auto scope = m_declarations.passScope(index);
        const FrameInfo frameInfo{
            .cmd = cmd,
            .frameIndex = frameIndex,
            .extent = scope ? m_pool.scopeExtent(*scope) : m_pool.output(),
        };
        pass.execute(m_pool, frameInfo);

        if (timer)
        {
            cmd.writeTimestamp(timer->pool, static_cast<std::uint32_t>(2 * i + 1), rhi::TimestampStage::AllCommands);
            timer->cpuMs[i] = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - cpuStart).count();
        }
        cmd.endLabel();
    }
    recordTransitions(cmd, m_endOfFrame);
    m_pool.endFrame();
    if (timer)
        timer->pending = true;
}

auto FrameGraph::passes() const -> std::vector<RenderPass*>
{
    std::vector<RenderPass*> ordered;
    ordered.reserve(m_order.size());
    for (const auto index : m_order)
        ordered.push_back(m_passes[index].get());
    return ordered;
}

auto FrameGraph::describePasses() const -> std::vector<PassDescription>
{
    std::vector<PassDescription> ordered;
    ordered.reserve(m_order.size());
    for (const auto index : m_order)
    {
        const auto scope = m_declarations.passScope(index);
        ordered.push_back({
            .pass = m_passes[index].get(),
            .name = m_declarations.passName(index),
            .scope = scope ? std::string_view{ m_declarations.scopes()[*scope].name } : std::string_view{},
            .reads = m_declarations.reads(index),
            .writes = m_declarations.writes(index),
        });
    }
    return ordered;
}

auto FrameGraph::recordTransitions(const rhi::CommandBuffer& cmd,
    const std::vector<detail::Transition>& transitions) const -> void
{
    // One barrier command for the whole set.
    std::vector<rhi::ImageTransition> images;
    std::vector<rhi::MemoryDependency> memory;
    for (const auto& transition : transitions)
    {
        const auto toState = detail::toResourceState(transition.to);
        const bool isImage = m_kinds[transition.resource] == detail::ResourceKind::Image;
        // A fresh image was never accessed in a previous frame: its contents are undefined.
        const bool undefined = !transition.from || (isImage && transition.crossFrame && m_pool.isFreshAt(transition.resource));
        // Reads that skipped their barrier, in other states than 'from': the barrier waits for them too.
        if (!undefined)
        {
            for (const auto read : transition.alsoAfter)
                memory.push_back({ .before = detail::toResourceState(read), .after = toState });
        }
        if (!isImage)
        {
            memory.push_back({ .before = detail::toResourceState(*transition.from), .after = toState });
            continue;
        }
        const auto fromState = undefined ? rhi::ResourceState::unknown : detail::toResourceState(*transition.from);
        // An imported image bound by its view alone (a swapchain image) has no image handle.
        const auto& texture = m_pool.textureAt(transition.resource, transition.previous);
        auto& image = images.emplace_back(texture.view, fromState, toState);
        if (texture.image.isValid())
            image.target = texture.image;
    }
    cmd.transition(images, memory);
}
}
