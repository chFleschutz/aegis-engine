module aegis.render_passes;
import std;
import aegis.rhi;

namespace aegis::render_passes
{
auto RenderSystems::createResources(PipelineLibrary& pipelines, rhi::Device& device, const RenderTargets& targets)
    -> std::expected<void, render_graph::Error>
{
    for (const auto& system : m_systems)
    {
        if (auto created = system->createResources(pipelines, device, targets); !created)
            return created;
    }
    return {};
}

auto RenderSystems::prepare(const FrameScene& frameScene) -> std::expected<void, render_graph::Error>
{
    for (const auto& system : m_systems)
    {
        if (auto prepared = system->prepare(frameScene); !prepared)
            return prepared;
    }
    return {};
}

auto RenderSystems::render(const RenderContext& context) -> void
{
    for (const auto& system : m_systems)
        system->render(context);
}
}
