#include <doctest/doctest.h>

import std;
import aegis.render_passes;
import aegis.rhi;

// The default graphs are declared and planned with no device, then compared with a checked-in plan
// (tests/render_passes/snapshots). A change to a pass's declarations, the order of the passes or a barrier
// shows up as a diff of that file. After an intended change, regenerate the files by running this test
// with AEGIS_UPDATE_SNAPSHOTS=1 and review the diff.

namespace
{
using namespace aegis::render_graph;
using namespace aegis::render_passes;

const FrameSceneSource scene; // Never bound: the graphs are only planned
PipelineLibrary pipelines;    // Never asked for a pipeline: no pass creates its resources
RenderSettings settings;      // The passes only keep a reference

constexpr auto targetFormat = aegis::rhi::Format::BGRA8_SRGB; // The swapchain's usual format

auto readFile(const std::filesystem::path& path) -> std::optional<std::string>
{
    std::ifstream file{ path, std::ios::binary };
    if (!file)
        return std::nullopt;
    std::string text{ std::istreambuf_iterator<char>{ file }, std::istreambuf_iterator<char>{} };
    std::erase(text, '\r'); // The checkout may have converted the line endings
    return text;
}

// Microsoft's C runtime marks getenv deprecated; this is a test-only read of one variable.
auto updateRequested() -> bool
{
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    return std::getenv("AEGIS_UPDATE_SNAPSHOTS") != nullptr;
#pragma clang diagnostic pop
}

auto planOfDefaultGraph(bool gpuDriven, bool shown = false,
    ViewPlan views = {}) -> std::string
{
    GraphBuilder builder;
    addDefaultPasses(builder, { .scene = scene, .pipelines = pipelines, .settings = settings, .gpuDriven = gpuDriven, .targetFormat = targetFormat, .ui = true, .views = std::move(views), .shownViews = shown });

    const auto plan = builder.plan();
    REQUIRE(plan.has_value());
    return aegis::render_graph::detail::describePlan(builder.declarations(), *plan);
}

// Creates "Final" itself, in place of the engine's scene passes.
class FinalPass final : public RenderPass
{
public:
    explicit FinalPass(ResourceDeclarations& declarations) :
        m_final{ declarations.addTexture(names::finalImage, access::storageWriteCompute, { .format = aegis::rhi::Format::RGBA16_SFLOAT, .usage = aegis::rhi::ImageUsage::TransferSrc }) }
    {
    }

    [[nodiscard]] auto name() const -> std::string_view override { return "Hook Final"; }
    auto execute(ResourcePool& /*pool*/, const FrameInfo& /*frameInfo*/) -> void override {}

private:
    ResourceId m_final;
};

void checkSnapshot(const std::string& name, const std::string& actual)
{
    const auto path = std::filesystem::path{ AEGIS_PLAN_SNAPSHOT_DIR } / name;
    if (updateRequested())
    {
        std::ofstream{ path, std::ios::binary } << actual;
        return;
    }

    const auto expected = readFile(path);
    REQUIRE_MESSAGE(expected.has_value(), "Missing snapshot ", path.string(), ": write it with AEGIS_UPDATE_SNAPSHOTS=1");
    CHECK_MESSAGE(actual == *expected, "The plan differs from ", path.string(),
        ". If the change is intended, rerun with AEGIS_UPDATE_SNAPSHOTS=1 and review the diff. Actual plan:\n", actual);
}
}

TEST_SUITE("render_passes::addDefaultPasses")
{
    TEST_CASE("the CPU- and GPU-driven default graphs compile to a plan without a device")
    {
        for (const bool gpuDriven : { false, true })
        {
            CAPTURE(gpuDriven);
            GraphBuilder builder;
            addDefaultPasses(builder, { .scene = scene, .pipelines = pipelines, .settings = settings, .gpuDriven = gpuDriven, .targetFormat = targetFormat, .ui = true });

            const auto plan = builder.plan();
            REQUIRE_MESSAGE(plan.has_value(), plan.error().message);
            CHECK(plan->order.size() == builder.declarations().passCount());
        }
    }

    TEST_CASE("the CPU-driven default graph matches its plan snapshot")
    {
        checkSnapshot("default_graph_cpu.txt", planOfDefaultGraph(false));
    }

    TEST_CASE("the GPU-driven default graph matches its plan snapshot")
    {
        checkSnapshot("default_graph_gpu_driven.txt", planOfDefaultGraph(true));
    }

    TEST_CASE("the default graph rendering into a view matches its plan snapshot")
    {
        // The UI pass samples "Final" and comes last, with no present pass.
        checkSnapshot("default_graph_view.txt", planOfDefaultGraph(false, true));
    }

    TEST_CASE("the GPU-driven default graph with two views matches its plan snapshot")
    {
        // One shared instance pass; each view's scene passes with resources of their own, culling included, and the
        // barriers between them; the UI pass samples both views' "Final".
        checkSnapshot("default_graph_two_views.txt",
            planOfDefaultGraph(true, true,
                ViewPlan::create({ .views = { { .name = "Edit" }, { .name = "Play", .extent = aegis::rhi::Extent2D{ 320, 240 } } } })));
    }

    TEST_CASE("the CPU-driven default graph with shadow views matches its plan snapshot")
    {
        // Each cascade's shadow view draws "MainShadow<cascade>/Depth" with the depth technique, which the main view's
        // lighting samples.
        checkSnapshot("default_graph_shadow_cpu.txt", planOfDefaultGraph(false, false, ViewPlan::create({ .shadows = true })));
    }

    TEST_CASE("the GPU-driven default graph with shadow views matches its plan snapshot")
    {
        // Each shadow view culls with its own camera into buffers of its own.
        checkSnapshot("default_graph_shadow_gpu_driven.txt", planOfDefaultGraph(true, false, ViewPlan::create({ .shadows = true })));
    }

    TEST_CASE("the spot shadow views draw their tiles of the atlas before the main view's lighting reads it")
    {
        for (const bool gpuDriven : { false, true })
        {
            CAPTURE(gpuDriven);
            GraphBuilder builder;
            addDefaultPasses(builder, { .scene = scene, .pipelines = pipelines, .settings = settings, .gpuDriven = gpuDriven, .targetFormat = targetFormat, .ui = true, .views = ViewPlan::create({ .shadows = true }) });
            const auto plan = builder.plan();
            REQUIRE(plan.has_value());
            CHECK(builder.declarations().find("ShadowAtlas").has_value());
            CHECK(builder.declarations().find("SpotShadow0/Depth") == std::nullopt);

            // The position in the plan's order of each pass named 'name'.
            const auto positions = [&](std::string_view name) {
                std::vector<std::size_t> found;
                for (std::size_t i = 0; i < plan->order.size(); ++i)
                {
                    if (builder.declarations().passName(plan->order[i]) == name)
                        found.push_back(i);
                }
                return found;
            };
            const auto lighting = positions("Main/Lighting");
            REQUIRE(lighting.size() == 1);
            for (std::uint32_t index = 0; index < maxShadowedSpotLights; ++index)
            {
                CAPTURE(index);
                const auto depth = positions(std::format("SpotShadow{}/{}", index, gpuDriven ? "GPU Driven Depth" : "Depth"));
                REQUIRE(depth.size() == 1);
                CHECK(depth.front() < lighting.front());
            }
        }
    }

    TEST_CASE("only the main views reach the output passes")
    {
        GraphBuilder builder;
        addDefaultPasses(builder, { .scene = scene, .pipelines = pipelines, .settings = settings, .gpuDriven = false, .targetFormat = targetFormat, .ui = true, .views = ViewPlan::create({ .shadows = true }) });
        CHECK(builder.declarations().find("MainShadow0/Final") == std::nullopt);
        // The cascades draw into the layers of the main view's shadow map, with no "Depth" of their own.
        CHECK(builder.declarations().find("MainShadow0/Depth") == std::nullopt);
        CHECK(builder.declarations().find("Main/DirectionalShadowMap").has_value());
        CHECK(builder.declarations().find("Main/Final").has_value());
    }

    TEST_CASE("a GPU-driven view adds its own instance update only without the shared one")
    {
        const auto instanceUpdates = [](const GraphBuilder& builder) {
            std::vector<std::string> found;
            for (std::uint32_t pass = 0; pass < builder.declarations().passCount(); ++pass)
            {
                if (builder.declarations().passName(pass).ends_with("Instance Update"))
                    found.emplace_back(builder.declarations().passName(pass));
            }
            return found;
        };
        const DefaultPassesDesc desc{ .scene = scene, .pipelines = pipelines, .settings = settings, .gpuDriven = true };

        GraphBuilder shared;
        auto sharedDesc = desc;
        sharedDesc.lights = addSharedPasses(shared, desc).lights; // As addDefaultPasses does: without lights nothing is shared
        shared.beginScope("Main");
        addScenePasses(shared, sharedDesc, ViewContext::of(desc.views, 0));
        shared.endScope();
        CHECK(instanceUpdates(shared) == std::vector<std::string>{ "Instance Update" });

        GraphBuilder own;
        own.beginScope("Main");
        addScenePasses(own, desc, ViewContext::of(desc.views, 0));
        own.endScope();
        CHECK(instanceUpdates(own) == std::vector<std::string>{ "Main/Instance Update" });
        CHECK(own.declarations().find("Main/StaticInstances").has_value());
    }

    TEST_CASE("a graph skins once for all views, in the shared passes or the first view's")
    {
        const auto skinnings = [](const GraphBuilder& builder) {
            std::vector<std::string> found;
            for (std::uint32_t pass = 0; pass < builder.declarations().passCount(); ++pass)
            {
                if (builder.declarations().passName(pass).ends_with("Skinning"))
                    found.emplace_back(builder.declarations().passName(pass));
            }
            return found;
        };
        for (const bool gpuDriven : { false, true })
        {
            CAPTURE(gpuDriven);
            const DefaultPassesDesc desc{ .scene = scene, .pipelines = pipelines, .settings = settings, .gpuDriven = gpuDriven };

            GraphBuilder shared;
            addSharedPasses(shared, desc);
            shared.beginScope("Main");
            addScenePasses(shared, desc, ViewContext::of(desc.views, 0));
            shared.endScope();
            CHECK(skinnings(shared) == std::vector<std::string>{ "Skinning" });

            GraphBuilder own;
            for (const auto* view : { "Main", "Second" })
            {
                own.beginScope(view);
                addScenePasses(own, desc, ViewContext::of(desc.views, 0));
                own.endScope();
            }
            CHECK(skinnings(own) == std::vector<std::string>{ "Main/Skinning" });
        }
    }

    TEST_CASE("a view with a world of its own shares neither instances nor lights nor skinning nor settings")
    {
        const FrameSceneSource ownScene;
        RenderSettings ownSettings;
        for (const bool gpuDriven : { false, true })
        {
            CAPTURE(gpuDriven);
            GraphBuilder builder;
            addDefaultPasses(builder,
                {
                    .scene = scene,
                    .pipelines = pipelines,
                    .settings = settings,
                    .gpuDriven = gpuDriven,
                    .targetFormat = targetFormat,
                    .ui = true,
                    .views = ViewPlan::create({ .views = { { .name = "Main" }, { .name = "Second", .ownWorld = true } }, .shadows = true }),
                    .shownViews = true,
                    .ownWorlds = { { 1u, OwnWorld{ .scene = &ownScene, .settings = &ownSettings } } },
                });
            const auto& declarations = builder.declarations();

            CHECK(declarations.find("Lights").has_value());
            CHECK(declarations.find("Second/Lights").has_value());
            CHECK_FALSE(declarations.find("Main/Lights").has_value());
            for (const auto name : { names::staticInstances, names::dynamicInstances, names::drawBatches })
            {
                CAPTURE(name);
                CHECK(declarations.find(name).has_value() == gpuDriven);
                CHECK(declarations.find(scopedName("Second", name)).has_value() == gpuDriven);
                CHECK_FALSE(declarations.find(scopedName("Main", name)).has_value());
            }
            if (gpuDriven)
            {
                // Its instance buffers start small: 256 instances against the shared world's 65536 static ones
                const auto size = [&](std::string_view name) { return std::get<BufferDesc>(declarations.entries()[declarations.find(name)->index].info).size; };
                CHECK(size("StaticInstances") == size("Second/StaticInstances") * 256);
                CHECK(size("Second/DynamicInstances") == size("Second/StaticInstances"));
            }

            // One skinning pass per world, each reading its own
            std::vector<const FrameSceneSource*> skinned;
            std::vector<const void*> temporalAa;
            for (const auto& pass : builder.addedPasses())
            {
                if (const auto* skinning = dynamic_cast<const SkinningPass*>(pass.get()))
                    skinned.push_back(&skinning->scene());
                if (const auto passSettings = pass->settings(); passSettings && passSettings->type.name == "TemporalAaSettings")
                    temporalAa.push_back(passSettings->object);
            }
            CHECK(skinned == std::vector<const FrameSceneSource*>{ &scene, &ownScene });
            CHECK(temporalAa == std::vector<const void*>{ &settings.temporalAa, &ownSettings.temporalAa });

            // Unshadowed: no cascades and no map for them
            CHECK(declarations.find("Main/DirectionalShadowMap").has_value());
            CHECK_FALSE(declarations.find("Second/DirectionalShadowMap").has_value());
            CHECK(std::ranges::none_of(declarations.scopes(), [](const auto& scope) { return scope.name == "SecondShadow0"; }));

            const auto plan = builder.plan();
            REQUIRE_MESSAGE(plan.has_value(), plan.error().message);
            CHECK(plan->order.size() == declarations.passCount());
        }
    }

    TEST_CASE("a main view hook declares each main view's passes and no shadow view's")
    {
        struct Call
        {
            std::uint32_t index;
            std::string name;
            bool lights;
        };
        std::vector<Call> calls;
        const MainViewPasses hook = [&calls](GraphBuilder& graph, const DefaultPassesDesc& desc, const ViewContext& view) {
            calls.push_back({ .index = view.index, .name = std::string{ view.name }, .lights = desc.lights != nullptr });
            graph.add<FinalPass>();
        };
        GraphBuilder builder;
        const auto views = ViewPlan::create({ .shadows = true });
        addDefaultPasses(builder, { .scene = scene, .pipelines = pipelines, .settings = settings, .gpuDriven = false, .targetFormat = targetFormat, .ui = true, .views = views }, hook);

        REQUIRE(calls.size() == 1);
        CHECK(views.view(calls.front().index).kind == ViewKind::Main);
        CHECK(calls.front().name == "Main");
        CHECK(calls.front().lights);
        CHECK(builder.declarations().find("Main/DirectionalShadowMap").has_value());
        const auto plan = builder.plan();
        REQUIRE_MESSAGE(plan.has_value(), plan.error().message);
    }

    TEST_CASE("every pass of the default graph has a name")
    {
        GraphBuilder builder;
        addDefaultPasses(builder, { .scene = scene, .pipelines = pipelines, .settings = settings, .gpuDriven = true, .targetFormat = targetFormat, .ui = true });

        for (std::uint32_t pass = 0; pass < builder.declarations().passCount(); ++pass)
            CHECK_FALSE(builder.declarations().passName(pass).empty());
    }
}
