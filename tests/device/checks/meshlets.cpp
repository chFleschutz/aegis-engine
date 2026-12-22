module aegis.test;

import std;
import aegis.asset_library;
import aegis.asset_library.gpu;
import aegis.assets;
import aegis.assets.importers;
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
// Copies the G-buffer's "Albedo" into a host-readable buffer at the end of the frame.
class AlbedoReadbackPass : public render_graph::RenderPass
{
public:
    AlbedoReadbackPass(render_graph::ResourceDeclarations& declarations, rhi::BufferHandle readback) :
        m_albedo{ declarations.addReference(render_passes::names::albedo, render_graph::access::transferSrc) },
        m_readback{ readback }
    {
    }

    [[nodiscard]] auto name() const -> std::string_view override { return "Albedo Readback"; }

    auto execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void override
    {
        const auto extent = pool.extent(m_albedo);
        const std::array regions{ rhi::BufferImageCopy{ .extent = { extent.x, extent.y, 1 } } };
        frameInfo.cmd.copyImageToBuffer(pool.texture(m_albedo).image, pool.device().get(m_readback), regions);
    }

private:
    render_graph::ResourceId m_albedo;
    rhi::BufferHandle m_readback;
};
}

// A sloped quad under transforms that turn its normal differently from its other directions, on one path: it faces the
// camera in each case, so the middle of the view shows it. The GPU-driven path culls meshlets by their normal cones,
// which must keep it.
auto Harness::verifyScaledMeshlets(bool gpuDriven) -> std::expected<void, std::string>
{
    constexpr auto framesInFlight = renderer::Renderer::maxFramesInFlight;
    constexpr rhi::Extent2D extent{ 64, 64 };
    const std::string_view path{ gpuDriven ? "GPU-driven" : "CPU-driven" };

    const auto content = assets::ProjectStore::open({ .scan = { .roots = { { paths::content(), true } } } });
    if (!content)
        return std::unexpected{ std::format("Engine content: {}", assets::describe(content.error())) };
    auto templates = loadEngineTemplates(**content, paths::shaders());
    if (!templates)
        return std::unexpected{ std::format("Material templates: {}", describe(templates.error())) };
    auto defaults = assets::DefaultAssets::create(*m_device, *templates);
    if (!defaults)
        return std::unexpected{ std::format("Default assets: {}", assets::describe(defaults.error())) };
    // The engine cube, for its material.
    auto cube = loadModel({ .device = *m_device, .defaults = *defaults }, paths::content() / "cube.obj");
    if (!cube)
        return std::unexpected{ std::format("Loading the engine cube: {}", assets::describe(cube.error())) };
    const auto material = cube->meshes.at(0).primitives.at(0).material.shared();

    // 0.8 wide, rising 0.6 as it goes 0.6 back: its normal is (0, -1, 1) / sqrt(2). One flat meshlet, so a narrow cone.
    auto meshData = assets::MeshPreprocessor::process({
        .positions = { { -0.4f, -0.3f, -0.3f }, { 0.4f, -0.3f, -0.3f }, { -0.4f, 0.3f, 0.3f }, { 0.4f, 0.3f, 0.3f } },
        .indices = { 0, 1, 2, 2, 1, 3 },
    });
    if (!meshData)
        return std::unexpected{ std::format("Building the sloped quad: {}", assets::describe(meshData.error())) };
    auto mesh = assets::StaticMesh::create(*m_device, *meshData, "SlopedQuad");
    if (!mesh)
        return std::unexpected{ std::format("Creating the sloped quad: {}", assets::describe(mesh.error())) };
    if (auto flushed = flushAndWait(); !flushed)
        return flushed;

    // The camera is at 'direction' * 6 from the quad's middle. A cone axis turned like a point of the quad, not like
    // its normal, faces away from it in the stretched cases.
    struct Case
    {
        std::string_view name;
        math::Quat rotation;
        math::Float3 scale;
        math::Float3 direction;
    };
    const auto unrotated = math::Quat::identity();
    const auto turned = math::Quat::fromAxisAngle(math::world::up<float>, math::radians(90.0f)); // The quad faces +x then
    const std::array cases{
        Case{ "unscaled", unrotated, math::Float3{ 1.0f }, { 0.0f, -1.0f, 0.5f } },
        Case{ "stretched up", unrotated, { 1.0f, 1.0f, 5.0f }, { 0.0f, -1.0f, -2.0f } },
        Case{ "stretched back", unrotated, { 1.0f, 5.0f, 1.0f }, { 0.0f, 2.0f, 1.0f } },
        Case{ "stretched up, turned", turned, { 1.0f, 1.0f, 5.0f }, { 1.0f, 0.0f, -2.0f } },
        Case{ "stretched up, mirrored", unrotated, { -1.0f, 1.0f, 5.0f }, { 0.0f, -1.0f, -2.0f } },
        Case{ "squashed flat", unrotated, { 1.0f, 0.0f, 1.0f }, { 0.0f, -1.0f, 0.2f } },
    };

    auto readback = m_device->createBuffer({
        .name = "MeshletAlbedoReadback",
        .size = std::size_t{ extent.x } * extent.y * 4, // RGBA8
        .usage = rhi::BufferUsage::TransferDst,
        .memory = rhi::MemoryUsage::CpuRead,
    });
    if (!readback)
        return std::unexpected{ "Failed to create the sloped quad's readback buffer" };

    std::expected<void, std::string> result;
    {
        render_passes::InstanceStore store;
        render_passes::FrameSceneSource source;
        render_passes::PipelineLibrary pipelines;
        render_graph::GraphBuilder builder;
        builder.add<render_passes::SceneUpdatePass>(source, 0u);
        if (gpuDriven)
        {
            builder.add<render_passes::InstanceUpdatePass>(source);
            builder.add<render_passes::CullingPass>(source, pipelines);
            builder.add<render_passes::DrawCompactionPass>(source, pipelines);
            builder.add<render_passes::GpuDrivenGeometryPass>(source, pipelines);
        }
        else
        {
            builder.add<render_passes::GeometryPass>(source, pipelines).addRenderSystem<render_passes::StaticMeshRenderSystem>();
        }
        builder.add<AlbedoReadbackPass>(*readback);
        auto created = render_graph::FrameGraph::create(*m_device, std::move(builder), extent, framesInFlight);
        if (!created)
        {
            m_device->free(*readback);
            return std::unexpected{ std::format("Compiling the sloped quad's graph: {}", describe(created.error())) };
        }
        auto& graph = **created;

        std::uint32_t frame{ 0 };
        // Whether the middle of the view shows the quad.
        const auto drawn = [&](const Case& tested, bool orthographic) -> std::expected<bool, std::string> {
            const auto added = store.add({ .model = render_passes::detail::toModelRows(math::transformMatrix(math::Float3{}, tested.rotation, tested.scale)),
                                             .mesh = *mesh,
                                             .material = material },
                material->variant(), false);
            if (!added)
                return std::unexpected{ std::format("Adding the sloped quad: {}", render_graph::describe(added.error())) };
            const auto direction = math::normalize(tested.direction);
            const render_passes::FrameScene::Camera camera{
                .view = math::viewMatrix(direction * 6.0f, -direction),
                .projection = orthographic ? math::orthographic(2.0f, 2.0f, 0.1f, 100.0f) : math::perspective(math::radians(40.0f), 1.0f, 0.1f, 100.0f),
                .position = direction * 6.0f,
                .cut = true,
            };
            render_passes::FrameScene scene{ .instances = store, .views = { { .name = "Main", .camera = camera } } };
            const auto bound = source.bind(scene);
            if (auto prepared = graph.prepare(); !prepared)
                return std::unexpected{ std::format("Preparing frame {}: {}", frame, describe(prepared.error())) };
            if (auto updated = store.updateMaterials(*m_device, frame % framesInFlight, framesInFlight); !updated)
                return std::unexpected{ std::format("Updating the materials: {}", describe(updated.error())) };
            auto ran = submitAndWait("SlopedQuadFrame", [&](const auto& cmd) { graph.execute(cmd, frame % framesInFlight, {}); });
            if (!ran)
                return std::unexpected{ ran.error() };
            store.endFrame();
            ++frame;
            store.remove(*added);

            std::vector<std::byte> pixels(std::size_t{ extent.x } * extent.y * 4);
            m_device->get(*readback).read(pixels.data(), pixels.size());
            const auto middle = pixels.begin() + static_cast<std::ptrdiff_t>((std::size_t{ extent.y / 2 } * extent.x + extent.x / 2) * 4);
            return std::any_of(middle, middle + 3, [](std::byte value) { return value != std::byte{ 0 }; });
        };

        std::string missing;
        for (const auto& tested : cases)
        {
            for (const bool orthographic : { false, true })
            {
                const auto shown = drawn(tested, orthographic);
                if (!shown)
                {
                    result = std::unexpected{ shown.error() };
                    break;
                }
                if (!*shown)
                    missing += std::format("{}{} ({})", missing.empty() ? "" : ", ", tested.name, orthographic ? "orthographic" : "perspective");
            }
            if (!result)
                break;
        }
        if (result && !missing.empty())
            result = std::unexpected{ std::format("The quad faces the camera but is not drawn: {}", missing) };
        m_device->waitIdle();
    }
    m_device->free(*readback);
    if (!result)
        return std::unexpected{ std::format("Scaled meshlets ({}): {}", path, result.error()) };

    std::println("Scaled meshlets verified ({}): a sloped quad that faces the camera is drawn however it is scaled", path);
    return {};
}
}
