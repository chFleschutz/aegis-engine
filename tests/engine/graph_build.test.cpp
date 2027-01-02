#include <doctest/doctest.h>

import std;
import aegis.engine;
import aegis.render_graph;
import aegis.render_passes;
import aegis.rhi;
import aegis.ui.render;

// The engine's frame graph as buildFrameGraph declares it, with a game's and a shell's passes, planned with no
// device.

namespace
{
using namespace aegis::render_graph;
using namespace aegis::render_passes;

const FrameSceneSource scene; // Never bound: the graphs are only planned
PipelineLibrary pipelines;    // Never asked for a pipeline: no pass creates its resources
RenderSettings settings;      // The passes only keep a reference

constexpr auto targetFormat = aegis::rhi::Format::BGRA8_SRGB; // The swapchain's usual format

// Draws onto "Final", as an overlay would.
class OverlayPass final : public RenderPass
{
public:
    OverlayPass(ResourceDeclarations& declarations, std::string_view name) :
        m_name{ name },
        m_final{ declarations.addReference(names::finalImage, access::storageWriteCompute) }
    {
    }

    [[nodiscard]] auto name() const -> std::string_view override { return m_name; }
    auto execute(ResourcePool& /*pool*/, const FrameInfo& /*frameInfo*/) -> void override {}

private:
    std::string_view m_name;
    ResourceId m_final;
};

// Creates "Final" itself, in place of the engine's scene passes.
class FinalPass final : public RenderPass
{
public:
    explicit FinalPass(ResourceDeclarations& declarations) :
        m_final{ declarations.addTexture(names::finalImage, access::storageWriteCompute, { .format = aegis::rhi::Format::RGBA16_SFLOAT, .usage = aegis::rhi::ImageUsage::TransferSrc }) }
    {
    }

    [[nodiscard]] auto name() const -> std::string_view override { return "Game Final"; }
    auto execute(ResourcePool& /*pool*/, const FrameInfo& /*frameInfo*/) -> void override {}

private:
    ResourceId m_final;
};

class OverlayShell final : public aegis::Shell
{
public:
    void onFrame(aegis::FrameContext& /*frame*/) override {}
    void buildGraph(GraphBuilder& graph, const DefaultPassesDesc& /*desc*/, const ViewContext& /*view*/) override { graph.add<OverlayPass>("Shell Overlay"); }
};

// Draws lines of its own, as the editor does.
class LinesShell final : public aegis::Shell
{
public:
    void onFrame(aegis::FrameContext& /*frame*/) override {}
    void buildGraph(GraphBuilder& graph, const DefaultPassesDesc& desc, const ViewContext& view) override { graph.add<DebugLinePass>(m_lines, desc, view); }

private:
    DebugLines m_lines;
};

// The names of the planned passes, in the order they run.
auto plannedNames(const GraphBuilder& builder) -> std::vector<std::string_view>
{
    const auto plan = builder.plan();
    REQUIRE_MESSAGE(plan.has_value(), plan.error().message);
    std::vector<std::string_view> names;
    for (const auto pass : plan->order)
        names.push_back(builder.declarations().passName(pass));
    return names;
}

auto position(const std::vector<std::string_view>& names, std::string_view name) -> std::ptrdiff_t
{
    const auto found = std::ranges::find(names, name);
    REQUIRE_MESSAGE(found != names.end(), "No pass ", name);
    return found - names.begin();
}
}

TEST_SUITE("engine::buildFrameGraph")
{
    TEST_CASE("a game's pass and the shell's run after post-processing and before the output passes")
    {
        GraphBuilder builder;
        OverlayShell shell;
        const aegis::GraphBuild game = [](GraphBuilder& graph, const DefaultPassesDesc& desc, const ViewContext& view) {
            addScenePasses(graph, desc, view);
            graph.add<OverlayPass>("Game Overlay");
        };
        buildFrameGraph(builder, { .scene = scene, .pipelines = pipelines, .settings = settings, .gpuDriven = false, .targetFormat = targetFormat, .ui = true }, game, shell);

        const auto names = plannedNames(builder);
        CHECK(position(names, "Main/Post Processing") < position(names, "Main/Game Overlay"));
        CHECK(position(names, "Main/Game Overlay") < position(names, "Main/Shell Overlay"));
        CHECK(position(names, "Main/Shell Overlay") < position(names, "UI"));
        CHECK(position(names, "UI") < position(names, "Present"));
    }

    TEST_CASE("each main view draws the game's passes then the shell's then its canvases before the UI")
    {
        GraphBuilder builder;
        OverlayShell shell;
        const aegis::GraphBuild game = [](GraphBuilder& graph, const DefaultPassesDesc& desc, const ViewContext& view) {
            addScenePasses(graph, desc, view);
            graph.add<OverlayPass>("Game Overlay");
        };
        const aegis::ui::CanvasSource source;
        aegis::ui::GlyphAtlasImages atlases;
        const aegis::CanvasPassSources canvases{ .source = source, .atlases = atlases };
        buildFrameGraph(builder,
            {
                .scene = scene,
                .pipelines = pipelines,
                .settings = settings,
                .gpuDriven = false,
                .targetFormat = targetFormat,
                .ui = true,
                .views = ViewPlan::create({ .views = { { .name = "Edit" }, { .name = "Play" } } }),
                .shownViews = true,
            },
            game, shell, &canvases);

        const auto names = plannedNames(builder);
        for (const std::string_view view : { "Edit", "Play" })
        {
            CAPTURE(view);
            // The shell's passes draw in the world, under the game's HUD
            const auto shell = position(names, std::format("{}/Shell Overlay", view));
            CHECK(position(names, std::format("{}/Game Overlay", view)) < shell);
            CHECK(shell < position(names, std::format("{}/Canvas", view)));
        }
        CHECK(position(names, "Play/Canvas") < position(names, "UI"));
    }

    TEST_CASE("a view with a world of its own gets the engine's passes and its canvases but not the game's or the shell's")
    {
        GraphBuilder builder;
        OverlayShell shell;
        const aegis::GraphBuild game = [](GraphBuilder& graph, const DefaultPassesDesc& desc, const ViewContext& view) {
            addScenePasses(graph, desc, view);
            graph.add<OverlayPass>("Game Overlay");
        };
        const aegis::ui::CanvasSource source;
        aegis::ui::GlyphAtlasImages atlases;
        const aegis::CanvasPassSources canvases{ .source = source, .atlases = atlases };
        const FrameSceneSource ownScene;
        RenderSettings ownSettings;
        buildFrameGraph(builder,
            {
                .scene = scene,
                .pipelines = pipelines,
                .settings = settings,
                .gpuDriven = false,
                .targetFormat = targetFormat,
                .ui = true,
                .views = ViewPlan::create({ .views = { { .name = "Main" }, { .name = "Preview", .ownWorld = true } } }),
                .shownViews = true,
                .ownWorlds = { { 1u, OwnWorld{ .scene = &ownScene, .settings = &ownSettings } } },
            },
            game, shell, &canvases);

        const auto names = plannedNames(builder);
        CHECK(std::ranges::contains(names, "Main/Game Overlay"));
        CHECK(std::ranges::contains(names, "Main/Shell Overlay"));
        CHECK_FALSE(std::ranges::contains(names, "Preview/Game Overlay"));
        CHECK_FALSE(std::ranges::contains(names, "Preview/Shell Overlay"));
        CHECK(position(names, "Preview/Post Processing") < position(names, "Preview/Canvas"));
        CHECK(position(names, "Preview/Canvas") < position(names, "UI"));
    }

    TEST_CASE("a game's hook replaces the scene passes")
    {
        GraphBuilder builder;
        aegis::GameShell shell;
        const aegis::GraphBuild game = [](GraphBuilder& graph, const DefaultPassesDesc& /*desc*/, const ViewContext& /*view*/) { graph.add<FinalPass>(); };
        buildFrameGraph(builder, { .scene = scene, .pipelines = pipelines, .settings = settings, .gpuDriven = false, .targetFormat = targetFormat, .ui = true }, game, shell);

        CHECK(plannedNames(builder) == std::vector<std::string_view>{ "Light Update", "Skinning", "Main/Game Final", "UI", "Present" });
    }

    TEST_CASE("a game's hook that replaces the scene passes still gets the shadow map its cascades draw into")
    {
        GraphBuilder builder;
        aegis::GameShell shell;
        const aegis::GraphBuild game = [](GraphBuilder& graph, const DefaultPassesDesc& /*desc*/, const ViewContext& /*view*/) { graph.add<FinalPass>(); };
        buildFrameGraph(builder, { .scene = scene, .pipelines = pipelines, .settings = settings, .gpuDriven = false, .targetFormat = targetFormat, .ui = true, .views = ViewPlan::create({ .shadows = true }) }, game, shell);

        CHECK(builder.plan().has_value());
        CHECK(builder.declarations().find("Main/DirectionalShadowMap").has_value());
    }

    TEST_CASE("the world's debug lines draw after the game's passes and before the shell's, whose own lines are another pass")
    {
        for (const bool gpuDriven : { false, true })
        {
            CAPTURE(gpuDriven);
            GraphBuilder builder;
            LinesShell shell;
            const DebugLines lines;
            const aegis::ui::CanvasSource source;
            aegis::ui::GlyphAtlasImages atlases;
            const aegis::CanvasPassSources canvases{ .source = source, .atlases = atlases };
            const aegis::GraphBuild game = [](GraphBuilder& graph, const DefaultPassesDesc& desc, const ViewContext& view) {
                addScenePasses(graph, desc, view);
                graph.add<OverlayPass>("Game Overlay");
            };
            buildFrameGraph(builder, { .scene = scene, .pipelines = pipelines, .settings = settings, .gpuDriven = gpuDriven, .targetFormat = targetFormat, .ui = true }, game, shell, &canvases, &lines);

            const auto names = plannedNames(builder);
            CHECK(position(names, "Main/Game Overlay") < position(names, "Main/Debug Draw"));
            CHECK(position(names, "Main/Debug Draw") < position(names, "Main/Debug Lines"));
            CHECK(position(names, "Main/Debug Lines") < position(names, "Main/Canvas"));
            CHECK(builder.declarations().find("Main/DebugDrawSegments").has_value());
            CHECK(builder.declarations().find("Main/DebugLineSegments").has_value());
        }
    }

    TEST_CASE("the debug lines add their one pass to the graph and nothing else")
    {
        for (const bool gpuDriven : { false, true })
        {
            CAPTURE(gpuDriven);
            OverlayShell shell;
            const DebugLines lines;
            const DefaultPassesDesc desc{ .scene = scene, .pipelines = pipelines, .settings = settings, .gpuDriven = gpuDriven, .targetFormat = targetFormat, .ui = true };
            GraphBuilder without;
            buildFrameGraph(without, desc, {}, shell);
            GraphBuilder with;
            buildFrameGraph(with, desc, {}, shell, nullptr, &lines);

            auto expected = plannedNames(without);
            expected.insert(std::ranges::find(expected, "Main/Shell Overlay"), "Main/Debug Draw");
            CHECK(plannedNames(with) == expected);
        }
    }

    TEST_CASE("each main view of the shown world draws the debug lines, and a view with a world of its own doesn't")
    {
        GraphBuilder builder;
        aegis::GameShell shell;
        const DebugLines lines;
        const FrameSceneSource ownScene;
        RenderSettings ownSettings;
        buildFrameGraph(builder,
            {
                .scene = scene,
                .pipelines = pipelines,
                .settings = settings,
                .gpuDriven = false,
                .targetFormat = targetFormat,
                .ui = true,
                .views = ViewPlan::create({ .views = { { .name = "Edit" }, { .name = "Play" }, { .name = "Preview", .ownWorld = true } } }),
                .shownViews = true,
                .ownWorlds = { { 2u, OwnWorld{ .scene = &ownScene, .settings = &ownSettings } } },
            },
            {}, shell, nullptr, &lines);

        const auto names = plannedNames(builder);
        CHECK(std::ranges::contains(names, "Edit/Debug Draw"));
        CHECK(std::ranges::contains(names, "Play/Debug Draw"));
        CHECK_FALSE(std::ranges::contains(names, "Preview/Debug Draw"));
    }

    TEST_CASE("a game whose own passes create only Final, or Final and a depth, builds without the debug lines")
    {
        for (const bool depth : { false, true })
        {
            CAPTURE(depth);
            GraphBuilder builder;
            aegis::GameShell shell;
            const DebugLines lines;
            const aegis::GraphBuild game = [depth](GraphBuilder& graph, const DefaultPassesDesc& /*desc*/, const ViewContext& /*view*/) {
                graph.add<FinalPass>();
                if (depth)
                    graph.addPass("Game Depth", [](ResourceDeclarations& declarations) {
                        declarations.addTexture(names::depth, access::depthAttachment, { .format = aegis::rhi::Format::D32_SFLOAT });
                        return [](ResourcePool& /*pool*/, const FrameInfo& /*frameInfo*/) {};
                    });
            };
            buildFrameGraph(builder, { .scene = scene, .pipelines = pipelines, .settings = settings, .gpuDriven = false, .targetFormat = targetFormat, .ui = true }, game, shell, nullptr, &lines);

            const auto names = plannedNames(builder);
            CHECK(std::ranges::contains(names, "Main/Game Final"));
            CHECK_FALSE(std::ranges::contains(names, "Main/Debug Draw"));
        }
    }

    TEST_CASE("each view gets the game's and the shell's passes in its own scope")
    {
        GraphBuilder builder;
        OverlayShell shell;
        // What the game's hook is told about each view it declares.
        struct Seen
        {
            std::uint32_t index;
            std::string name;
            std::optional<aegis::rhi::Extent2D> extent;
        };
        std::vector<Seen> seen;
        const aegis::GraphBuild game = [&seen](GraphBuilder& graph, const DefaultPassesDesc& /*desc*/, const ViewContext& view) {
            seen.push_back({ .index = view.index, .name = std::string{ view.name }, .extent = view.extent });
            graph.add<FinalPass>();
        };
        buildFrameGraph(builder,
            {
                .scene = scene,
                .pipelines = pipelines,
                .settings = settings,
                .gpuDriven = true,
                .targetFormat = targetFormat,
                .ui = true,
                .views = ViewPlan::create({ .views = { { .name = "Edit" }, { .name = "Play", .extent = aegis::rhi::Extent2D{ 320, 240 } } } }),
                .shownViews = true,
            },
            game, shell);

        // The shared light, instance and skinning passes come first, then each view's; the UI shows both views.
        CHECK(plannedNames(builder) == std::vector<std::string_view>{
                                           "Light Update", "Instance Update", "Skinning", "Edit/Game Final", "Edit/Shell Overlay", "Play/Game Final", "Play/Shell Overlay", "UI" });
        const auto scopes = builder.declarations().scopes();
        REQUIRE(scopes.size() == 2);
        CHECK(scopes[1].extent == aegis::rhi::Extent2D{ 320, 240 });

        REQUIRE(seen.size() == 2);
        CHECK(seen[0].index == 0);
        CHECK(seen[0].name == "Edit");
        CHECK_FALSE(seen[0].extent.has_value());
        CHECK(seen[1].index == 1);
        CHECK(seen[1].name == "Play");
        CHECK(seen[1].extent == aegis::rhi::Extent2D{ 320, 240 });
    }
}
