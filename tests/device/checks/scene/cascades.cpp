module aegis.test;

import std;
import aegis.engine;
import aegis.render_graph;
import aegis.render_passes;
import aegis.world;

namespace aegis::test
{
namespace
{
// The shadow cascades follow the directional light's presence and count while the UI shows a view: resizing them must leave
// its texture registered.
class CascadesCheck final : public SecondViewCheck
{
public:
    // The main view's shadow map follows the directional light, each frame after an edit: the scene's light,
    // no light (one 1x1 layer), the light back with one cascade, then with three. The graph and its passes stay the same.
    auto beforeUpdate(FrameContext& context, std::uint32_t frame) -> std::expected<void, std::string> override
    {
        constexpr std::uint32_t removeFrame{ 1 }; // Frame 0 rendered the scene's light
        constexpr std::uint32_t oneFrame{ 2 };
        constexpr std::uint32_t threeFrame{ 3 };
        constexpr std::uint32_t lastFrame{ 4 };
        if (frame < removeFrame || frame > lastFrame)
            return {};

        auto& registry = context.world.registry();
        const auto describeSize = [](const render_passes::ShadowMapSize& size) {
            return std::format("{}x{} with {} layers", size.extent.x, size.extent.y, size.layers);
        };
        // What the last frame rendered with: a layer at shadowMapExtent for each of 'full' cascades, or one 1x1 layer.
        const auto check = [&](std::uint32_t full) -> std::expected<void, std::string> {
            const auto size = shadowMapSize(context.frameGraph);
            if (!size)
                return std::unexpected{ size.error() };
            const auto expected = full == 0 ? render_passes::ShadowMapSize{ .extent = { 1, 1 }, .layers = 1 }
                                            : render_passes::ShadowMapSize{ .extent = render_passes::shadowMapExtent, .layers = full };
            if (*size != expected)
                return std::unexpected{ std::format("frame {}: the shadow map is {}, expected {}", frame, describeSize(*size), describeSize(expected)) };
            if (&context.frameGraph != m_cascadeGraph || context.frameGraph.passes() != m_cascadePasses)
                return std::unexpected{ std::format("frame {}: the frame graph or its passes were recreated", frame) };
            return {};
        };

        if (frame == removeFrame)
        {
            m_sun = context.world.directionalLight();
            if (!m_sun || !registry.has<DirectionalLight>(m_sun))
                return std::unexpected{ std::format("{} has no directional light", run().scene) };
            m_cascadeGraph = &context.frameGraph;
            m_cascadePasses = context.frameGraph.passes();
            m_cascadeLight = registry.get<DirectionalLight>(m_sun);
            if (auto checked = check(std::clamp(m_cascadeLight.shadowCascades, 1u, render_passes::maxShadowCascades)); !checked)
                return checked;
            registry.remove<DirectionalLight>(m_sun);
        }
        else if (frame == oneFrame)
        {
            if (auto checked = check(0); !checked)
                return checked;
            auto light = m_cascadeLight;
            light.shadowCascades = 1;
            registry.add<DirectionalLight>(m_sun, light);
        }
        else if (frame == threeFrame)
        {
            if (auto checked = check(1); !checked)
                return checked;
            registry.get<DirectionalLight>(m_sun).shadowCascades = 3;
        }
        else if (frame == lastFrame)
        {
            if (auto checked = check(3); !checked)
                return checked;
            std::println("Cascades verified: the shadow map's layers follow the light ({} cascades, none, 1, 3) in the same frame graph", m_cascadeLight.shadowCascades);
        }
        return {};
    }

private:
    // The extent and layers of the main view's "DirectionalShadowMap".
    [[nodiscard]] static auto shadowMapSize(render_graph::FrameGraph& graph) -> std::expected<render_passes::ShadowMapSize, std::string>
    {
        const auto name = render_graph::scopedName(render_passes::names::mainView, render_passes::names::directionalShadowMap);
        const auto map = graph.declarations().find(name);
        if (!map)
            return std::unexpected{ std::format("the frame graph has no \"{}\"", name) };
        const auto& pool = graph.pool();
        return render_passes::ShadowMapSize{ .extent = pool.extent(*map), .layers = pool.device().get(pool.texture(*map).image).arrayLayers() };
    }

    world::Entity m_sun;                                       // The scene's directional light
    DirectionalLight m_cascadeLight;                           // The light as the scene file left it
    const render_graph::FrameGraph* m_cascadeGraph{ nullptr }; // The graph of the first check
    std::vector<render_graph::RenderPass*> m_cascadePasses;    // Its passes
};

const RegisterSceneCheck<CascadesCheck> registered{ {
    .name = "cascades",
    .summary = "the shadow map's cascades follow the directional light in the same frame graph",
} };
}
}
