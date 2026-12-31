export module aegis.editor:view_modes;
import std;
import aegis.render_graph;
import aegis.render_passes;

export namespace aegis::editor
{
/// @brief A lighting view mode with the name the viewport's view-mode menu shows for it (reflect::EnumNames holds its
///        save name).
struct ViewModeName
{
    render_passes::LightingViewMode mode;
    std::string_view label;
};

/// @brief The view-mode menu's entries, in its order: every render_passes::LightingViewMode once.
inline constexpr auto viewModeNames = std::to_array<ViewModeName>({
    { render_passes::LightingViewMode::SceneColor, "Scene color" },
    { render_passes::LightingViewMode::Albedo, "Albedo" },
    { render_passes::LightingViewMode::Normal, "Normal" },
    { render_passes::LightingViewMode::AmbientOcclusion, "Ambient occlusion" },
    { render_passes::LightingViewMode::Roughness, "Roughness" },
    { render_passes::LightingViewMode::Metallic, "Metallic" },
    { render_passes::LightingViewMode::Emissive, "Emissive" },
    { render_passes::LightingViewMode::ShadowCascades, "Shadow cascades" },
    { render_passes::LightingViewMode::LightClusters, "Light clusters" },
});

/// @brief The menu's name of 'mode' (viewModeNames); empty for a value it doesn't list.
[[nodiscard]] auto viewModeLabel(render_passes::LightingViewMode mode) -> std::string_view;

/// @brief The lighting settings the viewport's lighting passes read (render_passes::RenderSettings::lighting): the settings
///        object of the first of 'passes' (render_graph::FrameGraph::describePasses) in the scope of the viewport's view,
///        names::mainView, whose RenderPass::settings type is render_passes::LightingPass::Settings, as the Renderer panel
///        finds them. A preview's view reads others, which this never gives. Null when no such pass has them.
[[nodiscard]] auto lightingSettings(std::span<const render_graph::PassDescription> passes) -> render_passes::LightingPass::Settings*;
}
