export module aegis.render_passes:pass_settings;
import std;
import aegis.reflect;
import aegis.render_graph;
import :ambient_occlusion;
import :gpu_driven;
import :gpu_types;
import :lighting_pass;
import :post_effects;

// The save-file names of the lighting pass's view modes
export template<>
struct aegis::reflect::EnumNames<aegis::render_passes::LightingViewMode>
{
    using Mode = aegis::render_passes::LightingViewMode;
    static constexpr auto values = std::to_array<std::pair<std::string_view, Mode>>({
        { "SceneColor", Mode::SceneColor },
        { "Albedo", Mode::Albedo },
        { "AmbientOcclusion", Mode::AmbientOcclusion },
        { "Roughness", Mode::Roughness },
        { "Metallic", Mode::Metallic },
        { "Emissive", Mode::Emissive },
        { "ShadowCascades", Mode::ShadowCascades },
        { "LightClusters", Mode::LightClusters },
        { "Normal", Mode::Normal },
    });
};

export namespace aegis::render_passes
{
/// @brief The pass settings of the engine's passes, grouped: one object that outlives the frame graphs
///        (DefaultPassesDesc::settings), so a rebuilt graph keeps what was set and every view's passes read the same,
///        but for those of a view with a world of its own (DefaultPassesDesc::ownWorlds).
struct RenderSettings
{
    TemporalAaPass::Settings temporalAa;             // Read by each main view's TemporalAaPass and SceneUpdatePass
    AmbientOcclusionPass::Settings ambientOcclusion; // Read by each main view's AmbientOcclusionPass and LightingPass
    LightingPass::Settings lighting;
    BloomPass::Settings bloom;
    CullingPass::Settings culling; // Read by each main view's phase-2 culling and geometry passes on the GPU-driven path
};

/// @brief The Settings types of the engine's passes (TemporalAaPass::Settings, AmbientOcclusionPass::Settings,
///        LightingPass::Settings, BloomPass::Settings, CullingPass::Settings), registered in the reflect::TypeCategory::Settings category: what
///        RenderPass::settings names. Built on first use.
[[nodiscard]] auto passSettingsTypes() -> const reflect::TypeRegistry&;

/// @brief Whether passSettingsTypes registered every type: its registration's first error, or else the registry's
///        TypeRegistry::validate. The engine checks it once at startup, before a pass reads the registry.
[[nodiscard]] auto validatePassSettingsTypes() -> std::expected<void, reflect::Error>;
}

export namespace aegis::render_passes::detail
{
/// @brief The PassSettings of 'object', an instance of 'type', which passSettingsTypes registers (asserted).
[[nodiscard]] auto passSettings(std::type_index type, void* object) -> render_graph::PassSettings;
}

export namespace aegis::render_passes
{
/// @brief What a pass's RenderPass::settings returns for its settings object 'settings', whose type passSettingsTypes
///        registers (asserted).
template<typename Settings>
[[nodiscard]] auto passSettingsOf(Settings& settings) -> render_graph::PassSettings
{
    return detail::passSettings(std::type_index{ typeid(Settings) }, &settings);
}
}
