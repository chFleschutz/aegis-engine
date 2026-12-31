module aegis.editor;
import std;
import aegis.render_graph;
import aegis.render_passes;

namespace aegis::editor
{
auto viewModeLabel(render_passes::LightingViewMode mode) -> std::string_view
{
    const auto found = std::ranges::find(viewModeNames, mode, &ViewModeName::mode);
    return found == viewModeNames.end() ? std::string_view{} : found->label;
}

auto lightingSettings(std::span<const render_graph::PassDescription> passes) -> render_passes::LightingPass::Settings*
{
    const auto* type = render_passes::passSettingsTypes().find<render_passes::LightingPass::Settings>();
    for (const auto& description : passes)
    {
        if (description.scope != render_passes::names::mainView)
            continue;
        if (const auto settings = description.pass->settings(); settings && &settings->type == type)
            return static_cast<render_passes::LightingPass::Settings*>(settings->object);
    }
    return nullptr;
}
}
