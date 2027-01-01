#include <doctest/doctest.h>

import std;
import aegis.editor;
import aegis.render_graph;
import aegis.render_passes;
import aegis.rhi;

namespace
{
using aegis::editor::TexturePreview;
using aegis::render_passes::InspectChannels;
using aegis::rhi::Extent2D;
using aegis::rhi::Format;
using State = TexturePreview::State;

const aegis::render_passes::FrameSceneSource scene; // Never bound: the graphs are only declared
aegis::render_passes::PipelineLibrary pipelines;    // Never asked for a pipeline
aegis::render_passes::RenderSettings settings;      // The passes only keep a reference

// The default graph with shadow views, the preview declaring its inspection in each main view after the scene passes, as
// the editor's shell does. Whether the graph has the preview's "Inspect".
auto build(TexturePreview& preview, std::vector<std::string> views = {}) -> bool
{
    using namespace aegis::render_passes;
    std::vector<ViewPlan::MainView> mains;
    for (auto& name : views)
        mains.push_back({ .name = std::move(name) });
    const MainViewPasses hook = [&](aegis::render_graph::GraphBuilder& graph, const DefaultPassesDesc& desc, const ViewContext& view) {
        addScenePasses(graph, desc, view);
        preview.declare(graph, desc, view);
    };
    aegis::render_graph::GraphBuilder builder;
    addDefaultPasses(builder,
        { .scene = scene, .pipelines = pipelines, .settings = settings, .gpuDriven = false, .targetFormat = Format::RGBA8_UNORM, .views = ViewPlan::create({ .views = std::move(mains), .shadows = true }) },
        hook);
    return builder.declarations().find("Main/Inspect").has_value();
}
}

TEST_SUITE("editor::TexturePreview")
{
    TEST_CASE("a format's channels are those it stores, depth as red")
    {
        using aegis::editor::formatChannels;
        CHECK(formatChannels(Format::R8_UNORM) == InspectChannels::Red);
        CHECK(formatChannels(Format::D32_SFLOAT) == InspectChannels::Red);
        CHECK(formatChannels(Format::RG16_SFLOAT) == (InspectChannels::Red | InspectChannels::Green));
        CHECK(formatChannels(Format::B10G11R11_UFLOAT) == InspectChannels::Rgb);
        CHECK(formatChannels(Format::RGBA16_SFLOAT) == (InspectChannels::Rgb | InspectChannels::Alpha));
        CHECK(formatChannels(Format::Unknown) == InspectChannels::None);
    }

    TEST_CASE("one channel alone shows as opaque grey, alpha too")
    {
        using aegis::editor::channelSwizzle;
        using aegis::rhi::Swizzle;
        using enum aegis::rhi::ComponentSwizzle;
        CHECK(channelSwizzle(InspectChannels::Red) == Swizzle{ Red, Red, Red, One });
        CHECK(channelSwizzle(InspectChannels::Green) == Swizzle{ Green, Green, Green, One });
        CHECK(channelSwizzle(InspectChannels::Blue) == Swizzle{ Blue, Blue, Blue, One });
        CHECK(channelSwizzle(InspectChannels::Alpha) == Swizzle{ Alpha, Alpha, Alpha, One });
    }

    TEST_CASE("several channels show as their colors, transparent only with alpha among them")
    {
        using aegis::editor::channelSwizzle;
        using aegis::rhi::Swizzle;
        using enum aegis::rhi::ComponentSwizzle;
        CHECK(channelSwizzle(InspectChannels::Rgb) == Swizzle{ Red, Green, Blue, One });
        CHECK(channelSwizzle(InspectChannels::Rgb | InspectChannels::Alpha) == Swizzle{ Red, Green, Blue, Alpha });
        CHECK(channelSwizzle(InspectChannels::Red | InspectChannels::Blue) == Swizzle{ Red, Zero, Blue, One });
        CHECK(channelSwizzle(InspectChannels::Green | InspectChannels::Alpha) == Swizzle{ Zero, Green, Zero, Alpha });
    }

    TEST_CASE("no channel shows as opaque black")
    {
        using enum aegis::rhi::ComponentSwizzle;
        CHECK(aegis::editor::channelSwizzle(InspectChannels::None) == aegis::rhi::Swizzle{ Zero, Zero, Zero, One });
    }

    TEST_CASE("a texture starts at its colors in 0 to 1 and depth at 0 to 0.1, alone as grey")
    {
        aegis::render_passes::TextureInspection inspection{ .name = "Main/Depth", .mip = 3, .layer = 2, .channels = InspectChannels::Alpha, .rangeMin = 0.5f, .rangeMax = 0.6f };
        aegis::editor::resetInspection(inspection, Format::D32_SFLOAT);
        CHECK(inspection.name == "Main/Depth");
        CHECK(inspection.mip == 0);
        CHECK(inspection.layer == 0);
        CHECK(inspection.channels == InspectChannels::Red);
        CHECK(inspection.rangeMin == doctest::Approx(0.0f));
        CHECK(inspection.rangeMax == doctest::Approx(0.1f));

        aegis::editor::resetInspection(inspection, Format::RGBA16_SFLOAT);
        CHECK(inspection.channels == InspectChannels::Rgb); // Alpha only alone
        CHECK(inspection.rangeMin == doctest::Approx(0.0f));
        CHECK(inspection.rangeMax == doctest::Approx(1.0f));
    }

    TEST_CASE("a mip halves the extent down to one texel")
    {
        using aegis::editor::mipExtent;
        CHECK(mipExtent({ 1280, 720 }, 0) == Extent2D{ 1280, 720 });
        CHECK(mipExtent({ 1280, 720 }, 1) == Extent2D{ 640, 360 });
        CHECK(mipExtent({ 1280, 720 }, 10) == Extent2D{ 1, 1 });
        CHECK(mipExtent({ 1280, 720 }, 40) == Extent2D{ 1, 1 });
    }

    TEST_CASE("the texel under a point of the image is clamped to the texture")
    {
        using aegis::editor::texelAt;
        using Texel = std::array<std::uint32_t, 2>;
        CHECK(texelAt(0.0f, 0.0f, { 640, 360 }) == Texel{ 0, 0 });
        CHECK(texelAt(0.5f, 0.5f, { 640, 360 }) == Texel{ 320, 180 });
        CHECK(texelAt(1.0f, 1.0f, { 640, 360 }) == Texel{ 639, 359 });
        CHECK(texelAt(-0.2f, 1.5f, { 640, 360 }) == Texel{ 0, 359 });
        CHECK(texelAt(0.7f, 0.7f, { 1, 1 }) == Texel{ 0, 0 });
    }

    TEST_CASE("only a new name steps the revision")
    {
        TexturePreview preview;
        CHECK(preview.revision() == 0);
        CHECK(preview.state() == State::None);
        preview.clear(); // Nothing inspected: nothing to rebuild
        CHECK(preview.revision() == 0);

        preview.inspect("Main/Normal");
        CHECK(preview.revision() == 1);
        CHECK(preview.state() == State::Pending);
        preview.inspect("Main/Normal");
        preview.inspection().mip = 2;
        preview.inspection().rangeMax = 4.0f;
        CHECK(preview.revision() == 1);

        preview.inspect("Main/Depth");
        CHECK(preview.revision() == 2);
        preview.clear();
        CHECK(preview.revision() == 3);
        CHECK_FALSE(preview.inspecting());
        CHECK(preview.state() == State::None);
    }

    TEST_CASE("the graph built for the name has the inspection in the main view")
    {
        TexturePreview preview;
        CHECK_FALSE(build(preview));

        preview.inspect("Main/Depth");
        preview.inspection().rangeMax = 0.6f;
        CHECK(preview.state() == State::Pending);
        CHECK(build(preview));
        CHECK(preview.state() == State::Shown);
        // A new texture starts at its format's settings
        CHECK(preview.inspection().channels == InspectChannels::Red);
        CHECK(preview.inspection().rangeMax == doctest::Approx(0.1f));

        // Another build for the same texture keeps what the panel set
        preview.inspection().rangeMax = 0.05f;
        CHECK(build(preview));
        CHECK(preview.inspection().rangeMax == doctest::Approx(0.05f));

        // The unscoped atlas and the main view's shadow map are textures it can show too
        for (const auto* name : { "Main/DirectionalShadowMap", "ShadowAtlas" })
        {
            CAPTURE(name);
            preview.inspect(name);
            CHECK(build(preview));
            CHECK(preview.state() == State::Shown);
        }
    }

    TEST_CASE("a missing texture and one it can't show are told apart and declare nothing")
    {
        TexturePreview preview;
        preview.inspect("Main/Missing");
        CHECK_FALSE(build(preview));
        CHECK(preview.state() == State::Missing);

        preview.inspect("Main/Inspect"); // Not before the inspection declares it
        CHECK_FALSE(build(preview));
        CHECK(preview.state() == State::Missing);

        // A view other than the editor's has none
        preview.inspect("Other/Normal");
        CHECK_FALSE(build(preview, { "Other" }));
        CHECK(preview.state() == State::Pending);
    }
}
