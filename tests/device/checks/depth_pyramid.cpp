module aegis.test;

import std;
import aegis.asset_library;
import aegis.asset_library.gpu;
import aegis.assets;
import aegis.math;
import aegis.paths;
import aegis.render_graph;
import aegis.render_passes;
import aegis.renderer;
import aegis.rhi;

namespace aegis::test
{
namespace
{
// Copies "Depth" and every mip of "DepthPyramid" into host-readable buffers at the end of the frame.
class DepthPyramidReadbackPass : public render_graph::RenderPass
{
public:
    DepthPyramidReadbackPass(render_graph::ResourceDeclarations& declarations, rhi::BufferHandle depth, rhi::BufferHandle pyramid) :
        m_depth{ declarations.addReference(render_passes::names::depth, render_graph::access::transferSrc) },
        m_pyramid{ declarations.addReference(render_passes::names::depthPyramid, render_graph::access::transferSrc) },
        m_depthReadback{ depth },
        m_pyramidReadback{ pyramid }
    {
    }

    [[nodiscard]] auto name() const -> std::string_view override { return "Depth Pyramid Readback"; }

    auto execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void override
    {
        const auto& device = pool.device();
        const auto extent = pool.extent(m_depth);
        const std::array depthRegion{ rhi::BufferImageCopy{ .extent = { extent.x, extent.y, 1 } } };
        frameInfo.cmd.copyImageToBuffer(pool.texture(m_depth).image, device.get(m_depthReadback), depthRegion);

        // The mips one after another, tightly packed (R32F).
        std::vector<rhi::BufferImageCopy> regions;
        std::size_t offset{ 0 };
        const auto image = pool.texture(m_pyramid).image;
        for (std::uint32_t mip = 0; mip < device.get(image).mipLevels(); ++mip)
        {
            const auto mipExtent = device.get(pool.mipView(m_pyramid, mip)).extent();
            regions.push_back({ .bufferOffset = offset, .mipLevel = mip, .extent = { mipExtent.x, mipExtent.y, 1 } });
            offset += std::size_t{ mipExtent.x } * mipExtent.y * sizeof(float);
        }
        frameInfo.cmd.copyImageToBuffer(image, device.get(m_pyramidReadback), regions);
    }

private:
    render_graph::ResourceId m_depth;
    render_graph::ResourceId m_pyramid;
    rhi::BufferHandle m_depthReadback;
    rhi::BufferHandle m_pyramidReadback;
};

// The level below 'below' (of 'extent') reduced to 'reduced': each texel the farthest of the 2x2 texels it covers, the
// last column and row also covering what an odd extent leaves over (depth_pyramid.slang's reference).
auto reduceToFarthest(std::span<const float> below, rhi::Extent2D extent, rhi::Extent2D reduced) -> std::vector<float>
{
    std::vector<float> result(std::size_t{ reduced.x } * reduced.y);
    for (std::uint32_t y = 0; y < reduced.y; ++y)
    {
        for (std::uint32_t x = 0; x < reduced.x; ++x)
        {
            const auto lastX = x == reduced.x - 1 ? extent.x - 1 : std::min(2 * x + 1, extent.x - 1);
            const auto lastY = y == reduced.y - 1 ? extent.y - 1 : std::min(2 * y + 1, extent.y - 1);
            float farthest{ math::nearDepth };
            for (auto by = std::min(2 * y, extent.y - 1); by <= lastY; ++by)
            {
                for (auto bx = std::min(2 * x, extent.x - 1); bx <= lastX; ++bx)
                    farthest = std::max(farthest, below[std::size_t{ by } * extent.x + bx], render_passes::detail::isNearerDepth);
            }
            result[std::size_t{ y } * reduced.x + x] = farthest;
        }
    }
    return result;
}
}

// The GPU-driven path's depth pyramid against a reduction on the CPU of the same frame's "Depth": the engine cube,
// turned 45 degrees so its two faces recede from the camera, fills the middle of a view with an odd extent in both
// dimensions, so the leftover columns and rows fold into edge texels at several mips. Every texel of every mip must
// equal the reference exactly: the largest of floats is exact.
auto Harness::verifyDepthPyramid() -> std::expected<void, std::string>
{
    constexpr auto framesInFlight = renderer::Renderer::maxFramesInFlight;
    constexpr rhi::Extent2D extent{ 67, 45 };
    const auto mipExtents = render_passes::detail::depthPyramidExtents(extent);

    const auto content = assets::ProjectStore::open({ .scan = { .roots = { { paths::content(), true } } } });
    if (!content)
        return std::unexpected{ std::format("Engine content: {}", assets::describe(content.error())) };
    auto templates = loadEngineTemplates(**content, paths::shaders());
    if (!templates)
        return std::unexpected{ std::format("Material templates: {}", describe(templates.error())) };
    auto defaults = assets::DefaultAssets::create(*m_device, *templates);
    if (!defaults)
        return std::unexpected{ std::format("Default assets: {}", assets::describe(defaults.error())) };
    auto cube = loadModel({ .device = *m_device, .defaults = *defaults },
        paths::content() / "cube.obj");
    if (!cube)
        return std::unexpected{ std::format("Loading the engine cube: {}", assets::describe(cube.error())) };
    if (auto flushed = flushAndWait(); !flushed)
        return flushed;

    const auto& primitive = cube->meshes.at(0).primitives.at(0);
    const auto material = primitive.material.shared();
    render_passes::InstanceStore store;
    auto model = math::Float4x4::identity(); // 45 degrees about z (up)
    const auto turn = std::sqrt(0.5f);
    model[0, 0] = turn;
    model[0, 1] = -turn;
    model[1, 0] = turn;
    model[1, 1] = turn;
    if (auto id = store.add({ .model = render_passes::detail::toModelRows(model), .mesh = primitive.mesh.shared(), .material = material },
            material->variant(), true);
        !id)
        return std::unexpected{ std::format("Adding the cube: {}", render_graph::describe(id.error())) };

    std::size_t pyramidTexels{ 0 };
    for (const auto mip : mipExtents)
        pyramidTexels += std::size_t{ mip.x } * mip.y;
    const auto depthTexels = std::size_t{ extent.x } * extent.y;
    auto depthReadback = m_device->createBuffer({
        .name = "DepthReadback",
        .size = depthTexels * sizeof(float), // D32_SFLOAT
        .usage = rhi::BufferUsage::TransferDst,
        .memory = rhi::MemoryUsage::CpuRead,
    });
    auto pyramidReadback = m_device->createBuffer({
        .name = "DepthPyramidReadback",
        .size = pyramidTexels * sizeof(float),
        .usage = rhi::BufferUsage::TransferDst,
        .memory = rhi::MemoryUsage::CpuRead,
    });
    const auto freeReadbacks = [&] {
        if (depthReadback)
            m_device->free(*depthReadback);
        if (pyramidReadback)
            m_device->free(*pyramidReadback);
    };
    if (!depthReadback || !pyramidReadback)
    {
        freeReadbacks();
        return std::unexpected{ "Failed to create the depth pyramid readback buffers" };
    }

    std::expected<void, std::string> result;
    {
        render_passes::FrameSceneSource source;
        render_passes::PipelineLibrary pipelines;
        render_graph::GraphBuilder builder;
        builder.add<render_passes::SceneUpdatePass>(source); // No jitter
        builder.add<render_passes::InstanceUpdatePass>(source);
        builder.add<render_passes::CullingPass>(source, pipelines);
        builder.add<render_passes::DrawCompactionPass>(source, pipelines);
        builder.add<render_passes::GpuDrivenGeometryPass>(source, pipelines);
        builder.add<render_passes::DepthPyramidPass>(pipelines);
        builder.add<DepthPyramidReadbackPass>(*depthReadback, *pyramidReadback);
        auto created = render_graph::FrameGraph::create(*m_device, std::move(builder), extent, framesInFlight);
        if (!created)
        {
            freeReadbacks();
            return std::unexpected{ std::format("Compiling the depth pyramid graph: {}", describe(created.error())) };
        }
        auto& graph = **created;

        result = [&]() -> std::expected<void, std::string> {
            // The camera looks along the world's forward axis (+y; z is up) at the cube's front edge, close enough that
            // the cube spans the view's width; the sky shows above and below its receding sides.
            const math::Float3 position{ 0.0f, -1.2f, 0.0f };
            const render_passes::FrameScene scene{
                .instances = store,
                .views = { {
                    .name = "Main",
                    .camera = render_passes::FrameScene::Camera{
                        .view = math::viewMatrix(position, math::world::forward<float>),
                        .projection = math::perspective(math::radians(60.0f), static_cast<float>(extent.x) / static_cast<float>(extent.y), 0.1f, 100.0f),
                        .position = position,
                        .cut = true,
                    },
                } },
            };
            const auto bound = source.bind(scene);
            if (auto prepared = graph.prepare(); !prepared)
                return std::unexpected{ std::format("Preparing the frame: {}", describe(prepared.error())) };
            if (auto updated = store.updateMaterials(*m_device, 0, framesInFlight); !updated)
                return std::unexpected{ std::format("Updating the materials: {}", describe(updated.error())) };
            // The graph declares no frame target: nothing to bind
            if (auto ran = submitAndWait("DepthPyramidFrame", [&](const auto& cmd) { graph.execute(cmd, 0, {}); }); !ran)
                return ran;

            std::vector<float> depth(depthTexels);
            m_device->get(*depthReadback).read(reinterpret_cast<std::byte*>(depth.data()), depth.size() * sizeof(float));
            std::vector<float> pyramid(pyramidTexels);
            m_device->get(*pyramidReadback).read(reinterpret_cast<std::byte*>(pyramid.data()), pyramid.size() * sizeof(float));

            // A target nothing drew would match a reduction of itself: the cube must cover part of the view at more
            // than one depth, and the sky the rest.
            const auto [nearest, farthest] = std::ranges::minmax(depth, render_passes::detail::isNearerDepth);
            const auto cubeTexels = std::ranges::count_if(depth, [&](float d) { return render_passes::detail::isNearerDepth(d, farthest); });
            const auto cubeDepths = std::set<float>(depth.begin(), depth.end()).size();
            if (!render_passes::detail::isNearerDepth(nearest, farthest) || cubeTexels == 0 || std::cmp_equal(cubeTexels, depthTexels) || cubeDepths < 16)
            {
                return std::unexpected{ std::format("The cube covers {} of {} depth texels at {} depths, in [{}, {}]: too little to check the pyramid",
                    cubeTexels, depthTexels, cubeDepths, nearest, farthest) };
            }

            std::vector<float> below = depth;
            auto belowExtent = extent;
            std::size_t offset{ 0 };
            for (std::size_t mip = 0; mip < mipExtents.size(); ++mip)
            {
                const auto mipExtent = mipExtents[mip];
                const auto expected = reduceToFarthest(below, belowExtent, mipExtent);
                const std::span actual{ pyramid.data() + offset, expected.size() };
                for (std::size_t texel = 0; texel < expected.size(); ++texel)
                {
                    if (!(actual[texel] == expected[texel]))
                    {
                        return std::unexpected{ std::format("Depth pyramid mip {} ({}x{}) texel ({}, {}) is {}, want {}", mip,
                            mipExtent.x, mipExtent.y, texel % mipExtent.x, texel / mipExtent.x, actual[texel], expected[texel]) };
                    }
                }
                below = expected;
                belowExtent = mipExtent;
                offset += expected.size();
            }
            return {};
        }();
        m_device->waitIdle();
    }
    freeReadbacks();
    if (!result)
        return std::unexpected{ std::format("Depth pyramid: {}", result.error()) };
    std::println("Depth pyramid: every mip of a {}x{} view matches the reduction of its depth", extent.x, extent.y);
    return {};
}
}
