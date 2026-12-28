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
// Copies the texture 'source' into a host-readable buffer at the end of the frame.
class TextureReadbackPass : public render_graph::RenderPass
{
public:
    TextureReadbackPass(render_graph::ResourceDeclarations& declarations, std::string_view source, rhi::BufferHandle readback) :
        m_source{ declarations.addReference(source, render_graph::access::transferSrc) },
        m_readback{ readback }
    {
    }

    [[nodiscard]] auto name() const -> std::string_view override { return "Texture Readback"; }

    auto execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void override
    {
        const auto extent = pool.extent(m_source);
        const std::array regions{ rhi::BufferImageCopy{ .extent = { extent.x, extent.y, 1 } } };
        frameInfo.cmd.copyImageToBuffer(pool.texture(m_source).image, pool.device().get(m_readback), regions);
    }

private:
    render_graph::ResourceId m_source;
    rhi::BufferHandle m_readback;
};

// Stands in for the passes that draw a frame: fills "SceneColor", "Depth" and "MotionVectors" from an upload buffer
// that holds them one after the other.
class FrameUploadPass : public render_graph::RenderPass
{
public:
    static constexpr std::size_t colorSize{ 8 };  // Bytes per texel of "SceneColor", RGBA16_SFLOAT
    static constexpr std::size_t depthSize{ 4 };  // Of "Depth", D32_SFLOAT
    static constexpr std::size_t motionSize{ 4 }; // Of "MotionVectors", RG16_SFLOAT

    FrameUploadPass(render_graph::ResourceDeclarations& declarations, rhi::BufferHandle upload) :
        m_sceneColor{ declarations.addTexture(render_passes::names::sceneColor, render_graph::access::transferDst,
            { .format = rhi::Format::RGBA16_SFLOAT }) },
        m_depth{ declarations.addTexture(render_passes::names::depth, render_graph::access::transferDst,
            { .format = render_passes::GeometryPass::depthFormat }) },
        m_motion{ declarations.addTexture(render_passes::names::motionVectors, render_graph::access::transferDst,
            { .format = rhi::Format::RG16_SFLOAT }) },
        m_upload{ upload }
    {
    }

    [[nodiscard]] auto name() const -> std::string_view override { return "Frame Upload"; }

    auto execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void override
    {
        const auto extent = pool.extent(m_sceneColor);
        const auto texels = std::size_t{ extent.x } * extent.y;
        const auto copy = [&](render_graph::ResourceId texture, std::size_t offset) {
            const std::array regions{ rhi::BufferImageCopy{ .bufferOffset = offset, .extent = { extent.x, extent.y, 1 } } };
            frameInfo.cmd.copyBufferToImage(pool.device().get(m_upload), pool.texture(texture).image, regions);
        };
        copy(m_sceneColor, 0);
        copy(m_depth, texels * colorSize);
        copy(m_motion, texels * (colorSize + depthSize));
    }

private:
    render_graph::ResourceId m_sceneColor;
    render_graph::ResourceId m_depth;
    render_graph::ResourceId m_motion;
    rhi::BufferHandle m_upload;
};
}

// The G-buffer's motion vectors against their C++ twin (render_passes::detail::motionVector), on one path: the engine
// cube faces a jittering camera, moves sideways for a frame, then stays while the camera moves up, then the camera
// cuts. Every point of the cube's front face moves alike, so its texel at the view's centre stands for all of them;
// the sky around it keeps the clear value. The frame after the cube's move shows its GPU copy caught up
// (InstanceStore::endFrame): the camera's motion alone.
auto Harness::verifyMotionVectors(bool gpuDriven) -> std::expected<void, std::string>
{
    constexpr auto framesInFlight = renderer::Renderer::maxFramesInFlight;
    constexpr rhi::Extent2D extent{ 64, 64 };
    constexpr float tolerance{ 1e-3f }; // Half floats hold these values to about 3e-5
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
    auto cube = loadModel({ .device = *m_device, .defaults = *defaults },
        paths::content() / "cube.obj");
    if (!cube)
        return std::unexpected{ std::format("Loading the engine cube: {}", assets::describe(cube.error())) };
    if (auto flushed = flushAndWait(); !flushed)
        return flushed;

    const auto& primitive = cube->meshes.at(0).primitives.at(0);
    const auto material = primitive.material.shared();
    render_passes::InstanceStore store;
    const auto modelAt = [](float x) {
        auto model = math::Float4x4::identity();
        model[0, 3] = x;
        return render_passes::detail::toModelRows(model);
    };
    const auto id = store.add({ .model = modelAt(0.0f), .mesh = primitive.mesh.shared(), .material = material },
        material->variant(), true);
    if (!id)
        return std::unexpected{ std::format("Adding the cube: {}", render_graph::describe(id.error())) };

    auto readback = m_device->createBuffer({
        .name = "MotionVectorReadback",
        .size = std::size_t{ extent.x } * extent.y * 4, // RG16_SFLOAT
        .usage = rhi::BufferUsage::TransferDst,
        .memory = rhi::MemoryUsage::CpuRead,
    });
    if (!readback)
        return std::unexpected{ "Failed to create the motion vector readback buffer" };

    std::expected<void, std::string> result;
    {
        render_passes::FrameSceneSource source;
        render_passes::PipelineLibrary pipelines;
        const render_passes::TemporalAaPass::Settings temporalAa; // Enabled: the camera jitters
        render_graph::GraphBuilder builder;
        builder.add<render_passes::SceneUpdatePass>(source, 0u, &temporalAa);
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
        builder.add<TextureReadbackPass>(render_passes::names::motionVectors, *readback);
        auto created = render_graph::FrameGraph::create(*m_device, std::move(builder), extent, renderer::Renderer::maxFramesInFlight);
        if (!created)
        {
            m_device->free(*readback);
            return std::unexpected{ std::format("Compiling the motion vector graph: {}", describe(created.error())) };
        }
        auto& graph = **created;

        // The camera looks along the world's forward axis (+y; z is up) at the cube's front face, y = -0.5.
        const auto projection = math::perspective(math::radians(60.0f), 1.0f, 0.1f, 100.0f);
        const auto cameraAt = [&](math::Float3 position, bool cut) {
            return render_passes::FrameScene::Camera{
                .view = math::viewMatrix(position, math::world::forward<float>),
                .projection = projection,
                .position = position,
                .cut = cut,
            };
        };
        // The clip position of world point 'point' through 'camera', unjittered.
        const auto clip = [](const render_passes::FrameScene::Camera& camera, math::Float3 point) {
            return camera.projection * camera.view * math::Float4{ point.x, point.y, point.z, 1.0f };
        };
        // Within the tolerance; never for a NaN, which compares false either way.
        const auto near = [&](math::Float2 actual, math::Float2 expected) {
            return std::isfinite(actual.x) && std::isfinite(actual.y) && std::abs(actual.x - expected.x) <= tolerance &&
                   std::abs(actual.y - expected.y) <= tolerance;
        };

        std::uint32_t frame{ 0 };
        // Renders a frame through 'camera' and returns its motion vector at texel (x, y).
        const auto render = [&](const render_passes::FrameScene::Camera& camera, std::uint32_t x,
                                std::uint32_t y) -> std::expected<math::Float2, std::string> {
            const render_passes::FrameScene scene{ .instances = store, .views = { { .name = "Main", .camera = camera } } };
            const auto bound = source.bind(scene);
            if (auto prepared = graph.prepare(); !prepared)
                return std::unexpected{ std::format("Preparing frame {}: {}", frame, describe(prepared.error())) };
            if (auto updated = store.updateMaterials(*m_device, frame % framesInFlight, framesInFlight); !updated)
                return std::unexpected{ std::format("Updating the materials of frame {}: {}", frame, describe(updated.error())) };
            auto ran = submitAndWait("MotionVectorFrame", [&](const auto& cmd) {
                // The graph declares no frame target: nothing to bind
                graph.execute(cmd, frame % framesInFlight, {});
            });
            if (!ran)
                return std::unexpected{ ran.error() };
            store.endFrame();
            ++frame;

            std::vector<std::uint16_t> halves(std::size_t{ extent.x } * extent.y * 2);
            m_device->get(*readback).read(reinterpret_cast<std::byte*>(halves.data()), halves.size() * 2);
            const auto texel = (std::size_t{ y } * extent.x + x) * 2;
            return math::Float2{ halfToFloat(halves[texel]), halfToFloat(halves[texel + 1]) };
        };
        // One frame through 'camera': the cube's motion vector at the view's centre is 'expected'.
        const auto expectCentre = [&](std::string_view when, const render_passes::FrameScene::Camera& camera,
                                      math::Float2 expected) -> std::expected<void, std::string> {
            const auto centre = render(camera, extent.x / 2, extent.y / 2);
            if (!centre)
                return std::unexpected{ centre.error() };
            if (!near(*centre, expected))
            {
                return std::unexpected{ std::format("{}: the cube's motion vector is ({}, {}), want ({}, {})", when,
                    centre->x, centre->y, expected.x, expected.y) };
            }
            return {};
        };
        // Two frames through 'camera', which see no motion: the cube at the centre, then the sky in the corner.
        const auto expectStill = [&](std::string_view when, const render_passes::FrameScene::Camera& camera)
            -> std::expected<void, std::string> {
            if (auto centre = expectCentre(when, camera, {}); !centre)
                return centre;
            const auto sky = render(camera, 0, 0);
            if (!sky)
                return std::unexpected{ sky.error() };
            if (*sky != math::Float2{})
                return std::unexpected{ std::format("{}: the sky's motion vector is ({}, {}), want none", when, sky->x, sky->y) };
            return {};
        };

        result = [&]() -> std::expected<void, std::string> {
            const auto still = cameraAt({ 0.0f, -3.0f, 0.0f }, false);
            if (auto first = expectStill("The first frame", cameraAt({ 0.0f, -3.0f, 0.0f }, true)); !first)
                return first;

            // The cube moves 0.1 right: the point of its front face now at the centre was 0.1 further left.
            if (auto updated = store.update(*id, { .model = modelAt(0.1f), .mesh = primitive.mesh.shared(), .material = material },
                    material->variant());
                !updated)
                return std::unexpected{ std::format("Moving the cube: {}", render_graph::describe(updated.error())) };
            const math::Float3 face{ 0.0f, -0.5f, 0.0f };
            const auto cubeExpected = render_passes::detail::motionVector(clip(still, face), clip(still, face - math::Float3{ 0.1f, 0.0f, 0.0f }));
            if (!(std::abs(cubeExpected.x) > 10.0f * tolerance))
                return std::unexpected{ std::format("The cube's expected motion ({}, {}) is too small to check", cubeExpected.x, cubeExpected.y) };
            if (auto moved = expectCentre("The cube moving", still, cubeExpected); !moved)
                return moved;

            // The camera moves 0.2 up and the cube stays: the camera's motion alone, so the cube's GPU copies caught up
            // (each frame in flight's, over the next frames).
            const auto raised = cameraAt({ 0.0f, -3.0f, 0.2f }, false);
            const math::Float3 raisedFace{ 0.0f, -0.5f, 0.2f };
            const auto cameraExpected = render_passes::detail::motionVector(clip(raised, raisedFace), clip(still, raisedFace));
            if (!(std::abs(cameraExpected.y) > 10.0f * tolerance))
                return std::unexpected{ std::format("The camera's expected motion ({}, {}) is too small to check", cameraExpected.x, cameraExpected.y) };
            if (auto moved = expectCentre("The camera moving", raised, cameraExpected); !moved)
                return moved;
            for (std::uint32_t i = 0; i < framesInFlight; ++i)
            {
                if (auto stopped = expectStill("The camera stopped", raised); !stopped)
                    return stopped;
            }

            // A cut elsewhere: no motion from the frame before it.
            return expectStill("A camera cut", cameraAt({ 0.0f, -2.0f, -0.2f }, true));
        }();
        m_device->waitIdle();
    }
    m_device->free(*readback);
    if (!result)
        return std::unexpected{ std::format("Motion vectors ({}): {}", path, result.error()) };

    std::println("Motion vectors verified ({}): a moving cube, then a moving camera with jitter, then a cut", path);
    return {};
}

// Temporal anti-aliasing of the sky, which writes no motion vectors: fine stripes fixed in the world, seen by a camera
// that turns by half a stripe period a frame while it moves (which the sky doesn't show). The result keeps the stripes'
// contrast only if the history is reprojected by the camera's turn; without that it holds the opposite stripe. The
// bottom of the view holds a surface that turns with the camera (as a view model does), drawn with motion vectors of
// zero: it keeps its own.
auto Harness::verifySkyReprojection() -> std::expected<void, std::string>
{
    constexpr auto framesInFlight = renderer::Renderer::maxFramesInFlight;
    constexpr rhi::Extent2D extent{ 128, 128 };
    constexpr std::size_t texels{ std::size_t{ extent.x } * extent.y };
    constexpr std::uint32_t heldRow{ 96 }; // The first row of the surface that turns with the camera
    constexpr std::uint32_t frames{ 24 };
    constexpr float period{ 6.0f };      // Pixels per stripe pair at the view's centre
    constexpr float minContrast{ 0.8f }; // Of the stripes' own

    auto upload = m_device->createBuffer({
        .name = "SkyStripesUpload",
        .size = texels * (FrameUploadPass::colorSize + FrameUploadPass::depthSize + FrameUploadPass::motionSize),
        .usage = rhi::BufferUsage::TransferSrc,
        .memory = rhi::MemoryUsage::CpuWrite,
    });
    if (!upload)
        return std::unexpected{ "Failed to create the sky stripes upload buffer" };
    auto readback = m_device->createBuffer({
        .name = "TemporalColorReadback",
        .size = texels * 8, // RGBA16_SFLOAT
        .usage = rhi::BufferUsage::TransferDst,
        .memory = rhi::MemoryUsage::CpuRead,
    });
    if (!readback)
    {
        m_device->free(*upload);
        return std::unexpected{ "Failed to create the temporal color readback buffer" };
    }

    const float tanHalfFov = std::tan(math::radians(30.0f));
    const float pixelAngle = 2.0f * tanHalfFov / static_cast<float>(extent.x); // At the view's centre
    const auto projection = math::perspective(math::radians(60.0f), 1.0f, 0.1f, 100.0f);

    // Turns about one axis and returns the contrast the sky and the held surface keep at the end, over the stripes'
    // own: 1 for the current frame as it is, 0 for an even grey, negative for the opposite stripes.
    const auto turn = [&](bool yaw) -> std::expected<std::pair<float, float>, std::string> {
        const render_passes::InstanceStore store;
        render_passes::FrameSceneSource source;
        render_passes::PipelineLibrary pipelines;
        render_passes::TemporalAaPass::Settings temporalAa;
        render_graph::GraphBuilder builder;
        builder.add<render_passes::SceneUpdatePass>(source, 0u, &temporalAa);
        builder.add<FrameUploadPass>(*upload);
        builder.add<render_passes::TemporalAaPass>(source, pipelines, temporalAa);
        builder.add<TextureReadbackPass>(render_passes::names::temporalColor, *readback);
        auto created = render_graph::FrameGraph::create(*m_device, std::move(builder), extent, framesInFlight);
        if (!created)
            return std::unexpected{ std::format("Compiling the graph: {}", describe(created.error())) };
        auto& graph = **created;

        std::vector<float> stripes(texels); // The last frame's, less their middle
        for (std::uint32_t frame = 0; frame < frames; ++frame)
        {
            const float angle = (static_cast<float>(frame) - static_cast<float>(frames) * 0.5f) * 0.5f * period * pixelAngle;
            const auto forward = yaw ? math::Float3{ std::sin(angle), std::cos(angle), 0.0f }
                                     : math::Float3{ 0.0f, std::cos(angle), std::sin(angle) };
            const math::Float3 position{ static_cast<float>(frame), 0.0f, 0.5f * static_cast<float>(frame) };

            // The frame as the passes before anti-aliasing leave it. The stripes lie between 1 and 2, where a half
            // float is 0x3C00 plus 1024 steps.
            const auto cameraToWorld = math::inverseViewMatrix(position, forward);
            std::vector<std::uint16_t> colors(texels * 4);
            std::vector<float> depths(texels);
            const std::vector<std::uint16_t> motions(texels * 2); // Zero: the held surface stays in place on screen
            for (std::uint32_t y = 0; y < extent.y; ++y)
            {
                for (std::uint32_t x = 0; x < extent.x; ++x)
                {
                    const auto texel = std::size_t{ y } * extent.x + x;
                    const bool held = y >= heldRow;
                    const float right = ((static_cast<float>(x) + 0.5f) / static_cast<float>(extent.x) * 2.0f - 1.0f) * tanHalfFov;
                    const float down = ((static_cast<float>(y) + 0.5f) / static_cast<float>(extent.y) * 2.0f - 1.0f) * tanHalfFov;
                    const auto direction = math::normalize(math::Float3{ cameraToWorld * math::Float4{ right, -down, -1.0f, 0.0f } });
                    const float skyAngle = yaw ? std::atan2(direction.x, direction.y) : std::asin(direction.z);
                    const float pixels = held ? static_cast<float>(x) : skyAngle / pixelAngle;
                    const auto step = std::lround(512.0f + 500.0f * std::cos(2.0f * std::numbers::pi_v<float> * pixels / period));
                    stripes[texel] = static_cast<float>(step) / 1024.0f - 0.5f;
                    for (std::size_t channel = 0; channel < 4; ++channel)
                        colors[texel * 4 + channel] = static_cast<std::uint16_t>(0x3C00 + step);
                    depths[texel] = held ? 0.5f : math::farDepth; // The sky's is the cleared depth
                }
            }
            const auto& buffer = m_device->get(*upload);
            buffer.write(reinterpret_cast<const std::byte*>(colors.data()), texels * FrameUploadPass::colorSize);
            buffer.write(reinterpret_cast<const std::byte*>(depths.data()), texels * FrameUploadPass::depthSize, texels * FrameUploadPass::colorSize);
            buffer.write(reinterpret_cast<const std::byte*>(motions.data()), texels * FrameUploadPass::motionSize,
                texels * (FrameUploadPass::colorSize + FrameUploadPass::depthSize));

            const render_passes::FrameScene::Camera camera{
                .view = math::viewMatrix(position, forward),
                .projection = projection,
                .position = position,
            };
            const render_passes::FrameScene scene{ .instances = store, .views = { { .name = "Main", .camera = camera } } };
            const auto bound = source.bind(scene);
            if (auto prepared = graph.prepare(); !prepared)
                return std::unexpected{ std::format("Preparing frame {}: {}", frame, describe(prepared.error())) };
            if (auto ran = submitAndWait("SkyStripesFrame", [&](const auto& cmd) { graph.execute(cmd, frame % framesInFlight, {}); }); !ran)
                return std::unexpected{ ran.error() };
        }
        m_device->waitIdle();

        std::vector<std::uint16_t> halves(texels * 4);
        m_device->get(*readback).read(reinterpret_cast<std::byte*>(halves.data()), halves.size() * 2);
        // How much of the last frame's stripes the result holds, in whole periods around the view's middle column.
        const auto contrast = [&](std::uint32_t firstRow) {
            constexpr std::uint32_t size{ 24 };
            float kept{ 0.0f };
            float own{ 0.0f };
            for (std::uint32_t y = firstRow; y < firstRow + size; ++y)
            {
                for (std::uint32_t x = (extent.x - size) / 2; x < (extent.x + size) / 2; ++x)
                {
                    const auto texel = std::size_t{ y } * extent.x + x;
                    kept += (halfToFloat(halves[texel * 4]) - 1.5f) * stripes[texel];
                    own += stripes[texel] * stripes[texel];
                }
            }
            return kept / own;
        };
        return std::pair{ contrast(52), contrast(heldRow + 4) };
    };

    const auto result = [&]() -> std::expected<void, std::string> {
        for (const bool yaw : { true, false })
        {
            const std::string_view axis{ yaw ? "sideways" : "up" };
            const auto kept = turn(yaw);
            if (!kept)
                return std::unexpected{ std::format("Turning {}: {}", axis, kept.error()) };
            for (const auto& [name, contrast] : { std::pair{ "the sky", kept->first }, std::pair{ "a surface held by the camera", kept->second } })
            {
                if (!(contrast >= minContrast)) // Also for a NaN
                {
                    return std::unexpected{ std::format("Turning {}: {} keeps {:.3f} of its contrast, want {} or more", axis, name, contrast,
                        minContrast) };
                }
            }
        }
        return {};
    }();
    m_device->free(*readback);
    m_device->free(*upload);
    if (!result)
        return std::unexpected{ std::format("Sky reprojection: {}", result.error()) };

    std::println("Sky reprojection verified: a turning, moving camera keeps the detail of the sky and of a surface it holds");
    return {};
}
}
