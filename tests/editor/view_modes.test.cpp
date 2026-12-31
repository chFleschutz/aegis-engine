#include <doctest/doctest.h>

import std;
import aegis.editor;
import aegis.reflect;
import aegis.render_graph;
import aegis.render_passes;

namespace
{
using aegis::editor::lightingSettings;
using aegis::editor::viewModeLabel;
using aegis::editor::viewModeNames;
using aegis::render_passes::LightingViewMode;
using namespace aegis::render_graph;
using namespace aegis::render_passes;

const FrameSceneSource scene; // Never bound: the passes are only constructed
PipelineLibrary pipelines;    // Never asked for a pipeline: no pass creates its resources

// The passes of 'builder' as a frame graph describes them (FrameGraph::describePasses), all in 'scope'.
auto describe(const GraphBuilder& builder, std::string_view scope) -> std::vector<PassDescription>
{
    std::vector<PassDescription> passes;
    for (const auto& pass : builder.addedPasses())
        passes.push_back({ .pass = pass.get(), .name = {}, .scope = scope, .reads = {}, .writes = {} });
    return passes;
}
}

TEST_SUITE("editor::viewModeNames")
{
    TEST_CASE("names every lighting view mode the save names list, once")
    {
        const auto& saved = aegis::reflect::EnumNames<LightingViewMode>::values;
        CHECK(viewModeNames.size() == saved.size());
        for (const auto& [saveName, mode] : saved)
        {
            CAPTURE(saveName);
            CHECK(std::ranges::count(viewModeNames, mode, &aegis::editor::ViewModeName::mode) == 1);
            CHECK_FALSE(viewModeLabel(mode).empty());
        }
    }

    TEST_CASE("the menu starts with the scene color and shows display names")
    {
        CHECK(viewModeNames.front().mode == LightingViewMode::SceneColor);
        CHECK(viewModeLabel(LightingViewMode::SceneColor) == "Scene color");
        CHECK(viewModeLabel(LightingViewMode::AmbientOcclusion) == "Ambient occlusion");
        CHECK(viewModeLabel(LightingViewMode::Normal) == "Normal");
        CHECK(viewModeLabel(static_cast<LightingViewMode>(99)).empty());
    }
}

TEST_SUITE("editor::lightingSettings")
{
    TEST_CASE("finds the settings the lighting passes read, past passes with other settings or none")
    {
        RenderSettings settings;
        GraphBuilder builder;
        builder.add<ForwardPass>(scene, pipelines, 0u, std::nullopt, &settings.lighting);
        builder.add<TemporalAaPass>(scene, pipelines, settings.temporalAa);
        builder.add<LightingPass>(scene, pipelines, settings.lighting);
        const auto passes = describe(builder, names::mainView);
        CHECK(lightingSettings(passes) == &settings.lighting);
    }

    TEST_CASE("finds the viewport's, not a preview's before it")
    {
        RenderSettings previewSettings;
        GraphBuilder preview;
        preview.add<LightingPass>(scene, pipelines, previewSettings.lighting);
        RenderSettings settings;
        GraphBuilder viewport;
        viewport.add<LightingPass>(scene, pipelines, settings.lighting);
        auto passes = describe(preview, "Preview");
        CHECK(lightingSettings(passes) == nullptr);
        passes.append_range(describe(viewport, names::mainView));
        CHECK(lightingSettings(passes) == &settings.lighting);
    }

    TEST_CASE("is null without a lighting pass")
    {
        RenderSettings settings;
        GraphBuilder builder;
        builder.add<TemporalAaPass>(scene, pipelines, settings.temporalAa);
        CHECK(lightingSettings(describe(builder, names::mainView)) == nullptr);
        CHECK(lightingSettings({}) == nullptr);
    }
}
