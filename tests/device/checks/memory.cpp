module aegis.test;

import std;
import aegis.render_graph;
import aegis.rhi;

namespace aegis::test
{
namespace
{
constexpr rhi::Extent2D memoryOutput{ 640, 360 };
constexpr std::size_t uniformsSize{ 1000 };
constexpr std::uint32_t framesInFlight{ 2 };

// Creates one resource of each kind whose size the pool reports: a frame texture, a persistent one of a fixed size, a
// history pair, a per-frame buffer, and an imported texture and buffer, whose memory the graph doesn't own.
class MemoryProbePass : public render_graph::RenderPass
{
public:
    explicit MemoryProbePass(render_graph::ResourceDeclarations& declarations) :
        m_frame{ declarations.addTexture("MemoryFrame", render_graph::access::colorAttachment, { .format = rhi::Format::RGBA16_SFLOAT }) },
        m_atlas{ declarations.addTexture("MemoryAtlas", render_graph::access::depthAttachment,
            { .format = rhi::Format::D32_SFLOAT, .extent = { 1024, 1024 }, .lifetime = render_graph::Lifetime::Persistent }) },
        m_history{ declarations.addTexture("MemoryHistory", render_graph::access::colorAttachment,
            { .format = rhi::Format::RGBA8_UNORM, .outputScale = 0.5f, .lifetime = render_graph::Lifetime::History }) },
        m_uniforms{ declarations.addBuffer("MemoryUniforms", render_graph::access::hostWrite, { .size = uniformsSize, .perFrame = true }) },
        m_importedTexture{ declarations.importTexture("MemoryImported", render_graph::access::sampledFragment,
            { .format = rhi::Format::RGBA8_UNORM, .before = render_graph::access::sampledFragment, .after = render_graph::access::sampledFragment }) },
        m_importedBuffer{ declarations.importBuffer("MemoryImportedBuffer", render_graph::access::shaderRead, {}) }
    {
    }

    [[nodiscard]] auto name() const -> std::string_view override { return "MemoryProbe"; }
    auto execute(render_graph::ResourcePool&, const render_graph::FrameInfo&) -> void override {}

    render_graph::ResourceId m_frame;
    render_graph::ResourceId m_atlas;
    render_graph::ResourceId m_history;
    render_graph::ResourceId m_uniforms;
    render_graph::ResourceId m_importedTexture;
    render_graph::ResourceId m_importedBuffer;
};

// Reads the history pair's previous image, so the check can reach both of its images.
class MemoryReaderPass : public render_graph::RenderPass
{
public:
    explicit MemoryReaderPass(render_graph::ResourceDeclarations& declarations) :
        m_previous{ declarations.addHistoryReference("MemoryHistory", render_graph::access::sampledFragment) },
        m_frame{ declarations.addReference("MemoryFrame", render_graph::access::sampledFragment) }
    {
    }

    [[nodiscard]] auto name() const -> std::string_view override { return "MemoryReader"; }
    auto execute(render_graph::ResourcePool&, const render_graph::FrameInfo&) -> void override {}

    render_graph::ResourceId m_previous;
    render_graph::ResourceId m_frame;
};

auto heapsSummary(const rhi::MemoryStats& stats) -> std::string
{
    std::string summary{ std::format("budget from the {}", stats.budgetFromDriver ? "driver (VK_EXT_memory_budget)" : "VMA's estimate") };
    for (std::size_t heap = 0; heap < stats.heaps.size(); ++heap)
    {
        const auto& h = stats.heaps[heap];
        summary += std::format("\n  heap {}{}: size {} MiB, blocks {} KiB, allocations {} KiB ({}), usage {} MiB, budget {} MiB", heap,
            h.deviceLocal ? " (device-local)" : "", h.size >> 20, h.blockBytes >> 10, h.allocationBytes >> 10, h.allocationCount,
            h.usage >> 20, h.budget >> 20);
    }
    return summary;
}

// Every heap's numbers are consistent: allocations inside blocks, usage and budget within the heap.
auto checkHeaps(const rhi::MemoryStats& stats) -> std::expected<void, std::string>
{
    if (stats.heaps.empty())
        return std::unexpected{ "the device reports no memory heap" };
    if (std::ranges::none_of(stats.heaps, &rhi::MemoryHeapStats::deviceLocal))
        return std::unexpected{ "the device reports no device-local heap" };
    for (std::size_t heap = 0; heap < stats.heaps.size(); ++heap)
    {
        const auto& h = stats.heaps[heap];
        if (h.size == 0)
            return std::unexpected{ std::format("heap {} has no size", heap) };
        if (h.allocationBytes > h.blockBytes)
            return std::unexpected{ std::format("heap {}: {} bytes of allocations in {} bytes of blocks", heap, h.allocationBytes, h.blockBytes) };
        if (h.usage > h.size)
            return std::unexpected{ std::format("heap {}: usage {} is over its size {}", heap, h.usage, h.size) };
        if (h.budget > h.size)
            return std::unexpected{ std::format("heap {}: budget {} is over its size {}", heap, h.budget, h.size) };
    }
    return {};
}

auto allocatedBytes(const rhi::MemoryStats& stats, bool deviceLocalOnly) -> std::uint64_t
{
    std::uint64_t total{ 0 };
    for (const auto& heap : stats.heaps)
    {
        if (!deviceLocalOnly || heap.deviceLocal)
            total += heap.allocationBytes;
    }
    return total;
}

// What the pool reports for each kind of resource, against the images and buffers behind them.
auto checkPoolSizes(const rhi::Device& device, render_graph::FrameGraph& graph, const MemoryProbePass& probe,
    const MemoryReaderPass& reader) -> std::expected<void, std::string>
{
    const auto& pool = graph.pool();
    const auto imageSize = [&](rhi::ImageHandle image) { return device.get(image).memorySize(); };

    const auto frame = pool.memorySize(probe.m_frame);
    const auto frameExtent = pool.extent(probe.m_frame);
    if (frame != imageSize(pool.texture(probe.m_frame).image))
        return std::unexpected{ std::format("\"MemoryFrame\" counts {} bytes, its image's allocation {}", frame, imageSize(pool.texture(probe.m_frame).image)) };
    if (frame < std::size_t{ frameExtent.x } * frameExtent.y * 8)
        return std::unexpected{ std::format("\"MemoryFrame\" counts {} bytes, less than its {}x{} RGBA16 texels take", frame, frameExtent.x, frameExtent.y) };
    if (pool.memorySize(reader.m_frame) != frame)
        return std::unexpected{ "A reference to \"MemoryFrame\" counts another size than the texture" };

    const auto atlas = pool.memorySize(probe.m_atlas);
    if (atlas < std::size_t{ 1024 } * 1024 * 4)
        return std::unexpected{ std::format("\"MemoryAtlas\" counts {} bytes, less than its 1024x1024 D32 texels take", atlas) };

    const auto history = pool.memorySize(probe.m_history);
    const auto current = imageSize(pool.texture(probe.m_history).image);
    const auto previous = imageSize(pool.texture(reader.m_previous).image);
    if (pool.texture(probe.m_history).image == pool.texture(reader.m_previous).image)
        return std::unexpected{ "The history pair's current and previous images are one image" };
    if (history != current + previous)
        return std::unexpected{ std::format("The history pair counts {} bytes, its two images {} and {}", history, current, previous) };
    if (pool.memorySize(reader.m_previous) != history)
        return std::unexpected{ "A history reference counts another size than its pair" };

    const auto uniforms = pool.memorySize(probe.m_uniforms);
    if (uniforms != pool.buffer(probe.m_uniforms).size())
        return std::unexpected{ "The per-frame buffer counts another size than its buffer's allocation" };
    if (uniforms < uniformsSize * framesInFlight)
        return std::unexpected{ std::format("The per-frame buffer counts {} bytes, less than its {} copies of {}", uniforms, framesInFlight, uniformsSize) };

    if (pool.memorySize(probe.m_importedTexture) != 0 || pool.memorySize(probe.m_importedBuffer) != 0)
        return std::unexpected{ "An imported resource counts memory the graph doesn't own" };

    if (const auto total = pool.totalMemorySize(); total != frame + atlas + history + uniforms)
        return std::unexpected{ std::format("The graph's total is {} bytes, its resources add up to {}", total, frame + atlas + history + uniforms) };

    // A texture resized at run time counts its current size.
    if (auto resized = graph.resizeTexture("MemoryAtlas", { 1, 1 }, 1); !resized)
        return std::unexpected{ std::format("Resizing \"MemoryAtlas\": {}", render_graph::describe(resized.error())) };
    const auto shrunk = pool.memorySize(probe.m_atlas);
    if (shrunk >= atlas || shrunk != imageSize(pool.texture(probe.m_atlas).image))
        return std::unexpected{ std::format("\"MemoryAtlas\" resized to 1x1 counts {} bytes, was {}", shrunk, atlas) };
    return {};
}

// Submits nothing on the graphics queue and waits for it, then reports the timeline reached: what the device frees
// only once the GPU is done with it (a resource freed before) goes.
auto releaseRetired(rhi::Device& device) -> std::expected<void, std::string>
{
    auto pool = device.createCommandPool({ .name = "MemoryRelease", .queueFamily = device.graphicsQueue().family() });
    if (!pool)
        return std::unexpected{ "failed to create a command pool" };
    auto cmd = device.createCommandBuffer({ .name = "MemoryRelease", .pool = *pool });
    if (!cmd)
        return std::unexpected{ "failed to create a command buffer" };
    if (!cmd->begin(true) || !cmd->end())
        return std::unexpected{ "failed to record the command buffer" };
    auto submitted = device.graphicsQueue().submit(*cmd);
    if (!submitted || !device.graphicsQueue().wait(*submitted))
        return std::unexpected{ "failed to submit and wait" };
    device.setFrameCompleted(*submitted);
    return {};
}

auto checkMemory(rhi::Device& device) -> std::expected<void, std::string>
{
    const auto before = device.memoryStats();
    std::println("Memory before the graph: {}", heapsSummary(before));
    if (auto heaps = checkHeaps(before); !heaps)
        return heaps;
    if (before.budgetFromDriver != device.capabilities().memoryBudget)
        return std::unexpected{ "MemoryStats::budgetFromDriver differs from the device's memory budget capability" };

    {
        render_graph::GraphBuilder builder;
        const auto& probe = builder.add<MemoryProbePass>();
        const auto& reader = builder.add<MemoryReaderPass>();
        auto created = render_graph::FrameGraph::create(device, std::move(builder), memoryOutput, framesInFlight);
        if (!created)
            return std::unexpected{ std::format("Compiling the memory graph: {}", render_graph::describe(created.error())) };
        auto& graph = **created;

        const auto withGraph = device.memoryStats();
        std::println("Memory with the graph ({} bytes): {}", graph.pool().totalMemorySize(), heapsSummary(withGraph));
        if (auto heaps = checkHeaps(withGraph); !heaps)
            return heaps;

        // The graph's resources are allocations of the device's heaps, their textures of the device-local ones.
        const auto total = graph.pool().totalMemorySize();
        std::size_t textures{ 0 };
        const auto described = graph.pool().describe();
        for (std::uint32_t entry = 0; entry < described.size(); ++entry)
        {
            if (described[entry].texture)
                textures += graph.pool().memorySize(render_graph::ResourceId{ entry });
        }
        if (textures > allocatedBytes(withGraph, true))
            return std::unexpected{ std::format("The graph's textures take {} bytes, more than the device-local heaps' allocations ({})", textures, allocatedBytes(withGraph, true)) };
        if (total > allocatedBytes(withGraph, false))
            return std::unexpected{ std::format("The graph's resources take {} bytes, more than every heap's allocations ({})", total, allocatedBytes(withGraph, false)) };
        if (allocatedBytes(withGraph, false) - allocatedBytes(before, false) != total)
            return std::unexpected{ std::format("Creating the graph allocated {} bytes, its resources take {}",
                allocatedBytes(withGraph, false) - allocatedBytes(before, false), total) };

        if (auto sizes = checkPoolSizes(device, graph, probe, reader); !sizes)
            return sizes;
        device.waitIdle();
    }

    // The graph's memory goes back once the GPU is done with what it freed.
    if (auto released = releaseRetired(device); !released)
        return std::unexpected{ std::format("Releasing the graph's resources: {}", released.error()) };
    const auto after = device.memoryStats();
    if (auto heaps = checkHeaps(after); !heaps)
        return heaps;
    if (allocatedBytes(after, false) != allocatedBytes(before, false))
        return std::unexpected{ std::format("{} bytes are allocated after the graph went, {} before it", allocatedBytes(after, false), allocatedBytes(before, false)) };
    return {};
}
}

auto runMemory(const Options&) -> int
{
    auto context = rhi::Context::create({ .appName = "MemoryTest" });
    if (!context)
    {
        std::println("Failed to create the rhi context: {}", rhi::describe(context.error()));
        return 1;
    }
    auto device = (*context)->createDevice({});
    if (!device)
    {
        std::println("Failed to create the rhi device: {}", rhi::describe(device.error()));
        return 1;
    }

    if (auto checked = checkMemory(**device); !checked)
    {
        std::println("Memory check failed: {}", checked.error());
        return 1;
    }
    std::println("Memory verified: every heap within its size, the graph's resources sized as allocated and released with it");

    if (const auto errors = rhi::Context::validationErrorCount(); errors > 0)
    {
        std::println("Validation failed: {} errors reported (see stderr)", errors);
        return 1;
    }
    return 0;
}
}
