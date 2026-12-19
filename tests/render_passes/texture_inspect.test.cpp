#include <doctest/doctest.h>

import std;
import aegis.render_passes;
import aegis.rhi;

namespace
{
using namespace aegis::render_graph;
using namespace aegis::render_passes;
using aegis::rhi::Format;

const FrameSceneSource scene; // Never bound: the graphs are only planned
PipelineLibrary pipelines;    // Never asked for a pipeline: no pass creates its resources
RenderSettings settings;      // The passes only keep a reference

// The default graph's main view with a TextureInspectPass of 'name' after its scene passes, if canInspect allows it
auto inspectedGraph(GraphBuilder& builder, const TextureInspection& inspection) -> bool
{
    bool declared{ false };
    const MainViewPasses hook = [&](GraphBuilder& graph, const DefaultPassesDesc& desc, const ViewContext& view) {
        addScenePasses(graph, desc, view);
        if (!TextureInspectPass::canInspect(graph.declarations(), inspection.name))
            return;
        graph.add<TextureInspectPass>(inspection, desc);
        declared = true;
    };
    addDefaultPasses(builder,
        { .scene = scene, .pipelines = pipelines, .settings = settings, .gpuDriven = false, .targetFormat = Format::RGBA8_UNORM, .views = ViewPlan::create({ .shadows = true }) },
        hook);
    return declared;
}

// The execution position of the pass named 'name', in a plan of 'declarations'
auto position(const ResourceDeclarations& declarations, const GraphPlan& plan, std::string_view name) -> std::size_t
{
    const auto found = std::ranges::find_if(plan.order, [&](std::uint32_t pass) { return declarations.passName(pass) == name; });
    REQUIRE(found != plan.order.end());
    return static_cast<std::size_t>(found - plan.order.begin());
}
}

TEST_SUITE("render_passes::TextureInspectPass")
{
    TEST_CASE("shows float, unorm and depth formats but not the depth-stencil ones")
    {
        CHECK(TextureInspectPass::inspectable(Format::RGBA16_SFLOAT));
        CHECK(TextureInspectPass::inspectable(Format::RGBA8_UNORM));
        CHECK(TextureInspectPass::inspectable(Format::B10G11R11_UFLOAT));
        CHECK(TextureInspectPass::inspectable(Format::R32_SFLOAT));
        CHECK(TextureInspectPass::inspectable(Format::D32_SFLOAT));
        CHECK_FALSE(TextureInspectPass::inspectable(Format::D24_UNORM_S8_UINT));
        CHECK_FALSE(TextureInspectPass::inspectable(Format::D32_SFLOAT_S8_UINT));
        CHECK_FALSE(TextureInspectPass::inspectable(Format::Unknown));
    }

    TEST_CASE("can inspect a texture the graph creates by its full name, not a buffer, a reference or an unknown name")
    {
        ResourceDeclarations declarations;
        declarations.beginScope("Main");
        declarations.beginPass("Producer");
        declarations.addTexture("Color", access::colorAttachment, { .format = Format::RGBA16_SFLOAT });
        declarations.addTexture("Stencil", access::depthAttachment, { .format = Format::D24_UNORM_S8_UINT });
        declarations.addBuffer("Data", access::storageWriteCompute, { .size = 64 });
        declarations.endScope();
        declarations.beginPass("Reader");
        declarations.addReference("Main/Color", access::sampledFragment);

        CHECK(TextureInspectPass::canInspect(declarations, "Main/Color"));
        CHECK_FALSE(TextureInspectPass::canInspect(declarations, "Color"));
        CHECK_FALSE(TextureInspectPass::canInspect(declarations, "Main/Stencil"));
        CHECK_FALSE(TextureInspectPass::canInspect(declarations, "Main/Data"));
        CHECK_FALSE(TextureInspectPass::canInspect(declarations, "Main/Missing"));
    }

    TEST_CASE("reads its source after the source's writers and leaves Inspect sampled by fragment shaders")
    {
        const TextureInspection inspection{ .name = "Main/Depth" };
        GraphBuilder builder;
        REQUIRE(inspectedGraph(builder, inspection));
        const auto& declarations = builder.declarations();
        const auto plan = builder.plan();
        REQUIRE_MESSAGE(plan.has_value(), plan.error().message);

        const auto inspect = declarations.find("Main/Inspect");
        REQUIRE(inspect.has_value());
        const auto& entry = declarations.entries()[inspect->index];
        CHECK(entry.access == access::storageWriteCompute);
        CHECK(entry.leftAs == access::sampledFragment);
        const auto* desc = std::get_if<TextureDesc>(&entry.info);
        REQUIRE(desc != nullptr);
        CHECK(desc->format == Format::RGBA16_SFLOAT);
        CHECK(desc->extent == aegis::rhi::Extent2D{ 0, 0 }); // Follows the view's extent
        CHECK(aegis::render_graph::detail::accessesAfterFrame(declarations, *plan)[inspect->index] == access::sampledFragment);

        // Every pass that writes "Main/Depth" runs before the inspection reads it
        const auto depth = declarations.find("Main/Depth");
        REQUIRE(depth.has_value());
        const auto inspecting = position(declarations, *plan, "Main/Texture Inspect");
        for (std::uint32_t i = 0; i < declarations.entries().size(); ++i)
        {
            const auto& access = declarations.entries()[i];
            if (plan->entries[i].target == depth->index && aegis::render_graph::detail::isWrite(access.access.usage) && !plan->entries[i].previous)
                CHECK(position(declarations, *plan, declarations.passName(access.pass)) < inspecting);
        }
    }

    TEST_CASE("declares no pass for a name the graph doesn't create")
    {
        GraphBuilder builder;
        CHECK_FALSE(inspectedGraph(builder, { .name = "Main/Missing" }));
        CHECK_FALSE(builder.declarations().find("Main/Inspect").has_value());
    }

    TEST_CASE("the UI pass samples a view's Inspect when it shows the views, after the inspection writes it")
    {
        const TextureInspection inspection{ .name = "Main/Normal" };
        const MainViewPasses hook = [&](GraphBuilder& graph, const DefaultPassesDesc& desc, const ViewContext& view) {
            addScenePasses(graph, desc, view);
            graph.add<TextureInspectPass>(inspection, desc);
        };
        for (const bool shown : { false, true })
        {
            CAPTURE(shown);
            GraphBuilder builder;
            addDefaultPasses(builder,
                { .scene = scene, .pipelines = pipelines, .settings = settings, .gpuDriven = false, .targetFormat = Format::RGBA8_UNORM, .ui = true, .views = ViewPlan::create({}), .shownViews = shown },
                hook);
            const auto& declarations = builder.declarations();
            const auto plan = builder.plan();
            REQUIRE_MESSAGE(plan.has_value(), plan.error().message);

            std::optional<std::uint32_t> ui;
            for (std::uint32_t pass = 0; pass < declarations.passCount(); ++pass)
            {
                if (declarations.passName(pass) == "UI")
                    ui = pass;
            }
            REQUIRE(ui.has_value());
            const auto entries = declarations.entriesOf(*ui);
            const auto read = std::ranges::find_if(entries, [](const auto& entry) { return entry.name == "Main/Inspect"; });
            // Drawing over the presented "Final", the UI shows no view's images
            CHECK((read != entries.end()) == shown);
            if (read != entries.end())
            {
                CHECK(read->access == access::sampledFragment);
                CHECK(position(declarations, *plan, "Main/Texture Inspect") < position(declarations, *plan, "UI"));
            }
        }
    }
}
