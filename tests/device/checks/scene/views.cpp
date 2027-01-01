module aegis.test;

import std;
import aegis.assets;
import aegis.engine;
import aegis.math;
import aegis.render_passes;
import aegis.rhi;
import aegis.world;

namespace aegis::test
{
namespace
{
// The view beside the main one, which renders through the main camera
constexpr std::string_view sideView{ "Side" };

// The frame from which the world no longer updates, so each view renders the same scene together and alone.
constexpr std::uint32_t viewsFreezeFrame{ 10 };

// Two views of different sizes in one frame, the main camera's and a second camera's, each matching itself rendered alone.
class ViewsCheck final : public SceneCheck
{
public:
    auto onStartup(Engine& engine, ShellReply& /*first*/) -> std::expected<void, std::string> override
    {
        m_engine = &engine;
        return {};
    }

    auto setUp(world::World& world, AssetLibrary& /*assets*/) -> std::expected<void, std::string> override
    {
        m_world = &world;
        m_viewCamera = addViewCamera(world);
        return {};
    }

    auto beforeUpdate(FrameContext& context, std::uint32_t frame) -> std::expected<void, std::string> override
    {
        // A view rendered alone, right after a graph rebuild, is compared with it rendered together: without temporal AA, as
        // a rebuilt view starts its history and jitter over
        if (frame == 0)
            return disableTemporalAa(context.frameGraph);
        return frame == 1 ? addSideCube(context) : std::expected<void, std::string>{};
    }

    auto afterUpdate(FrameContext& context, std::uint32_t frame) -> std::expected<void, std::string> override
    {
        if (frame >= viewsFreezeFrame)
            context.reply.updates.clear();
        context.world.registry().get<CameraMatrices>(m_viewCamera).aspect = static_cast<float>(sideViewExtent.x) / static_cast<float>(sideViewExtent.y);
        return checkViews(frame);
    }

    // Both views, or one of them alone while checkViews renders it apart.
    [[nodiscard]] auto views(std::uint32_t frame) const -> std::vector<RenderView> override
    {
        std::vector<RenderView> views;
        if (m_viewsShown != ViewsShown::Side)
            views.push_back({ .name = std::string{ render_passes::names::mainView }, .extent = viewExtent });
        if (m_viewsShown != ViewsShown::Main)
            views.push_back({ .name = std::string{ sideView }, .camera = viewCamera(m_world, m_viewCamera, frame), .extent = sideViewExtent });
        return views;
    }

    void onShutdown() override { m_pipelinesTogether.brdfLut.reset(); }

private:
    // The views checkViews renders, together or one alone.
    enum class ViewsShown
    {
        Both,
        Main,
        Side,
    };

    // In the second frame: an unlit cube just ahead of the second camera, outside the main camera's frustum, so culling must
    // keep it in the side view and drop it from the main one.
    auto addSideCube(FrameContext& context) -> std::expected<void, std::string>
    {
        auto& registry = context.world.registry();
        const auto& camera = registry.get<GlobalTransform>(m_viewCamera);
        auto unlitCreated = context.assets.createMaterial(context.assets.templates().unlit);
        if (!unlitCreated)
            return std::unexpected{ describe(unlitCreated.error()) };
        auto& unlit = *unlitCreated;
        if (auto set = unlit->setParameter("color", unlitColor); !set)
            return std::unexpected{ assets::describe(set.error()) };
        auto cube = instantiateLoaded(context.assets, context.world, assets::engine::cube);
        if (!cube)
            return std::unexpected{ describe(cube.error()) };
        auto& transform = registry.get<Transform>(*cube);
        transform.location = camera.location() + camera.forward() * 0.5f;
        transform.rotation = camera.rotation();
        transform.scale = math::Float3{ 0.1f };
        for (const auto entity : subtree(registry, *cube))
        {
            if (registry.has<MeshRenderer>(entity))
                registry.get<MeshRenderer>(entity).material = unlit;
            registry.markStaticDirty(entity);
        }

        return showUnlitColor(context.world);
    }

    // At the safe point. Frame 40 reads both views rendered together in the frame before (the world stood still since
    // viewsFreezeFrame): the side cube shows in the side view only. Then each view renders alone (the frame graph rebuilt for
    // it), and its image, read the frame after, must equal the one rendered together, pixel for pixel. From frame 45 on both
    // render again, for the screenshots. The three rebuilds create no pipeline and compute no BRDF LUT: by frame 46 the
    // engine's pipeline library holds what it held at frame 40.
    auto checkViews(std::uint32_t frame) -> std::expected<void, std::string>
    {
        constexpr std::uint32_t togetherFrame{ 40 };
        constexpr std::uint32_t rebuiltFrame{ togetherFrame + 6 };
        if (frame == togetherFrame || frame == rebuiltFrame)
        {
            const auto& pipelines = m_engine->pipelines();
            const auto& lut = pipelines.computedBrdfLut();
            if (!lut)
                return std::unexpected{ "the lighting passes took no BRDF LUT from the engine's pipeline library" };
            if (frame == togetherFrame)
                m_pipelinesTogether = { pipelines.size(), lut };
            else if (m_pipelinesTogether.count != pipelines.size() || m_pipelinesTogether.brdfLut != lut)
                return std::unexpected{ std::format("rebuilding the graph for the views changed the pipeline library: {} pipelines, {} before{}",
                    pipelines.size(), m_pipelinesTogether.count, m_pipelinesTogether.brdfLut != lut ? ", and a new BRDF LUT" : "") };
            else
                std::println("Views verified: three graph rebuilds created none of the {} pipelines and no BRDF LUT", pipelines.size());
        }
        const auto read = [&](std::string_view view) -> std::expected<std::vector<std::byte>, std::string> {
            auto pixels = m_engine->readView(view);
            if (!pixels)
                return std::unexpected{ std::format("reading the view '{}' back failed: {}", view, describe(pixels.error())) };
            return std::move(*pixels);
        };
        const auto alone = [&](std::string_view view, ViewsShown next) -> std::expected<void, std::string> {
            m_viewsShown = next;
            const auto pixels = read(view);
            if (!pixels)
                return std::unexpected{ pixels.error() };
            const auto& together = m_together.find(view)->second;
            if (pixels->size() != together.size())
                return std::unexpected{ std::format("the view '{}' alone has {} bytes, together {}", view, pixels->size(), together.size()) };
            std::size_t differing{ 0 };
            for (std::size_t i = 0; i < pixels->size(); i += 4)
                differing += std::memcmp(pixels->data() + i, together.data() + i, 4) != 0 ? 1 : 0;
            if (differing > 0)
                return std::unexpected{ std::format("the view '{}' rendered alone differs from it rendered with the other in {} pixels", view, differing) };
            std::println("Views verified: '{}' rendered alone matches it rendered with the other", view);
            return {};
        };

        if (frame == togetherFrame)
        {
            for (const auto view : { render_passes::names::mainView, sideView })
            {
                auto pixels = read(view);
                if (!pixels)
                    return std::unexpected{ pixels.error() };
                m_together.insert_or_assign(std::string{ view }, std::move(*pixels));
            }
            constexpr std::size_t minimum{ 100 };
            const auto inMain = unlitPixels(m_together.find(render_passes::names::mainView)->second);
            const auto inSide = unlitPixels(m_together.find(sideView)->second);
            if (inMain != 0 || inSide < minimum)
                return std::unexpected{ std::format("the side cube shows in {} pixels of the main view and {} of the side view; it belongs in at least {} of the side view only", inMain, inSide, minimum) };
            std::println("Views verified: the side cube is drawn in {} pixels of the side view and culled from the main view", inSide);
            m_viewsShown = ViewsShown::Main;
        }
        else if (frame == togetherFrame + 2)
            return alone(render_passes::names::mainView, ViewsShown::Side);
        else if (frame == togetherFrame + 4)
            return alone(sideView, ViewsShown::Both);
        return {};
    }

    Engine* m_engine{ nullptr };
    world::World* m_world{ nullptr };
    world::Entity m_viewCamera;                                            // The side view's camera, not the main one
    ViewsShown m_viewsShown{ ViewsShown::Both };                           // The views rendered
    std::map<std::string, std::vector<std::byte>, std::less<>> m_together; // Each view's image, rendered with the other
    // The engine's pipeline library while both views render, before the graph is rebuilt for each alone.
    struct
    {
        std::size_t count{ 0 };
        std::shared_ptr<assets::Texture> brdfLut;
    } m_pipelinesTogether;
};

const RegisterSceneCheck<ViewsCheck> registered{ {
    .name = "views",
    .summary = "two views in one frame each match themselves rendered alone, and a cube is culled from one only",
    .frames = 60,
} };
}
}
