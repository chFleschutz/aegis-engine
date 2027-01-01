module;

#include <cassert>

#include <imgui.h>
#include <imgui_impl_glfw.h>

module aegis.engine;

import std;
import aegis.math;
import aegis.platform;
import aegis.render_graph;
import aegis.render_passes;
import aegis.renderer;
import aegis.rhi;

namespace aegis
{
namespace
{
constexpr float FALLBACK_DELTA_SEC{ 1.0f / 60.0f }; // ImGui needs time to pass in every frame

// The views of the frame graph rendering 'targets', each with its shadow views; without targets the main camera renders
// onto the renderer's target, following it.
auto planViews(std::span<const ViewTarget> targets) -> render_passes::ViewPlan
{
    std::vector<render_passes::ViewPlan::MainView> mainViews;
    for (const auto& target : targets)
        mainViews.push_back({ .name = target.name, .extent = target.extent, .ownWorld = target.ownWorld });
    return render_passes::ViewPlan::create({ .views = std::move(mainViews), .shadows = true });
}

// The targets of the shell's 'views', each at least 1x1; empty names are mainView's. A name used twice or with a '/' fails.
auto viewTargets(const std::vector<RenderView>& views) -> std::expected<std::vector<ViewTarget>, EngineError>
{
    std::vector<ViewTarget> targets;
    for (const auto& view : views)
    {
        auto name = view.name.empty() ? std::string{ render_passes::names::mainView } : view.name;
        if (name.contains('/') || std::ranges::contains(targets, name, &ViewTarget::name))
            return std::unexpected{ makeError(EngineErrorCode::FrameGraphFailed, std::format("The shell's view name '{}' is used twice or has a '/'", name)) };
        targets.push_back({ .name = std::move(name), .extent = { std::max(view.extent.x, 1u), std::max(view.extent.y, 1u) }, .ownWorld = view.world != nullptr });
    }
    return targets;
}
}

// Image views the UI shows, registered with the backend. A registration no frame asked for during the frames in flight
// is released, and the IDs change whenever registrations are released.
struct Presentation::Textures
{
    struct Registration
    {
        rhi::ImageViewHandle view;
        rhi::Filter filter;
        std::uint64_t id;
        std::uint64_t lastFrame; // The last frame that asked for it
    };

    rhi::Device* device;
    rhi::ImGuiBackend* backend;
    rhi::SamplerHandle linear;
    rhi::SamplerHandle nearest;
    std::uint32_t framesInFlight;
    std::vector<Registration> registrations; // Few, so searched in order
    std::uint64_t frame{ 0 };

    Textures(rhi::Device& device, rhi::ImGuiBackend& backend, rhi::SamplerHandle linear, rhi::SamplerHandle nearest, std::uint32_t framesInFlight) :
        device{ &device },
        backend{ &backend },
        linear{ linear },
        nearest{ nearest },
        framesInFlight{ framesInFlight }
    {
    }

    ~Textures()
    {
        releaseAll();
        device->free(linear);
        device->free(nearest);
    }

    auto get(rhi::ImageViewHandle view, rhi::Filter filter) -> std::uint64_t
    {
        const auto shows = [&](const Registration& registration) { return registration.view == view && registration.filter == filter; };
        const auto found = std::ranges::find_if(registrations, shows);
        if (found != registrations.end())
        {
            found->lastFrame = frame;
            return found->id;
        }
        const auto id = backend->addTexture(*device, sampler(filter), view);
        if (id != 0)
            registrations.push_back({ .view = view, .filter = filter, .id = id, .lastFrame = frame });
        return id;
    }

    [[nodiscard]] auto sampler(rhi::Filter filter) const -> rhi::SamplerHandle
    {
        return filter == rhi::Filter::Nearest ? nearest : linear;
    }

    auto nextFrame() -> void
    {
        ++frame;
        // A frame waits for the one framesInFlight before it, so as this one starts the last framesInFlight
        // frames may still run; older ones are done.
        const auto done = [this](const Registration& registration) {
            return frame - registration.lastFrame > framesInFlight;
        };
        for (const auto& registration : registrations)
        {
            if (done(registration))
                backend->removeTexture(registration.id);
        }
        std::erase_if(registrations, done);
    }

    auto release(std::span<const rhi::ImageViewHandle> views) -> void
    {
        const auto released = [&](const Registration& registration) { return std::ranges::contains(views, registration.view); };
        for (const auto& registration : registrations)
        {
            if (released(registration))
                backend->removeTexture(registration.id);
        }
        std::erase_if(registrations, released);
    }

    auto releaseAll() -> void
    {
        for (const auto& registration : registrations)
            backend->removeTexture(registration.id);
        registrations.clear();
    }
};

Presentation::Presentation(const Desc& desc) :
    m_device{ &desc.device },
    m_renderer{ &desc.renderer },
    m_gpuDriven{ desc.gpuDriven },
    m_declare{ desc.declare },
    m_pipelines{ std::make_unique<render_passes::PipelineLibrary>(desc.jobs) }
{
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGui::StyleColorsDark();

    auto& io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;
    io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
    io.IniFilename = nullptr; // A shell that keeps a layout names its file
#ifndef NDEBUG
    io.ConfigDebugIsDebuggerPresent = true;
#endif // !NDEBUG
}

auto Presentation::create(const Desc& desc) -> std::expected<std::unique_ptr<Presentation>, EngineError>
{
    std::unique_ptr<Presentation> presentation{ new Presentation{ desc } };
    if (desc.window)
    {
        // The window's input installed its callbacks first: ImGui's chain to them.
        ImGui_ImplGlfw_InitForVulkan(desc.window->glfwWindow(), true);
        presentation->m_glfw = true;
    }

    auto backend = rhi::ImGuiBackend::create(desc.context, desc.device, { .framesInFlight = desc.framesInFlight });
    if (!backend)
        return std::unexpected{ makeError(EngineErrorCode::RendererFailed, "Failed to initialize ImGui's Vulkan backend") };
    // Filtered by default, as the UI rarely shows a texture at its own size; clamped, so the edges don't wrap.
    auto linear = desc.device.createSampler({
        .name = "UI Textures",
        .addressMode = rhi::SamplerAddressMode::ClampToEdge,
        .maxAnisotropy = 1.0f,
    });
    auto nearest = desc.device.createSampler({
        .name = "UI Textures Nearest",
        .magFilter = rhi::Filter::Nearest,
        .minFilter = rhi::Filter::Nearest,
        .mipmapMode = rhi::SamplerMipmapMode::Nearest,
        .addressMode = rhi::SamplerAddressMode::ClampToEdge,
        .maxAnisotropy = 1.0f,
    });
    if (!linear || !nearest)
    {
        for (const auto& sampler : { linear, nearest })
        {
            if (sampler)
                desc.device.free(*sampler);
        }
        return std::unexpected{ makeError(EngineErrorCode::RendererFailed, "Failed to create the UI textures' samplers") };
    }
    presentation->m_backend = std::move(*backend);
    presentation->m_textures = std::make_unique<Textures>(desc.device, *presentation->m_backend, *linear, *nearest, desc.framesInFlight);
    return presentation;
}

Presentation::~Presentation()
{
    // What goes through ImGui's Vulkan backend (the frame graph's UI pass, the textures), the backend, then the
    // platform one, then the context. The device outlives this.
    m_frameGraph.reset();
    m_textures.reset();
    m_backend.reset();
    if (m_glfw)
        ImGui_ImplGlfw_Shutdown();
    ImGui::DestroyContext();
}

void Presentation::beginFrame(rhi::Extent2D extent, float deltaSeconds)
{
    if (m_textures)
        m_textures->nextFrame();
    if (m_glfw)
    {
        ImGui_ImplGlfw_NewFrame();
    }
    else
    {
        auto& io = ImGui::GetIO();
        io.DisplaySize = ImVec2{ static_cast<float>(extent.x), static_cast<float>(extent.y) };
        io.DeltaTime = deltaSeconds > 0.0f ? deltaSeconds : FALLBACK_DELTA_SEC;
    }
    ImGui::NewFrame();
}

void Presentation::endFrame()
{
    ImGui::Render();
}

auto Presentation::uiTexture(rhi::ImageViewHandle view, rhi::Filter filter) -> std::uint64_t
{
    return m_textures->get(view, filter);
}

auto Presentation::drawLinearImage(rhi::ImageViewHandle view, rhi::Filter filter, math::Float2 min, math::Float2 max)
    -> std::expected<void, EngineError>
{
    const auto format = m_backend->targetFormat();
    if (!format)
        return std::unexpected{ makeError(EngineErrorCode::InvalidArguments, "The UI draws images once a frame graph is built") };
    const auto image = m_device->get(view).sampledDescriptor();
    if (!image)
        return std::unexpected{ makeError(EngineErrorCode::InvalidArguments, "An image view the UI draws needs ImageUsage::Sampled") };

    const std::array attachments{ rhi::Pipeline::ColorAttachment{ .format = *format, .blend = rhi::BlendMode::Alpha } };
    const auto pipeline = m_pipelines->graphics(*m_device, "ui/linear_image.slang.spv",
        rhi::Pipeline::GraphicsDesc{
            .name = "UI Linear Image",
            .colorAttachments = attachments,
            .depth = { .test = false, .write = false },
            .cullMode = rhi::CullMode::None,
        });
    if (!pipeline)
        return std::unexpected{ makeError(EngineErrorCode::RendererFailed, std::format("Failed to create the UI's image pipeline: {}", describe(pipeline.error()))) };

    const auto& viewport = *ImGui::GetMainViewport();
    const math::Float2 origin{ viewport.Pos.x, viewport.Pos.y };
    const math::Float2 size{ viewport.Size.x, viewport.Size.y };
    const auto topLeft = (min - origin) / size * 2.0f - math::Float2{ 1.0f };
    const auto bottomRight = (max - origin) / size * 2.0f - math::Float2{ 1.0f };
    const render_passes::LinearImageConstants constants{
        .rect = { topLeft.x, topLeft.y, bottomRight.x, bottomRight.y },
        .image = *image,
        .sampler = m_device->get(m_textures->sampler(filter)).descriptor(),
    };
    m_backend->addDraw(**pipeline, std::as_bytes(std::span{ &constants, 1 }), 6);
    return {};
}

void Presentation::releaseTextures()
{
    m_textures->releaseAll();
}

void Presentation::releaseTextures(std::span<const rhi::ImageViewHandle> views)
{
    m_textures->release(views);
}

auto Presentation::buildGraph(const std::vector<RenderView>& views, std::uint64_t graphRevision) -> std::expected<void, EngineError>
{
    auto targets = viewTargets(views);
    if (!targets)
        return std::unexpected{ std::move(targets.error()) };
    return build(std::move(*targets), graphRevision);
}

auto Presentation::build(std::vector<ViewTarget> views, std::uint64_t graphRevision) -> std::expected<void, EngineError>
{
    m_views = std::move(views);
    m_graphRevision = graphRevision;
    m_viewPlan = planViews(m_views);
    m_frameGraph.reset(); // Frees the old graph's resources before the new one creates its own
    m_ownFrameScenes.clear();
    std::map<std::uint32_t, render_passes::OwnWorld> ownWorlds;
    for (std::uint32_t index = 0; index < m_views.size(); ++index) // The plan's main views come first, in this order
    {
        if (m_views[index].ownWorld)
            ownWorlds.emplace(index, render_passes::OwnWorld{ .scene = &m_ownFrameScenes[index], .settings = &m_ownWorldSettings });
    }
    render_passes::DefaultPassesDesc desc{
        .scene = m_frameScene,
        .pipelines = *m_pipelines,
        .settings = m_renderSettings,
        .gpuDriven = m_gpuDriven,
        .targetFormat = m_renderer->targetFormat(),
        .ui = true, // The shell's UI, empty for a game; headless too, for screenshots of it
        .uiBackend = m_backend.get(),
        .views = m_viewPlan, // Engine::frameScene gives the scene its views too
        .shownViews = !m_views.empty(),
        .ownWorlds = std::move(ownWorlds),
    };
    render_graph::GraphBuilder builder;
    m_declare(builder, desc);
    auto created = render_graph::FrameGraph::create(*m_device, std::move(builder), m_renderer->extent(), renderer::Renderer::maxFramesInFlight);
    if (!created)
        return std::unexpected{ makeError(EngineErrorCode::FrameGraphFailed, std::format("Failed to compile the frame graph: {}", describe(created.error()))) };
    m_frameGraph = std::move(*created);
    ++m_graphBuilds;
    m_shadowMapSize = { .extent = render_passes::shadowMapExtent, .layers = render_passes::maxShadowCascades }; // As addDirectionalShadowMapPass creates it
    m_shadowAtlasExtent = render_passes::shadowAtlasExtent;                                                     // As addShadowAtlasPass creates it
    for (auto& view : m_views)
    {
        const auto final = m_frameGraph->declarations().find(render_graph::scopedName(view.name, render_passes::names::finalImage));
        if (!final)
            return std::unexpected{ makeError(EngineErrorCode::FrameGraphFailed, std::format("The frame graph's view '{}' has no \"Final\"", view.name)) };
        view.final = *final;
    }
    return {};
}

auto Presentation::followViews(const std::vector<RenderView>& views, std::uint64_t graphRevision) -> std::expected<void, EngineError>
{
    auto targets = viewTargets(views);
    if (!targets)
        return std::unexpected{ std::move(targets.error()) };
    auto& wanted = *targets;
    // Other views, a world of its own for one or no more, or the shell's passes declare something else
    // (ShellReply::graphRevision): a new graph.
    const auto declared = [](const ViewTarget& target) { return std::pair{ std::string_view{ target.name }, target.ownWorld }; };
    const bool sameGraph = graphRevision == m_graphRevision && std::ranges::equal(wanted, m_views, {}, declared, declared);
    if (sameGraph && std::ranges::equal(wanted, m_views, {}, &ViewTarget::extent, &ViewTarget::extent))
        return {};

    // Frames in flight still use the graph's textures (and, rebuilding, its passes), the UI's registrations too.
    m_device->waitIdle();
    releaseTextures();
    if (!sameGraph)
        return build(std::move(wanted), graphRevision); // At the new extents too: one rebuild
    // The same views, some at a new extent: only their textures are recreated.
    for (std::size_t i = 0; i < wanted.size(); ++i)
    {
        if (wanted[i].extent == m_views[i].extent)
            continue;
        m_views[i].extent = wanted[i].extent;
        if (auto resized = m_frameGraph->resized(m_views[i].name, m_views[i].extent); !resized)
            return std::unexpected{ makeError(EngineErrorCode::FrameGraphFailed, std::format("Failed to resize the view '{}': {}", m_views[i].name, describe(resized.error()))) };
    }
    m_viewPlan = planViews(m_views); // The frame scene's views take the new extents too
    return {};
}

auto Presentation::followLight(const std::optional<render_passes::FrameScene::DirectionalLight>& light) -> std::expected<void, EngineError>
{
    const auto wanted = render_passes::directionalShadowMapSize(light);
    if (wanted == m_shadowMapSize)
        return {};

    // Frames in flight still use the shadow maps. The UI built this frame's draw data already, which may show a view's
    // "Final": only the registrations of the textures recreated go.
    m_device->waitIdle();
    for (const auto& view : m_viewPlan.views())
    {
        if (view.kind != render_passes::ViewKind::Main || !view.shadow)
            continue;
        const auto name = render_graph::scopedName(view.name, render_passes::names::directionalShadowMap);
        const auto map = m_frameGraph->declarations().find(name);
        if (!map)
            continue;
        releaseTextures(std::array{ m_frameGraph->pool().texture(*map).view });
        if (auto resized = m_frameGraph->resizeTexture(name, wanted.extent, wanted.layers); !resized)
            return std::unexpected{ makeError(EngineErrorCode::FrameGraphFailed, std::format("Failed to resize '{}': {}", name, describe(resized.error()))) };
    }
    m_shadowMapSize = wanted;
    return {};
}

auto Presentation::followShadowAtlas(const render_passes::FrameScene& scene) -> std::expected<void, EngineError>
{
    const auto wanted = render_passes::shadowAtlasSize(scene);
    if (wanted == m_shadowAtlasExtent)
        return {};
    // Without shadows the graph has no atlas.
    const auto atlas = m_frameGraph->declarations().find(render_passes::names::shadowAtlas);
    if (!atlas)
        return {};

    // Frames in flight still use the atlas. The UI built this frame's draw data already: only the atlas's registration
    // goes.
    m_device->waitIdle();
    releaseTextures(std::array{ m_frameGraph->pool().texture(*atlas).view });
    if (auto resized = m_frameGraph->resizeTexture(render_passes::names::shadowAtlas, wanted, 1); !resized)
        return std::unexpected{ makeError(EngineErrorCode::FrameGraphFailed, std::format("Failed to resize '{}': {}", render_passes::names::shadowAtlas, describe(resized.error()))) };
    m_shadowAtlasExtent = wanted;
    return {};
}

auto Presentation::targetResized() -> std::expected<void, EngineError>
{
    if (!m_views.empty())
        return {}; // The graph follows the views, not the target
    // The graph's views are about to be recreated.
    releaseTextures();
    if (auto resized = m_frameGraph->resized(m_renderer->extent()); !resized)
        return std::unexpected{ makeError(EngineErrorCode::FrameGraphFailed, std::format("Failed to resize the frame graph: {}", describe(resized.error()))) };
    return {};
}
}
