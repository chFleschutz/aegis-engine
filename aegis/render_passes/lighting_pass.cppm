export module aegis.render_passes:lighting_pass;
import std;
import :ambient_occlusion;
import aegis.render_passes.scene;
import :gpu_types;
import :pipeline_library;
import aegis.render_graph;
import aegis.assets;
import aegis.rhi;
import aegis.math;

export namespace aegis::render_passes
{
/// @brief Writes the frame's point and spot lights into "Lights" (a per-frame buffer of LightData, point lights
///        first), which the lighting passes of all views read. The buffer grows with the light count in prepare
///        (ResourcePool::reserveBuffer).
class LightUpdatePass : public render_graph::RenderPass
{
public:
    /// @brief Lights the buffer holds before it first grows.
    static constexpr std::uint32_t initialCapacity{ 256 };

    LightUpdatePass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene);

    [[nodiscard]] auto name() const -> std::string_view override;
    /// @brief Grows the light buffer to the frame's lights.
    [[nodiscard]] auto prepare(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error> override;
    auto execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void override;

private:
    const FrameSceneSource& m_scene;
    render_graph::ResourceId m_lights;
};

/// @brief Deferred PBR lighting: G-buffer, with each pixel's position unprojected from the view's "Depth" through its
///        "CameraData" (CameraData::inverseJitteredProjection), + the frame's lights ("Lights", LightUpdatePass), the
///        view's light clusters ("LightClusters" and "LightIndices", its LightCullingPass's) and environment, the
///        directional light's shadow map ("DirectionalShadowMap", a layer per cascade), the spot and point lights' shadow atlas and the BRDF lookup table (its
///        PipelineLibrary's) -> "SceneColor" (RGBA16F). A scene without an environment gets no image-based light (the
///        library's black cube stands in for its maps), and its direct lights still light it. With the view's
///        ambient occlusion settings, the material's ambient occlusion is multiplied by the view's "AmbientOcclusion"
///        (its AmbientOcclusionPass's) while that pass runs (detail::ambientOcclusionRuns): the product dims the
///        image-based light, never direct light, and the AmbientOcclusion view mode shows it.
class LightingPass : public render_graph::RenderPass
{
public:
    /// @brief Tuning knobs and debug views, not scene data: registered with aegis.reflect (passSettingsTypes), so the
    ///        editor's renderer panel shows them. The pass reads them from its caller's object (RenderSettings::lighting).
    struct Settings
    {
        float ambientOcclusionFactor{ 1.0f };
        LightingViewMode viewMode{ LightingViewMode::SceneColor };
        /// @brief Shade each pixel with its cluster's lights (LightCullingPass); off, with every light.
        bool clusteredLights{ true };
    };

    /// @brief The shadow map whose layers shadow the directional light, one per cascade, and the atlas of the spot and point
    ///        lights' shadow views, each sampled with 3x3 PCF.
    struct ShadowMaps
    {
        std::uint32_t view; // The index in FrameScene::views of the first cascade's view; the others follow it (their cameras)
        /// @brief The view's "DirectionalShadowMap" by full name, "<view>/DirectionalShadowMap" (scopedName): a layer per
        ///        cascade.
        std::string map;
        /// @brief "ShadowAtlas", whose tiles the light records and the point shadows name; none: the spot and point
        ///        lights are unshadowed.
        std::optional<std::string> atlas;
    };

    /// @param settings Read while recording, never copied; it must outlive the pass.
    /// @param view The index of the view in FrameScene::views it lights (its camera position).
    /// @param shadow None: the directional light is unshadowed.
    /// @param ambientOcclusion The settings of the view's AmbientOcclusionPass (RenderSettings::ambientOcclusion), read
    ///        while recording; null: the view has none, and the material's ambient occlusion is used alone.
    LightingPass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene, PipelineLibrary& pipelines,
        Settings& settings, std::uint32_t view = 0, std::optional<ShadowMaps> shadow = std::nullopt,
        const AmbientOcclusionPass::Settings* ambientOcclusion = nullptr);
    [[nodiscard]] auto name() const -> std::string_view override;
    [[nodiscard]] auto createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error> override;
    auto execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void override;
    [[nodiscard]] auto settings() -> std::optional<render_graph::PassSettings> override;

private:
    const FrameSceneSource& m_scene;
    PipelineLibrary& m_pipelines;
    Settings& m_settings;
    std::uint32_t m_view;
    render_graph::ResourceId m_cameraData;
    render_graph::ResourceId m_depth;
    std::array<render_graph::ResourceId, 4> m_gBuffer; // Normal, Albedo, ARM, Emissive
    render_graph::ResourceId m_sceneColor;
    render_graph::ResourceId m_uniforms;
    render_graph::ResourceId m_lights;
    render_graph::ResourceId m_lightClusters;
    render_graph::ResourceId m_lightIndices;
    std::optional<std::uint32_t> m_shadowView;
    render_graph::ResourceId m_shadowMap{};                // "DirectionalShadowMap"; invalid without shadow views
    std::optional<render_graph::ResourceId> m_shadowAtlas; // None without spot and point shadow views
    const AmbientOcclusionPass::Settings* m_ambientOcclusionSettings;
    std::optional<render_graph::ResourceId> m_ambientOcclusion; // "AmbientOcclusion"; none without its settings
    rhi::SamplerDescriptor m_shadowSampler{};                   // The library's; set with shadow views
    const rhi::Pipeline* m_pipeline{ nullptr };
    std::shared_ptr<assets::Texture> m_brdfLut;   // The library's, not per environment
    std::shared_ptr<assets::Texture> m_blackCube; // The library's: the maps of a scene without an environment
};

/// @brief Assigns the frame's point and spot lights ("Lights", LightUpdatePass) to the clusters of a main view on the
///        GPU, each light to the clusters its sphere (position, range) touches: "LightClusters" (LightClusterData per
///        cluster) and "LightIndices" (up to maxClusterLights indices into the light buffer per cluster, in its order).
///        The clusters split the view's frustum into lightClusterTilesX x lightClusterTilesY screen tiles and
///        lightClusterSlices depth slices (detail::clusterBounds). Records nothing while the lighting settings'
///        clusteredLights is off, or without a camera or lights; the view's LightingPass then loops over every light.
class LightCullingPass : public render_graph::RenderPass
{
public:
    /// @param settings The view's lighting settings (RenderSettings::lighting), read while recording.
    /// @param view The index of the view in FrameScene::views whose clusters it fills (its camera).
    LightCullingPass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene, PipelineLibrary& pipelines,
        const LightingPass::Settings& settings, std::uint32_t view = 0);

    [[nodiscard]] auto name() const -> std::string_view override;
    [[nodiscard]] auto createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error> override;
    auto execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void override;

private:
    const FrameSceneSource& m_scene;
    PipelineLibrary& m_pipelines;
    const LightingPass::Settings& m_settings;
    std::uint32_t m_view;
    render_graph::ResourceId m_cameraData;
    render_graph::ResourceId m_lights;
    render_graph::ResourceId m_clusters;
    render_graph::ResourceId m_indices;
    const rhi::Pipeline* m_pipeline{ nullptr };
};
}

export namespace aegis::render_passes::detail
{
/// @brief The light records of the scene's point and spot lights, in the order the light buffer holds them: the point
///        lights, then the spot lights, each in the scene's order. A spot light with a spot shadow view that has a
///        camera and a tile (FrameScene::SpotLight::shadowView, fitShadowViews) carries its shadow (packSpotShadow); a
///        point light with point shadow views (packPointShadow) the index of its entry of LightingUniforms::pointShadows,
///        which counts those lights in the scene's order, at most maxShadowedPointLights.
[[nodiscard]] auto packLights(const FrameScene& scene) -> std::vector<LightData>;

/// @brief Fills the shadow of a spot light's record: the view-projection of 'camera' (a spot shadow view's, fitSpotShadow),
///        the tile 'tile' of "ShadowAtlas" in uv, the light's bias and the texel size of the tile.
auto packSpotShadow(LightData& data, const FrameScene::SpotLight& light, const FrameScene::Camera& camera, rhi::Rect2D tile) -> void;

/// @brief The shadow of a point light with point shadow views (FrameScene::PointLight::shadowView, fitShadowViews): the
///        view-projections of its six views and their tiles of "ShadowAtlas" in uv, its bias and the texel size of a
///        tile; none when it has no views, or one of them lacks a camera or a tile.
[[nodiscard]] auto packPointShadow(const FrameScene& scene, const FrameScene::PointLight& light) -> std::optional<PointShadowData>;

/// @brief The light record of a point light: a cone that lets everything through.
[[nodiscard]] auto packLight(const FrameScene::PointLight& light) -> LightData;
/// @brief The light record of a spot light. An outer cone narrower than the inner one is treated as as wide as it
///        (a hard edge).
[[nodiscard]] auto packLight(const FrameScene::SpotLight& light) -> LightData;

/// @brief The light clusters for packLighting: the buffers LightCullingPass fills and the view's size in pixels.
struct LightClusterInput
{
    rhi::DeviceAddress clusters; // "LightClusters"
    rhi::DeviceAddress indices;  // "LightIndices"
    math::Float2 extent;
};

/// @brief The shadow maps for packLighting: the cascades' shadow views and the descriptors of their array texture and
///        of the spot and point lights' shadow atlas.
struct ShadowMapInput
{
    std::uint32_t view;                          // The index in FrameScene::views of the first cascade's shadow view; the others follow it
    rhi::TextureDescriptor map{};                // "DirectionalShadowMap", a layer per cascade
    std::optional<rhi::TextureDescriptor> atlas; // None: the spot and point lights are unshadowed
};

/// @brief The lighting block for the camera of the view 'view', the ambient and directional light, and the lights
///        in the buffer at 'lights' (packLights' records, of which 'lightCapacity' fit). A missing piece keeps its
///        default (no ambient, a dark directional light along +Z, the camera at the origin); lights that don't fit
///        are left out, spot lights first. The directional light is shadowed by the cascades of 'shadow' when there
///        is one and the view has a camera: the light's cascade count of them (shadowCascadeSplits), as far as their
///        views have cameras (orthographic ones, fitDirectionalShadow's), each sampling its layer of shadow->map. The spot and point lights are shadowed
///        through shadow->atlas when there is one: the spot lights' records carry their tiles, and the point lights'
///        shadows are packPointShadow's, in the entries their records name (packLights). The ambient light reflects the scene
///        environment's maps, with 'brdfLut' (Ibl::brdfLut, the lighting pass's); a map the environment lacks is
///        'blackCube' (PipelineLibrary::blackCube), so the scene gets no image-based light. The point and spot lights are shaded
///        by cluster through 'clusters' when it is given and there are lights and a camera for the view, with the
///        slices clusterDepthRange gives its projection; otherwise lighting::shade loops over all of them. The scene's fog
///        is on when it has one and the view a camera, the sky fogged at the camera's far plane (viewFarDistance), and
///        it scatters light from the sun only with a directional light.
[[nodiscard]] auto packLighting(const FrameScene& scene, std::uint32_t view, rhi::DeviceAddress lights,
    std::uint32_t lightCapacity, float ambientOcclusionFactor, LightingViewMode viewMode,
    std::optional<ShadowMapInput> shadow = std::nullopt, rhi::TextureDescriptor brdfLut = {},
    rhi::TextureDescriptor blackCube = {}, std::optional<LightClusterInput> clusters = std::nullopt) -> LightingUniforms;

/// @brief The lights a view shades with, which LightCullingPass assigns to its clusters: the scene's point and spot
///        lights, as far as 'lightCapacity' records fit in the light buffer.
[[nodiscard]] auto shadedLightCount(const FrameScene& scene, std::uint32_t lightCapacity) -> std::uint32_t;

// The light clusters' math, mirrored by modules/lighting.slang (lighting::clusterSlice, clusterIndex, clusterBounds
// and sphereTouchesBox), so tests can pin it. Change them together. A cluster's index is its tile's x, plus its tile's
// y times lightClusterTilesX, plus its slice times the tiles of a slice.

/// @brief A box in a camera's view space, between its least and its greatest corner.
struct ClusterBounds
{
    math::Float3 min;
    math::Float3 max;
};

/// @brief Where the depth slices of a camera with 'projection' start and end, in meters along its axis: its near plane
///        (x) and its far plane (y), as far as lightClusterFar. Both come from the projection, as shadowCascadeSplits
///        derives them.
[[nodiscard]] auto clusterDepthRange(const math::Float4x4& projection) -> math::Float2;

/// @brief The farthest viewFarDistance gives: a projection without a far plane gets it.
inline constexpr float maxViewFarDistance{ 1.0e6f };

/// @brief The distance of the far plane of a camera with 'projection', in meters along its axis, as clusterDepthRange
///        derives it: the distance the sky is fogged at (LightingUniforms::fogSkyDistance). At most maxViewFarDistance.
[[nodiscard]] auto viewFarDistance(const math::Float4x4& projection) -> float;

/// @brief The depth slice of a point 'viewDepth' meters along the camera's axis, with the slices exponential between
///        'near' and 'far' (clusterDepthRange): each lightClusterSlices-th of the way in log(depth). Before 'near' it
///        is the first, past 'far' the last.
[[nodiscard]] auto clusterSlice(float viewDepth, float near, float far) -> std::uint32_t;

/// @brief The cluster of the pixel at 'pixel' (its center, in pixels from the view's top left corner) of a view of
///        'extent' pixels, 'viewDepth' meters along the camera's axis.
[[nodiscard]] auto clusterIndex(const math::Float2& pixel, const math::Float2& extent, float viewDepth, float near, float far)
    -> std::uint32_t;

/// @brief The view-space box around the cluster 'cluster' of a camera whose inverse projection is
///        'inverseProjection': the corners of its tile unprojected and carried along to its slice's depths. The first
///        slice starts at the camera's near plane and the last ends at its far plane, so the boxes hold every point
///        the camera sees, past 'far' too.
[[nodiscard]] auto clusterBounds(const math::Float4x4& inverseProjection, std::uint32_t cluster, float near, float far)
    -> ClusterBounds;

/// @brief Whether a light's sphere ('center', 'radius': its position and range, in view space) touches 'box'.
[[nodiscard]] auto sphereTouchesBox(const math::Float3& center, float radius, const ClusterBounds& box) -> bool;
}
