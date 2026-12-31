module;

#include <imgui.h>

module aegis.test;

import std;
import aegis.assets;
import aegis.engine;
import aegis.math;
import aegis.render_graph;
import aegis.render_passes;
import aegis.rhi;
import aegis.world;

namespace aegis::test
{
auto subtree(world::Registry& registry, world::Entity root) -> std::vector<world::Entity>
{
    std::vector<world::Entity> entities{ root };
    for (std::size_t i = 0; i < entities.size(); ++i)
    {
        for (auto child = registry.get<Children>(entities[i]).first; child;
            child = registry.get<Siblings>(child).next)
            entities.push_back(child);
    }
    return entities;
}

auto instantiateLoaded(AssetLibrary& library, world::World& world, assets::AssetId model) -> std::expected<world::Entity, AssetLibraryError>
{
    (void)library.loadModel(model);
    return library.instantiateScene(world, model, {});
}

auto instantiateModel(AssetLibrary& library, world::World& world, std::string_view path) -> std::expected<world::Entity, std::string>
{
    const auto id = library.find(path);
    if (!id)
        return std::unexpected{ std::format("'{}' is not in the sample project", path) };
    auto holder = instantiateLoaded(library, world, *id);
    if (!holder)
        return std::unexpected{ describe(holder.error()) };
    return *holder;
}

auto addSpriteSettings(world::World& world) -> void
{
    const PostProcess settings{
        .exposure = 0.3f,
        .bloomIntensity = 2.0f,
        .bloomThreshold = 2.0f,
        .bloomSoftThreshold = 0.0f,
    };
    auto& registry = world.registry();
    if (const auto camera = world.mainCamera(); camera && !registry.has<PostProcess>(camera))
        registry.add<PostProcess>(camera, settings);
}

auto showUnlitColor(world::World& world) -> std::expected<void, std::string>
{
    const auto mainCamera = world.mainCamera();
    if (!mainCamera)
        return std::unexpected{ "the scene has no main camera" };
    auto& registry = world.registry();
    const PostProcess settings{ .toneMapping = ToneMapping::Reinhard, .exposure = 1.0f, .gamma = 2.2f, .bloomIntensity = 0.0f };
    if (registry.has<PostProcess>(mainCamera))
        registry.get<PostProcess>(mainCamera) = settings;
    else
        registry.add<PostProcess>(mainCamera, settings);
    return {};
}

auto unlitPixels(std::span<const std::byte> pixels) -> std::size_t
{
    std::size_t count{ 0 };
    for (std::size_t i = 0; i + 3 < pixels.size(); i += 4)
    {
        const auto red = std::to_integer<int>(pixels[i]);
        const auto green = std::to_integer<int>(pixels[i + 1]);
        const auto blue = std::to_integer<int>(pixels[i + 2]);
        if (red == 0 && green >= 184 && green <= 190 && blue >= 184 && blue <= 190)
            ++count;
    }
    return count;
}

auto verifyGlow(std::span<const std::byte> pixels, rhi::Extent2D extent, std::string_view what) -> std::expected<void, std::string>
{
    // As fractions of the frame's height: the square's top edge, 0.32 m above the main camera's axis and 1.6 m away,
    // seen with a vertical field of view of 60 degrees, and half the width of the strip above it.
    constexpr float edge{ 0.3268f };
    constexpr float halfWidth{ 0.04f };

    const auto height = static_cast<float>(extent.y);
    const auto left = extent.x / 2 - static_cast<std::uint32_t>(halfWidth * height);
    const auto right = extent.x / 2 + static_cast<std::uint32_t>(halfWidth * height);
    // The strip's mean red between two distances above the edge.
    const auto meanRed = [&](float from, float to) {
        const auto top = static_cast<std::uint32_t>((edge - to) * height);
        const auto bottom = static_cast<std::uint32_t>((edge - from) * height);
        std::size_t sum{ 0 };
        std::size_t count{ 0 };
        for (auto y = top; y < bottom; ++y)
        {
            for (auto x = left; x < right; ++x)
            {
                sum += std::to_integer<std::size_t>(pixels[(std::size_t{ y } * extent.x + x) * 4]);
                ++count;
            }
        }
        return count > 0 ? static_cast<float>(sum) / static_cast<float>(count) : 0.0f;
    };
    const float atEdge = meanRed(0.0015f, 0.0085f);
    const float further = meanRed(0.027f, 0.042f);
    constexpr float minimumFalloff{ 30.0f };
    if (atEdge - further < minimumFalloff)
        return std::unexpected{ std::format("the glow of the {} doesn't fall off: red is {:.0f} at its edge and {:.0f} further up", what, atEdge, further) };
    std::println("Glow verified: red falls from {:.0f} at the edge of the {} to {:.0f} further up", atEdge, what, further);
    return {};
}

auto drawableStatic(world::Registry& registry) -> std::uint32_t
{
    std::uint32_t count{ 0 };
    for (auto&& [entity, renderer] : registry.view<MeshRenderer>().each())
    {
        if (renderer.mesh && renderer.material && !registry.has<DynamicTag>(world::Entity{ entity }))
            ++count;
    }
    return count;
}

auto writtenStatic(const render_graph::FrameGraph& frameGraph) -> std::optional<std::uint32_t>
{
    for (const auto* pass : frameGraph.passes())
    {
        if (const auto* instances = dynamic_cast<const render_passes::InstanceUpdatePass*>(pass))
            return instances->staticCount();
    }
    return std::nullopt;
}

auto hasGeometryPipeline(const render_graph::FrameGraph& frameGraph, const assets::MaterialVariant& variant) -> bool
{
    using render_passes::GeometryPath;
    using render_passes::Technique;
    for (const auto* pass : frameGraph.passes())
    {
        // A shadow view's geometry pass draws depth only. A main view's two passes prepare the same pipelines; the
        // first creates the G-buffer.
        const auto* gpuDriven = dynamic_cast<const render_passes::GpuDrivenGeometryPass*>(pass);
        if (gpuDriven && gpuDriven->technique() == Technique::GBuffer && gpuDriven->phase() != render_passes::OcclusionPhase::Second)
            return gpuDriven->pipelines().contains({ .technique = Technique::GBuffer, .variant = variant, .path = GeometryPath::GpuDriven });
        const auto* geometry = dynamic_cast<const render_passes::GeometryPass*>(pass);
        if (geometry && geometry->technique() == Technique::GBuffer)
        {
            for (const auto& system : geometry->renderSystems())
            {
                if (const auto* meshes = dynamic_cast<const render_passes::StaticMeshRenderSystem*>(system.get()))
                    return meshes->pipelines().contains({ .technique = Technique::GBuffer, .variant = variant, .path = GeometryPath::CpuDriven });
            }
        }
    }
    return false;
}

auto hasForwardPipeline(const render_graph::FrameGraph& frameGraph, const assets::MaterialVariant& variant) -> bool
{
    using render_passes::GeometryPath;
    using render_passes::Technique;
    for (const auto* pass : frameGraph.passes())
    {
        const auto* forward = dynamic_cast<const render_passes::ForwardPass*>(pass);
        if (!forward)
            continue;
        for (const auto& system : forward->renderSystems())
        {
            const auto* meshes = dynamic_cast<const render_passes::StaticMeshRenderSystem*>(system.get());
            if (!meshes || meshes->technique() != Technique::Forward)
                continue;
            return std::ranges::all_of(std::array{ rhi::FrontFace::CounterClockwise, rhi::FrontFace::Clockwise }, [&](rhi::FrontFace frontFace) {
                return meshes->pipelines().contains({ .technique = Technique::Forward, .variant = variant, .path = GeometryPath::CpuDriven, .frontFace = frontFace });
            });
        }
    }
    return false;
}

auto drawnSprites(const render_graph::FrameGraph& frameGraph) -> std::expected<std::span<const render_passes::SpriteData>, std::string>
{
    for (const auto* pass : frameGraph.passes())
    {
        const auto* forward = dynamic_cast<const render_passes::ForwardPass*>(pass);
        if (!forward)
            continue;
        for (const auto& system : forward->renderSystems())
        {
            if (const auto* sprites = dynamic_cast<const render_passes::SpriteRenderSystem*>(system.get()))
                return sprites->sprites();
        }
    }
    return std::unexpected{ "no forward pass draws sprites" };
}

BlendedCubesCheck::BlendedCubesCheck(assets::AlphaMode alphaMode, bool swapped) :
    m_alphaMode{ alphaMode },
    m_swapped{ swapped }
{
}

auto BlendedCubesCheck::beforeUpdate(FrameContext& context, std::uint32_t frame) -> std::expected<void, std::string>
{
    // In the second frame, as the camera has its global transform then
    if (frame == 1)
        return addBlendedCubes(context);
    return isLastFrame(frame) ? verifyBlended(context) : std::expected<void, std::string>{};
}

void BlendedCubesCheck::onShutdown()
{
    m_blended.reset();
}

auto BlendedCubesCheck::addBlendedCubes(FrameContext& context) -> std::expected<void, std::string>
{
    auto& registry = context.world.registry();
    std::optional<GlobalTransform> camera;
    for (auto&& [entity, cameraComponent, transform] : registry.view<Camera, GlobalTransform>().each())
        camera = transform;
    if (!camera)
        return std::unexpected{ "the scene has no camera" };

    const math::Float3 nearer = camera->location() + camera->forward() * 1.1f + camera->right() * 0.12f;
    const math::Float3 farther = camera->location() + camera->forward() * 1.5f + camera->right() * 0.38f + camera->up() * 0.16f;
    const std::array<std::pair<math::Float3, math::Float3>, 2> cubes{ {
        { math::Float3{ 1.0f, 0.25f, 0.1f }, m_swapped ? farther : nearer },
        { math::Float3{ 0.1f, 0.35f, 1.0f }, m_swapped ? nearer : farther },
    } };
    for (const auto& [albedo, location] : cubes)
    {
        const auto created = context.assets.createMaterial();
        if (!created)
            return std::unexpected{ describe(created.error()) };
        const auto& material = *created;
        const std::array<std::pair<std::string_view, assets::MaterialValue>, 3> parameters{ {
            { "albedo", albedo },
            { "roughness", 0.6f },
            { "alpha", 0.5f },
        } };
        for (const auto& [name, value] : parameters)
        {
            if (auto set = material->setParameter(std::string{ name }, value); !set)
                return std::unexpected{ assets::describe(set.error()) };
        }
        material->setAlphaMode(m_alphaMode);

        auto cube = instantiateLoaded(context.assets, context.world, assets::engine::cube);
        if (!cube)
            return std::unexpected{ describe(cube.error()) };
        auto& transform = registry.get<Transform>(*cube);
        transform.location = location;
        // Turned so that three faces, each lit differently, face the camera.
        transform.rotation = math::Quat::fromEuler(math::Float3{ math::radians(30.0f), 0.0f, math::radians(40.0f) });
        transform.scale = math::Float3{ 0.25f };
        for (const auto entity : subtree(registry, *cube))
        {
            if (registry.has<MeshRenderer>(entity))
                registry.get<MeshRenderer>(entity).material = material;
            registry.markStaticDirty(entity);
        }
        if (!m_blended)
            m_blended = material.shared();
    }
    return {};
}

// The forward pass holds the pipeline of the blended cube's variant, and the G-buffer pass (whose batches the shadow views'
// depth passes draw too) does not.
auto BlendedCubesCheck::verifyBlended(const FrameContext& context) const -> std::expected<void, std::string>
{
    if (!m_blended)
        return std::unexpected{ "no blended cube was added" };
    const auto variant = m_blended->variant();
    if (variant.alphaMode != m_alphaMode)
        return std::unexpected{ "the cube's material does not blend as it was set to" };
    if (!context.instances(context.world).batchId(variant))
        return std::unexpected{ "no draw batch holds the blended cube" };
    if (!hasForwardPipeline(context.frameGraph, variant))
        return std::unexpected{ "the forward pass has no pipeline for the blended cube" };
    if (hasGeometryPipeline(context.frameGraph, variant))
        return std::unexpected{ "the G-buffer pass has a pipeline for the blended cube" };
    std::println("Blended material verified: drawn by the forward pass, not into the G-buffer");
    return {};
}

auto addViewCamera(world::World& world) -> world::Entity
{
    auto& registry = world.registry();
    const auto camera = registry.create("View Camera", math::Float3{ 2.2f, -2.2f, 0.3f }, math::Quat::fromEuler(math::radians(math::Float3{ 0.0f, 0.0f, 45.0f })));
    registry.add<Camera>(camera);
    registry.markStaticDirty(camera); // Once the world has begun, a new static entity needs it for its global transform
    return camera;
}

auto viewCamera(world::World* world, world::Entity camera, std::uint32_t frame) -> std::optional<RenderView::Camera>
{
    if (frame <= 1)
        return std::nullopt;
    auto& registry = world->registry();
    const auto& view = registry.get<CameraMatrices>(camera);
    return RenderView::Camera{
        .view = view.view,
        .projection = view.projection,
        .position = registry.get<GlobalTransform>(camera).location(),
    };
}

SecondViewCheck::SecondViewCheck() :
    m_extent{ viewExtent }
{
}

auto SecondViewCheck::setUp(world::World& world, AssetLibrary& /*assets*/) -> std::expected<void, std::string>
{
    m_world = &world;
    m_camera = addViewCamera(world);
    return {};
}

auto SecondViewCheck::afterUpdate(FrameContext& context, std::uint32_t frame) -> std::expected<void, std::string>
{
    constexpr rhi::Extent2D resizedExtent{ 400, 300 };
    if (frame == run().frames / 2)
        m_extent = resizedExtent;
    context.world.registry().get<CameraMatrices>(m_camera).aspect = static_cast<float>(m_extent.x) / static_cast<float>(m_extent.y);

    if (context.views.empty())
        return {};
    const auto& view = context.views.front();
    const auto texture = context.presentation.uiTexture(context.frameGraph.pool().texture(view.final).view);
    if (texture == 0)
        return {};
    ImGui::SetNextWindowPos(ImVec2{ static_cast<float>(sceneExtent.x) / 2.0f, 10.0f });
    ImGui::Begin("View", nullptr, ImGuiWindowFlags_AlwaysAutoResize);
    ImGui::Image(ImTextureRef{ texture }, ImVec2{ static_cast<float>(view.extent.x) / 2.0f, static_cast<float>(view.extent.y) / 2.0f });
    ImGui::End();
    ++m_shown;
    return {};
}

auto SecondViewCheck::views(std::uint32_t frame) const -> std::vector<RenderView>
{
    return { RenderView{ .camera = viewCamera(m_world, m_camera, frame), .extent = m_extent } };
}

// The graph follows the view from the first frame on, so the UI can show it in every frame.
auto SecondViewCheck::afterRun() -> std::expected<void, std::string>
{
    if (m_shown != run().frames)
        return std::unexpected{ std::format("the UI showed the view in {} of {} frames", m_shown, run().frames) };
    std::println("UI texture verified: the view shown in {} frames, across a resize", m_shown);
    return {};
}

auto postProcessSettings() -> PostProcess
{
    return {
        .toneMapping = ToneMapping::Reinhard,
        .exposure = 1.8f,
        .bloomIntensity = 0.5f,
        .bloomThreshold = 0.5f,
    };
}

PostProcessCheck::PostProcessCheck(PostProcess settings, std::string_view colorLut) :
    m_settings{ std::move(settings) },
    m_colorLut{ colorLut }
{
}

auto PostProcessCheck::setUp(world::World& world, AssetLibrary& assets) -> std::expected<void, std::string>
{
    const auto camera = world.mainCamera();
    if (!camera)
        return std::unexpected{ std::format("{} has no main camera", run().scene) };
    auto& settings = world.registry().add<PostProcess>(camera, m_settings);
    if (m_colorLut.empty())
        return {};
    const auto& store = assets.store();
    auto id = store.find(assets::AssetStore::projectRoot, m_colorLut);
    if (!id)
        id = store.find(assets::AssetStore::engineRoot, m_colorLut);
    if (!id)
        return std::unexpected{ std::format("no asset at {} in the project's or the engine's content", m_colorLut) };
    settings.colorLut = assets.load<assets::Texture>(*id);
    return {};
}

auto PostProcessCheck::views(std::uint32_t frame) const -> std::vector<RenderView>
{
    if (frame < run().frames / 2)
        return { RenderView{ .extent = sceneExtent } };
    return {};
}
}
