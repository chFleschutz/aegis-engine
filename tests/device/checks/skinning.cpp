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
// Copies "Albedo" into a host-readable buffer at the end of the frame.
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

auto translation(float x, float y, float z) -> math::Float4x4
{
    auto model = math::Float4x4::identity();
    model[0, 3] = x;
    model[1, 3] = y;
    model[2, 3] = z;
    return model;
}

auto translationRows(float x, float y, float z) -> math::Float3x4
{
    return render_passes::detail::toModelRows(translation(x, y, z));
}
}

// GPU skinning on one path: a quad standing in front of the camera, its bottom edge weighted to a root joint and its
// top edge to a second joint, whose pose leans the top to one side, then to the other. The G-buffer must show the
// deformed quad (covering the side the top leans to, never the other) in every frame, as the skinned instance's two
// output vertex buffers take turns and frames in flight rotate; and an instance outside every view is not skinned, but
// one inside a shadow view alone is.
auto Harness::verifySkinning(bool gpuDriven) -> std::expected<void, std::string>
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
    auto cube = assets::Loader::load({ .device = *m_device, .defaults = *defaults }, paths::content() / "cube.obj");
    if (!cube)
        return std::unexpected{ std::format("Loading the engine cube: {}", assets::describe(cube.error())) };
    const auto material = cube->meshes.at(0).primitives.at(0).material.shared();

    // The quad faces the camera (-y), 0.5 wide and 2 high; z is up. Bottom on the root joint, top on the tip joint.
    const assets::SkinWeights onRoot{ .joints = { 0, 0, 0, 0 }, .weights = { 65535, 0, 0, 0 } };
    const assets::SkinWeights onTip{ .joints = { 1, 0, 0, 0 }, .weights = { 65535, 0, 0, 0 } };
    auto meshData = assets::MeshPreprocessor::process({
        .positions = { { -0.25f, 0.0f, -1.0f }, { 0.25f, 0.0f, -1.0f }, { -0.25f, 0.0f, 1.0f }, { 0.25f, 0.0f, 1.0f } },
        .skinWeights = { onRoot, onRoot, onTip, onTip },
        .indices = { 0, 1, 2, 2, 1, 3 },
    });
    if (!meshData)
        return std::unexpected{ std::format("Building the skinned quad: {}", assets::describe(meshData.error())) };
    auto mesh = assets::StaticMesh::create(*m_device, *meshData, "SkinnedQuad");
    if (!mesh)
        return std::unexpected{ std::format("Creating the skinned quad: {}", assets::describe(mesh.error())) };
    if (auto flushed = flushAndWait(); !flushed)
        return flushed;

    auto skeleton = std::make_shared<assets::Skeleton>();
    skeleton->joints.push_back({ .name = "Root", .inverseBind = translation(0.0f, 0.0f, 1.0f), .radius = 1.5f });
    skeleton->joints.push_back({ .name = "Tip", .parent = 0u, .inverseBind = translation(0.0f, 0.0f, -1.0f), .radius = 1.5f });
    // The palette of a pose that moves the tip 'lean' along x from its bind position.
    const auto leaning = [](float lean) { return std::vector{ translationRows(0.0f, 0.0f, 0.0f), translationRows(lean, 0.0f, 0.0f) }; };

    render_passes::InstanceStore store;
    const auto add = store.add({ .model = translationRows(0.0f, 0.0f, 0.0f), .mesh = *mesh, .material = material, .skeleton = skeleton, .palette = leaning(0.6f) },
        material->variant(), true);
    if (!add)
        return std::unexpected{ std::format("Adding the skinned quad: {}", render_graph::describe(add.error())) };
    const auto id = *add;

    auto readback = m_device->createBuffer({
        .name = "SkinningAlbedoReadback",
        .size = std::size_t{ extent.x } * extent.y * 4, // RGBA8
        .usage = rhi::BufferUsage::TransferDst,
        .memory = rhi::MemoryUsage::CpuRead,
    });
    if (!readback)
        return std::unexpected{ "Failed to create the skinning readback buffer" };

    std::expected<void, std::string> result;
    {
        render_passes::FrameSceneSource source;
        render_passes::PipelineLibrary pipelines;
        render_graph::GraphBuilder builder;
        builder.add<render_passes::SceneUpdatePass>(source, 0u);
        if (gpuDriven)
            builder.add<render_passes::InstanceUpdatePass>(source);
        auto& skinning = builder.add<render_passes::SkinningPass>(source, pipelines);
        if (gpuDriven)
        {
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
            return std::unexpected{ std::format("Compiling the skinning graph: {}", describe(created.error())) };
        }
        auto& graph = **created;

        // From 3 m in front of the quad, looking along +y at it, 60 degrees wide: a metre is about 18 texels.
        const math::Float3 eye{ 0.0f, -3.0f, 0.0f };
        const render_passes::FrameScene::Camera camera{
            .view = math::viewMatrix(eye, math::world::forward<float>),
            .projection = math::perspective(math::radians(60.0f), 1.0f, 0.1f, 100.0f),
            .position = eye,
            .cut = true,
        };
        // The texel world point (x, 0, z) lands on.
        const auto texelOf = [&](float x, float z) {
            const auto clip = camera.projection * camera.view * math::Float4{ x, 0.0f, z, 1.0f };
            return math::Uint2{ static_cast<std::uint32_t>((clip.x / clip.w * 0.5f + 0.5f) * static_cast<float>(extent.x)),
                static_cast<std::uint32_t>((clip.y / clip.w * 0.5f + 0.5f) * static_cast<float>(extent.y)) };
        };
        // Near the top, where a lean of 0.6 moves the quad 0.54 aside: right of it, left of it, and its middle near
        // the bottom, which barely moves.
        const auto right = texelOf(0.55f, 0.8f);
        const auto left = texelOf(-0.55f, 0.8f);
        const auto bottom = texelOf(0.0f, -0.8f);

        std::uint32_t frame{ 0 };
        std::vector<std::byte> pixels(std::size_t{ extent.x } * extent.y * 4);
        // A second view the graph draws nothing for, which only the SkinningPass reads: a shadow view looking at 'eye'
        // moved 100 m along x.
        std::optional<render_passes::FrameScene::Camera> shadowCamera;
        const auto render = [&]() -> std::expected<void, std::string> {
            render_passes::FrameScene scene{ .instances = store, .views = { { .name = "Main", .camera = camera } } };
            if (shadowCamera)
                scene.views.push_back({ .name = "Shadow", .camera = shadowCamera, .kind = render_passes::ViewKind::Shadow });
            const auto bound = source.bind(scene);
            if (auto prepared = graph.prepare(); !prepared)
                return std::unexpected{ std::format("Preparing frame {}: {}", frame, describe(prepared.error())) };
            if (auto updated = store.updateMaterials(*m_device, frame % framesInFlight, framesInFlight); !updated)
                return std::unexpected{ std::format("Updating the materials of frame {}: {}", frame, describe(updated.error())) };
            if (auto updated = store.updateSkinning(*m_device, frame % framesInFlight, framesInFlight); !updated)
                return std::unexpected{ std::format("Updating the skinning of frame {}: {}", frame, describe(updated.error())) };
            auto ran = submitAndWait("SkinningFrame", [&](const auto& cmd) { graph.execute(cmd, frame % framesInFlight, {}); });
            if (!ran)
                return std::unexpected{ ran.error() };
            store.endFrame();
            ++frame;
            m_device->get(*readback).read(pixels.data(), pixels.size());
            return {};
        };
        const auto covered = [&](math::Uint2 texel) {
            const auto offset = (std::size_t{ texel.y } * extent.x + texel.x) * 4;
            return std::any_of(pixels.begin() + static_cast<std::ptrdiff_t>(offset), pixels.begin() + static_cast<std::ptrdiff_t>(offset + 3),
                [](std::byte value) { return value != std::byte{ 0 }; });
        };
        const auto expectLean = [&](float lean) -> std::expected<void, std::string> {
            if (auto updated = store.update(id, { .model = translationRows(0.0f, 0.0f, 0.0f), .mesh = *mesh, .material = material, .skeleton = skeleton, .palette = leaning(lean) },
                    material->variant());
                !updated)
                return std::unexpected{ std::format("Posing the quad: {}", render_graph::describe(updated.error())) };
            // Each frame in flight's copies and both output vertex buffers.
            for (std::uint32_t i = 0; i < 2 * framesInFlight; ++i)
            {
                if (auto rendered = render(); !rendered)
                    return rendered;
                const bool leansRight = lean > 0.0f;
                if (skinning.skinnedCount() != 1)
                    return std::unexpected{ std::format("Frame {}: {} instances skinned, want 1", frame, skinning.skinnedCount()) };
                if (!covered(bottom) || covered(leansRight ? left : right) || !covered(leansRight ? right : left))
                {
                    return std::unexpected{ std::format("Frame {}, leaning {}: the quad covers its bottom {}, the right {}, the left {}", frame, lean,
                        covered(bottom), covered(right), covered(left)) };
                }
            }
            return {};
        };

        result = [&]() -> std::expected<void, std::string> {
            if (auto first = expectLean(0.6f); !first)
                return first;
            if (auto second = expectLean(-0.6f); !second)
                return second;

            // Moved out of the view: no view draws it, so it isn't skinned.
            if (auto updated = store.update(id, { .model = translationRows(100.0f, 0.0f, 0.0f), .mesh = *mesh, .material = material, .skeleton = skeleton, .palette = leaning(0.6f) },
                    material->variant());
                !updated)
                return std::unexpected{ std::format("Moving the quad: {}", render_graph::describe(updated.error())) };
            if (auto rendered = render(); !rendered)
                return rendered;
            if (skinning.skinnedCount() != 0 || covered(bottom))
                return std::unexpected{ std::format("Out of view: {} instances skinned, want none", skinning.skinnedCount()) };

            // In a shadow view only, as a character off screen casting its shadow onto it: skinned.
            const math::Float3 shadowEye{ 100.0f, -3.0f, 0.0f };
            shadowCamera = render_passes::FrameScene::Camera{
                .view = math::viewMatrix(shadowEye, math::world::forward<float>),
                .projection = camera.projection,
                .position = shadowEye,
            };
            if (auto rendered = render(); !rendered)
                return rendered;
            if (skinning.skinnedCount() != 1)
                return std::unexpected{ std::format("In a shadow view only: {} instances skinned, want 1", skinning.skinnedCount()) };
            return {};
        }();
        m_device->waitIdle();
    }
    m_device->free(*readback);
    if (!result)
        return std::unexpected{ std::format("Skinning ({}): {}", path, result.error()) };

    std::println("Skinning verified ({}): a quad leaning one way, then the other, then out of view and in a shadow view", path);
    return {};
}
}
