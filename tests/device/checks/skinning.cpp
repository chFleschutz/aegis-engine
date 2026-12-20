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
// Copies the G-buffer's "Albedo" and "MotionVectors" into host-readable buffers at the end of the frame.
class GBufferReadbackPass : public render_graph::RenderPass
{
public:
    GBufferReadbackPass(render_graph::ResourceDeclarations& declarations, rhi::BufferHandle albedo, rhi::BufferHandle motion) :
        m_albedo{ declarations.addReference(render_passes::names::albedo, render_graph::access::transferSrc) },
        m_motion{ declarations.addReference(render_passes::names::motionVectors, render_graph::access::transferSrc) },
        m_albedoReadback{ albedo },
        m_motionReadback{ motion }
    {
    }

    [[nodiscard]] auto name() const -> std::string_view override { return "G-Buffer Readback"; }

    auto execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void override
    {
        const auto extent = pool.extent(m_albedo);
        const std::array regions{ rhi::BufferImageCopy{ .extent = { extent.x, extent.y, 1 } } };
        frameInfo.cmd.copyImageToBuffer(pool.texture(m_albedo).image, pool.device().get(m_albedoReadback), regions);
        frameInfo.cmd.copyImageToBuffer(pool.texture(m_motion).image, pool.device().get(m_motionReadback), regions);
    }

private:
    render_graph::ResourceId m_albedo;
    render_graph::ResourceId m_motion;
    rhi::BufferHandle m_albedoReadback;
    rhi::BufferHandle m_motionReadback;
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

// A skeleton of 'joints'. The checks make theirs here only: Clang 22 with libstdc++ fails a second make_shared<Skeleton>
// call site in this file ("definition with same mangled name"), as aegis.world's EnTT headers declare std again.
auto makeSkeleton(std::vector<assets::Joint> joints) -> std::shared_ptr<assets::Skeleton>
{
    return std::make_shared<assets::Skeleton>(assets::Skeleton{ .joints = std::move(joints) });
}
}

// GPU skinning on one path: a quad standing in front of the camera, its bottom edge weighted to a root joint and its
// top edge to a second joint, whose pose leans the top to one side, then to the other, beside a second quad all on the
// root joint, which stays still. The G-buffer must show the deformed quad (covering the side the top leans to, never
// the other) in every frame, as the skinned instance's two output vertex buffers take turns and frames in flight
// rotate; and an instance outside every view is not skinned, but one inside a shadow view alone is.
// Its motion vectors start from its previous pose: the top moves in the frame the pose changes, and nothing moves in
// the next ones, nor in the instance's first frame, nor in the first frame after one it was skipped in (its other
// output buffer holds no previous pose then); the still quad never moves.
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
    auto cube = loadModel({ .device = *m_device, .defaults = *defaults }, paths::content() / "cube.obj");
    if (!cube)
        return std::unexpected{ std::format("Loading the engine cube: {}", assets::describe(cube.error())) };
    const auto material = cube->meshes.at(0).primitives.at(0).material.shared();

    // The quad faces the camera (-y), 0.5 wide and 2 high; z is up. Bottom on the root joint, top on the tip joint.
    // The still quad, as high and 0.4 wide, stands at x = -1.2, all on the root joint.
    const assets::SkinWeights onRoot{ .joints = { 0, 0, 0, 0 }, .weights = { 65535, 0, 0, 0 } };
    const assets::SkinWeights onTip{ .joints = { 1, 0, 0, 0 }, .weights = { 65535, 0, 0, 0 } };
    auto meshData = assets::MeshPreprocessor::process({
        .positions = { { -0.25f, 0.0f, -1.0f }, { 0.25f, 0.0f, -1.0f }, { -0.25f, 0.0f, 1.0f }, { 0.25f, 0.0f, 1.0f },
            { -1.4f, 0.0f, -1.0f }, { -1.0f, 0.0f, -1.0f }, { -1.4f, 0.0f, 1.0f }, { -1.0f, 0.0f, 1.0f } },
        .skinWeights = { onRoot, onRoot, onTip, onTip, onRoot, onRoot, onRoot, onRoot },
        .indices = { 0, 1, 2, 2, 1, 3, 4, 5, 6, 6, 5, 7 },
    });
    if (!meshData)
        return std::unexpected{ std::format("Building the skinned quad: {}", assets::describe(meshData.error())) };
    auto mesh = assets::StaticMesh::create(*m_device, *meshData, "SkinnedQuad");
    if (!mesh)
        return std::unexpected{ std::format("Creating the skinned quad: {}", assets::describe(mesh.error())) };
    if (auto flushed = flushAndWait(); !flushed)
        return flushed;

    const auto skeleton = makeSkeleton({
        { .name = "Root", .inverseBind = translation(0.0f, 0.0f, 1.0f), .radius = 1.5f },
        { .name = "Tip", .parent = 0u, .inverseBind = translation(0.0f, 0.0f, -1.0f), .radius = 1.5f },
    });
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
    auto motionReadback = m_device->createBuffer({
        .name = "SkinningMotionReadback",
        .size = std::size_t{ extent.x } * extent.y * 4, // RG16_SFLOAT
        .usage = rhi::BufferUsage::TransferDst,
        .memory = rhi::MemoryUsage::CpuRead,
    });
    if (!motionReadback)
    {
        m_device->free(*readback);
        return std::unexpected{ "Failed to create the skinning motion readback buffer" };
    }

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
        builder.add<GBufferReadbackPass>(*readback, *motionReadback);
        auto created = render_graph::FrameGraph::create(*m_device, std::move(builder), extent, framesInFlight);
        if (!created)
        {
            m_device->free(*readback);
            m_device->free(*motionReadback);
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
        const auto still = texelOf(-1.2f, 0.0f); // The still quad's middle

        // Where the camera of the main view is this frame.
        auto mainCamera = camera;

        std::uint32_t frame{ 0 };
        std::vector<std::byte> pixels(std::size_t{ extent.x } * extent.y * 4);
        std::vector<std::uint16_t> motion(std::size_t{ extent.x } * extent.y * 2);
        // A second view the graph draws nothing for, which only the SkinningPass reads: a shadow view looking at 'eye'
        // moved 100 m along x.
        std::optional<render_passes::FrameScene::Camera> shadowCamera;
        const auto render = [&]() -> std::expected<void, std::string> {
            render_passes::FrameScene scene{ .instances = store, .views = { { .name = "Main", .camera = mainCamera } } };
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
            m_device->get(*motionReadback).read(reinterpret_cast<std::byte*>(motion.data()), motion.size() * 2);
            return {};
        };
        // The motion vector at 'texel', in uv.
        const auto motionAt = [&](math::Uint2 texel) {
            const auto offset = (std::size_t{ texel.y } * extent.x + texel.x) * 2;
            return math::Float2{ halfToFloat(motion[offset]), halfToFloat(motion[offset + 1]) };
        };
        // The motion of the leaning quad's point (x, 0, z) when its lean changed by 'leanChange' since the last frame:
        // the top moves all of it, the bottom none.
        const auto leanMotion = [&](float x, float z, float leanChange) {
            const auto clip = [&](float px) { return camera.projection * camera.view * math::Float4{ px, 0.0f, z, 1.0f }; };
            return render_passes::detail::motionVector(clip(x), clip(x - leanChange * (z + 1.0f) * 0.5f));
        };
        // The leaning quad's top (at 'top', world point (x, 0, 0.8)) moved by 'leanChange' since the last frame, and
        // the still quad not at all. No motion is exactly none: the same vertices through the same matrices.
        const auto expectMotion = [&](std::string_view when, math::Uint2 top, float x, float leanChange) -> std::expected<void, std::string> {
            const auto stillMotion = motionAt(still);
            if (stillMotion != math::Float2{})
                return std::unexpected{ std::format("Frame {}, {}: the still quad's motion is ({}, {}), want none", frame, when, stillMotion.x, stillMotion.y) };
            const auto actual = motionAt(top);
            const auto expected = leanChange == 0.0f ? math::Float2{} : leanMotion(x, 0.8f, leanChange);
            // The texel's centre is up to half a texel from the point, where the lean moves about 3% less or more.
            const float tolerance = 0.1f * math::length(expected);
            const bool near = std::isfinite(actual.x) && std::isfinite(actual.y) && std::abs(actual.x - expected.x) <= tolerance &&
                              std::abs(actual.y - expected.y) <= tolerance;
            if (!near)
            {
                return std::unexpected{ std::format("Frame {}, {}: the top's motion is ({}, {}), want ({}, {})", frame, when, actual.x, actual.y,
                    expected.x, expected.y) };
            }
            return {};
        };
        const auto covered = [&](math::Uint2 texel) {
            const auto offset = (std::size_t{ texel.y } * extent.x + texel.x) * 4;
            return std::any_of(pixels.begin() + static_cast<std::ptrdiff_t>(offset), pixels.begin() + static_cast<std::ptrdiff_t>(offset + 3),
                [](std::byte value) { return value != std::byte{ 0 }; });
        };
        // 'previousLean': the pose of the frame before, which the first frame's motion starts from.
        const auto expectLean = [&](float lean, float previousLean) -> std::expected<void, std::string> {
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
                // The pose moves in the first frame, then holds.
                if (auto moved = expectMotion(std::format("leaning {}", lean), leansRight ? right : left, leansRight ? 0.55f : -0.55f,
                        i == 0 ? lean - previousLean : 0.0f);
                    !moved)
                    return moved;
            }
            return {};
        };

        result = [&]() -> std::expected<void, std::string> {
            // Its first frame has no previous pose: no motion.
            if (auto first = expectLean(0.6f, 0.6f); !first)
                return first;
            if (auto second = expectLean(-0.6f, 0.6f); !second)
                return second;

            // The camera looks away while the pose changes, so the quad is not skinned, then back (a cut: the camera
            // brings no motion). Its other output buffer holds the pose of two frames ago, not the last frame's: no
            // motion.
            mainCamera.view = math::viewMatrix(math::Float3{ 100.0f, -3.0f, 0.0f }, math::world::forward<float>);
            mainCamera.position = { 100.0f, -3.0f, 0.0f };
            if (auto updated = store.update(id, { .model = translationRows(0.0f, 0.0f, 0.0f), .mesh = *mesh, .material = material, .skeleton = skeleton, .palette = leaning(0.6f) },
                    material->variant());
                !updated)
                return std::unexpected{ std::format("Posing the quad: {}", render_graph::describe(updated.error())) };
            if (auto rendered = render(); !rendered)
                return rendered;
            if (skinning.skinnedCount() != 0)
                return std::unexpected{ std::format("Looking away: {} instances skinned, want none", skinning.skinnedCount()) };
            mainCamera = camera;
            if (auto rendered = render(); !rendered)
                return rendered;
            if (skinning.skinnedCount() != 1)
                return std::unexpected{ std::format("Looking back: {} instances skinned, want 1", skinning.skinnedCount()) };
            if (auto moved = expectMotion("after a frame it was not skinned in", right, 0.55f, 0.0f); !moved)
                return moved;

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
    m_device->free(*motionReadback);
    if (!result)
        return std::unexpected{ std::format("Skinning ({}): {}", path, result.error()) };

    std::println("Skinning verified ({}): a quad leaning one way, then the other, with its motion vectors, then out of view and in a shadow view",
        path);
    return {};
}

// An instance with a skeleton and a full palette whose mesh has no skin weights, on one path: GPU skinning leaves it
// alone, so it is drawn undeformed from its mesh's own block, and both paths must cull it by that block's sphere, not
// by its pose's. Its pose moves its one joint 100 m aside, out of the view, while its quad stands in front of the
// camera: InstanceStore::dynamicBounds() holds its mesh's sphere, and the quad is drawn.
auto Harness::verifySkeletonWithoutSkinWeights(bool gpuDriven) -> std::expected<void, std::string>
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

    // A quad facing the camera (-y), 0.5 wide and 2 high, with no skin weights.
    auto meshData = assets::MeshPreprocessor::process({
        .positions = { { -0.25f, 0.0f, -1.0f }, { 0.25f, 0.0f, -1.0f }, { -0.25f, 0.0f, 1.0f }, { 0.25f, 0.0f, 1.0f } },
        .indices = { 0, 1, 2, 2, 1, 3 },
    });
    if (!meshData)
        return std::unexpected{ std::format("Building the unweighted quad: {}", assets::describe(meshData.error())) };
    auto mesh = assets::StaticMesh::create(*m_device, *meshData, "UnweightedQuad");
    if (!mesh)
        return std::unexpected{ std::format("Creating the unweighted quad: {}", assets::describe(mesh.error())) };
    if ((*mesh)->skinned())
        return std::unexpected{ "The unweighted quad has skin weights" };
    if (auto flushed = flushAndWait(); !flushed)
        return flushed;

    const auto skeleton = makeSkeleton({ { .name = "Root", .inverseBind = translation(0.0f, 0.0f, 0.0f), .radius = 1.5f } });

    render_passes::InstanceStore store;
    const auto model = translationRows(0.0f, 0.0f, 0.0f);
    const auto add = store.add({ .model = model, .mesh = *mesh, .material = material, .skeleton = skeleton, .palette = { translationRows(100.0f, 0.0f, 0.0f) } },
        material->variant(), true);
    if (!add)
        return std::unexpected{ std::format("Adding the unweighted quad: {}", render_graph::describe(add.error())) };
    const auto bounds = store.dynamicBounds()[0];
    const auto meshBounds = render_passes::detail::worldBoundingSphere(model, (*mesh)->bounds());
    if (bounds.center != meshBounds.center || bounds.radius != meshBounds.radius)
    {
        return std::unexpected{ std::format("Skeleton without skin weights ({}): its bounds are ({}, {}, {}) r {}, want its mesh's ({}, {}, {}) r {}", path,
            bounds.center.x, bounds.center.y, bounds.center.z, bounds.radius, meshBounds.center.x, meshBounds.center.y, meshBounds.center.z,
            meshBounds.radius) };
    }

    auto readback = m_device->createBuffer({
        .name = "UnweightedAlbedoReadback",
        .size = std::size_t{ extent.x } * extent.y * 4, // RGBA8
        .usage = rhi::BufferUsage::TransferDst,
        .memory = rhi::MemoryUsage::CpuRead,
    });
    if (!readback)
        return std::unexpected{ "Failed to create the unweighted quad's readback buffer" };
    auto motionReadback = m_device->createBuffer({
        .name = "UnweightedMotionReadback",
        .size = std::size_t{ extent.x } * extent.y * 4, // RG16_SFLOAT
        .usage = rhi::BufferUsage::TransferDst,
        .memory = rhi::MemoryUsage::CpuRead,
    });
    if (!motionReadback)
    {
        m_device->free(*readback);
        return std::unexpected{ "Failed to create the unweighted quad's motion readback buffer" };
    }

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
        builder.add<GBufferReadbackPass>(*readback, *motionReadback);
        auto created = render_graph::FrameGraph::create(*m_device, std::move(builder), extent, framesInFlight);
        if (!created)
        {
            m_device->free(*readback);
            m_device->free(*motionReadback);
            return std::unexpected{ std::format("Compiling the unweighted quad's graph: {}", describe(created.error())) };
        }
        auto& graph = **created;

        // From 3 m in front of the quad, looking along +y at it.
        const math::Float3 eye{ 0.0f, -3.0f, 0.0f };
        const render_passes::FrameScene::Camera camera{
            .view = math::viewMatrix(eye, math::world::forward<float>),
            .projection = math::perspective(math::radians(60.0f), 1.0f, 0.1f, 100.0f),
            .position = eye,
            .cut = true,
        };

        result = [&]() -> std::expected<void, std::string> {
            render_passes::FrameScene scene{ .instances = store, .views = { { .name = "Main", .camera = camera } } };
            const auto bound = source.bind(scene);
            if (auto prepared = graph.prepare(); !prepared)
                return std::unexpected{ std::format("Preparing the frame: {}", describe(prepared.error())) };
            if (auto updated = store.updateMaterials(*m_device, 0, framesInFlight); !updated)
                return std::unexpected{ std::format("Updating the materials: {}", describe(updated.error())) };
            if (auto updated = store.updateSkinning(*m_device, 0, framesInFlight); !updated)
                return std::unexpected{ std::format("Updating the skinning: {}", describe(updated.error())) };
            auto ran = submitAndWait("UnweightedQuadFrame", [&](const auto& cmd) { graph.execute(cmd, 0, {}); });
            if (!ran)
                return std::unexpected{ ran.error() };
            store.endFrame();

            if (skinning.skinnedCount() != 0)
                return std::unexpected{ std::format("{} instances skinned, want none", skinning.skinnedCount()) };
            // The quad's middle, which the camera looks at.
            std::vector<std::byte> pixels(std::size_t{ extent.x } * extent.y * 4);
            m_device->get(*readback).read(pixels.data(), pixels.size());
            const auto offset = (std::size_t{ extent.y / 2 } * extent.x + extent.x / 2) * 4;
            const bool covered = std::any_of(pixels.begin() + static_cast<std::ptrdiff_t>(offset), pixels.begin() + static_cast<std::ptrdiff_t>(offset + 3),
                [](std::byte value) { return value != std::byte{ 0 }; });
            if (!covered)
                return std::unexpected{ "The quad in front of the camera is not drawn: culled by its pose's bounds" };
            return {};
        }();
        m_device->waitIdle();
    }
    m_device->free(*readback);
    m_device->free(*motionReadback);
    if (!result)
        return std::unexpected{ std::format("Skeleton without skin weights ({}): {}", path, result.error()) };

    std::println("Skeleton without skin weights verified ({}): a posed instance whose mesh has none is culled by its mesh's bounds", path);
    return {};
}
}
