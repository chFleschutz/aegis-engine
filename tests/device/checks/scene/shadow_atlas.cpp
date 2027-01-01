module aegis.test;

import std;
import aegis.engine;
import aegis.render_graph;
import aegis.render_passes;
import aegis.rhi;
import aegis.world;

namespace aegis::test
{
namespace
{
// The atlas changes its size while the UI shows a view: resizing it must leave the view's texture registered.
class ShadowAtlasCheck final : public SecondViewCheck
{
public:
    // "ShadowAtlas" follows the spot and point lights' castsShadows, each frame after an edit: the test
    // scene's casting spot light (full), its shadow off (1x1), the point light's on (full), off (1x1), the spot light's
    // on again (full). The graph and its passes stay the same, and every frame renders validation-clean.
    auto beforeUpdate(FrameContext& context, std::uint32_t frame) -> std::expected<void, std::string> override
    {
        constexpr std::uint32_t spotOffFrame{ 1 }; // Frame 0 rendered the scene's lights
        constexpr std::uint32_t pointOnFrame{ 2 };
        constexpr std::uint32_t pointOffFrame{ 3 };
        constexpr std::uint32_t spotOnFrame{ 4 };
        constexpr std::uint32_t lastFrame{ 5 };
        if (frame < spotOffFrame || frame > lastFrame)
            return {};

        auto& registry = context.world.registry();
        // What the last frame rendered with: shadowAtlasExtent while a light casts, else 1x1.
        const auto check = [&](bool used) -> std::expected<void, std::string> {
            const auto atlas = context.frameGraph.declarations().find(render_passes::names::shadowAtlas);
            if (!atlas)
                return std::unexpected{ std::format("the frame graph has no \"{}\"", render_passes::names::shadowAtlas) };
            const auto extent = context.frameGraph.pool().extent(*atlas);
            const auto expected = used ? render_passes::shadowAtlasExtent : rhi::Extent2D{ 1, 1 };
            if (extent != expected)
                return std::unexpected{ std::format("frame {}: the atlas is {}x{}, expected {}x{}", frame, extent.x, extent.y, expected.x, expected.y) };
            if (&context.frameGraph != m_atlasGraph || context.frameGraph.passes() != m_atlasPasses)
                return std::unexpected{ std::format("frame {}: the frame graph or its passes were recreated", frame) };
            return {};
        };

        if (frame == spotOffFrame)
        {
            for (auto&& [entity, light] : registry.view<SpotLight>().each())
            {
                if (light.castsShadows)
                    m_atlasSpot = world::Entity{ entity };
            }
            for (auto&& [entity, light] : registry.view<PointLight>().each())
            {
                if (!light.castsShadows)
                    m_atlasPoint = world::Entity{ entity };
            }
            if (!m_atlasSpot || !m_atlasPoint)
                return std::unexpected{ std::format("{} needs a spot light that casts shadows and a point light that doesn't", run().scene) };
            m_atlasGraph = &context.frameGraph;
            m_atlasPasses = context.frameGraph.passes();
            if (auto checked = check(true); !checked)
                return checked;
            registry.get<SpotLight>(m_atlasSpot).castsShadows = false;
        }
        else if (frame == pointOnFrame)
        {
            if (auto checked = check(false); !checked)
                return checked;
            registry.get<PointLight>(m_atlasPoint).castsShadows = true;
        }
        else if (frame == pointOffFrame)
        {
            if (auto checked = check(true); !checked)
                return checked;
            registry.get<PointLight>(m_atlasPoint).castsShadows = false;
        }
        else if (frame == spotOnFrame)
        {
            if (auto checked = check(false); !checked)
                return checked;
            registry.get<SpotLight>(m_atlasSpot).castsShadows = true;
        }
        else if (frame == lastFrame)
        {
            if (auto checked = check(true); !checked)
                return checked;
            std::println("Shadow atlas verified: \"{}\" follows the casting lights (spot, none, point, none, spot) in the same frame graph", render_passes::names::shadowAtlas);
        }
        return {};
    }

private:
    world::Entity m_atlasSpot;                               // The scene's casting spot light
    world::Entity m_atlasPoint;                              // The scene's point light, not casting
    const render_graph::FrameGraph* m_atlasGraph{ nullptr }; // The graph of the first check
    std::vector<render_graph::RenderPass*> m_atlasPasses;    // Its passes
};

const RegisterSceneCheck<ShadowAtlasCheck> registered{ {
    .name = "shadow-atlas",
    .summary = "the shadow atlas is full only while a spot or point light casts, in the same frame graph",
} };
}
}
