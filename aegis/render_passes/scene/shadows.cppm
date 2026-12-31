export module aegis.render_passes.scene:shadows;
import std;
import :frame_scene;
import aegis.math;
import aegis.rhi;

// The directional light's shadow: each main view samples shadow views of its own, one per cascade, fitted to its camera,
// which draw into the layers of one array texture of the view ("<view>/DirectionalShadowMap").
// The spot and point lights' shadows: the frame's closest shadow-casting spot lights each get a shadow view, and its
// closest shadow-casting point lights six, one per cube face, all shared by all main views and drawn into tiles of one
// atlas texture ("ShadowAtlas").

export namespace aegis::render_passes
{
/// @brief The extent of a directional light's shadow view, and so of each layer of "DirectionalShadowMap".
inline constexpr rhi::Extent2D shadowMapExtent{ 2048, 2048 };
/// @brief How far beyond the shadow's fitted sphere a directional light's shadow view reaches towards the light, in
///        meters: casters outside the camera's slice, such as a roof above it, still cast into the slice.
inline constexpr float shadowCasterReach{ 200.0f };
/// @brief The shadow views (cascades) each main view has, whatever the light's cascade count: the ones past it have
///        no camera and no layer of "DirectionalShadowMap", and their passes draw nothing.
inline constexpr std::uint32_t maxShadowCascades{ 4 };
/// @brief The fraction at the far end of each cascade's slice over which the lighting blends it into the next one
///        (the last into no shadow).
inline constexpr float shadowCascadeBlend{ 0.1f };

/// @brief The spot lights that cast shadows in one frame, at most: there is a spot shadow view for each, whether a light
///        uses it or not (the unused ones have no camera, and their passes draw nothing).
inline constexpr std::uint32_t maxShadowedSpotLights{ 4 };
/// @brief The point lights that cast shadows in one frame, at most: there are pointShadowFaces point shadow views for
///        each, whether a light uses them or not (the unused ones have no camera, and their passes draw nothing).
inline constexpr std::uint32_t maxShadowedPointLights{ 2 };
/// @brief The shadow views of a point light, one per cube face: +x, -x, +y, -y, +z, -z (pointShadowFaceDirection).
inline constexpr std::uint32_t pointShadowFaces{ 6 };
/// @brief The extent of a spot or point shadow view, and so of its tile of the atlas.
inline constexpr rhi::Extent2D shadowTileExtent{ 1024, 1024 };
/// @brief The extent of "ShadowAtlas", the depth texture all spot and point shadow views draw into, a tile each: the
///        spot shadow views' first, then each point light's six (shadowAtlasTile).
inline constexpr rhi::Extent2D shadowAtlasExtent{ 4096, 4096 };
static_assert((shadowAtlasExtent.x / shadowTileExtent.x) * (shadowAtlasExtent.y / shadowTileExtent.y) >= maxShadowedSpotLights + maxShadowedPointLights * pointShadowFaces,
    "The shadow atlas must hold a tile per spot shadow view and per point shadow view");
/// @brief The widest field of view a spot shadow view has, in radians: a wider cone is shadowed only within it.
inline constexpr float maxSpotShadowFov{ 160.0f * std::numbers::pi_v<float> / 180.0f };

/// @brief The name of the shadow view of cascade 'cascade' of the main view 'view' (and its frame graph scope):
///        "<view>Shadow<cascade>".
[[nodiscard]] auto shadowViewName(std::string_view view, std::uint32_t cascade) -> std::string;

/// @brief The name of the spot shadow view 'index' (and its frame graph scope): "SpotShadow<index>".
[[nodiscard]] auto spotShadowViewName(std::uint32_t index) -> std::string;

/// @brief The name of the shadow view of face 'face' of the point light 'light' (and its frame graph scope):
///        "PointShadow<light>Face<face>".
[[nodiscard]] auto pointShadowViewName(std::uint32_t light, std::uint32_t face) -> std::string;

/// @brief The tile 'index' of "ShadowAtlas", in texels: row by row.
[[nodiscard]] auto shadowAtlasTile(std::uint32_t index) -> rhi::Rect2D;

/// @brief The index of the tile of "ShadowAtlas" at 'tile' (shadowAtlasTile's inverse).
[[nodiscard]] auto shadowAtlasTileIndex(const rhi::Rect2D& tile) -> std::uint32_t;

/// @brief The tile of "ShadowAtlas" the spot shadow view 'index' draws into: tile 'index'.
[[nodiscard]] auto spotShadowTile(std::uint32_t index) -> rhi::Rect2D;

/// @brief The tile of "ShadowAtlas" the shadow view of face 'face' of the point light 'light' draws into: after the
///        spot shadow views' tiles, pointShadowFaces per light.
[[nodiscard]] auto pointShadowTile(std::uint32_t light, std::uint32_t face) -> rhi::Rect2D;

/// @brief The world-space direction a point light's shadow view of face 'face' looks along: +x, -x, +y, -y, +z, -z.
[[nodiscard]] auto pointShadowFaceDirection(std::uint32_t face) -> math::Float3;

/// @brief The distances along the camera's axis where each of the light's cascades ends (light.shadowCascades of them,
///        clamped to 1..maxShadowCascades), for a camera with 'projection': from its near plane to light.shadowDistance
///        (as far as its far plane), a mix of logarithmic and uniform splits by light.shadowSplitLambda (1: logarithmic,
///        each cascade the same factor longer than the one before; 0: uniform, all equally long). The last one is the
///        shadow distance.
[[nodiscard]] auto shadowCascadeSplits(const FrameScene::DirectionalLight& light, const math::Float4x4& projection)
    -> std::vector<float>;

/// @brief The size of a main view's "DirectionalShadowMap": its extent and layers.
struct ShadowMapSize
{
    rhi::Extent2D extent{ 1, 1 };
    std::uint32_t layers{ 1 };

    auto operator==(const ShadowMapSize&) const -> bool = default;
};

/// @brief The size of each main view's "DirectionalShadowMap" for the directional light 'light': shadowMapExtent with
///        a layer per cascade of the light (light->shadowCascades, clamped as shadowCascadeSplits clamps it), or one
///        1x1 layer without a light. The cascades past the light's count have no layer, so they cost no memory.
[[nodiscard]] auto directionalShadowMapSize(const std::optional<FrameScene::DirectionalLight>& light) -> ShadowMapSize;

/// @brief The extent "ShadowAtlas" needs for 'scene', whose shadow views fitShadowViews gave their cameras:
///        shadowAtlasExtent when any spot or point shadow view has a camera, else 1x1. The tiles keep their places
///        (shadowAtlasTile), so it is all or nothing; without a camera the shadow views' passes draw nothing, and so
///        no tile is used.
[[nodiscard]] auto shadowAtlasSize(const FrameScene& scene) -> rhi::Extent2D;

/// @brief The camera of a directional light's shadow view for the slice of 'camera' between 'near' and 'far' meters
///        along its axis (a cascade's, shadowCascadeSplits), with a shadow map of 'extent': an orthographic projection
///        looking along the light that covers the bounding sphere of that slice of the camera's frustum, and reaches
///        shadowCasterReach further towards the light. The sphere follows only the camera's projection, so turning the
///        camera keeps its size, and its center moves in whole texels of the shadow map: the shadow's edges don't
///        shimmer as the camera turns or moves.
[[nodiscard]] auto fitDirectionalShadow(const FrameScene::DirectionalLight& light, const FrameScene::Camera& camera,
    float near, float far, rhi::Extent2D extent = shadowMapExtent) -> FrameScene::Camera;

/// @brief The indices in scene.spotLights of the spot lights that cast shadows this frame: those with castsShadows, the
///        closest to 'from' first (ties in the scene's order), at most 'budget' of them.
[[nodiscard]] auto selectShadowedSpotLights(const FrameScene& scene, const math::Float3& from,
    std::uint32_t budget = maxShadowedSpotLights) -> std::vector<std::uint32_t>;

/// @brief The camera of a spot light's shadow view, for a square tile: a perspective projection from the light along
///        its direction, covering its outer cone (at most maxSpotShadowFov), from max(range / 1000, 5 cm) to its range.
[[nodiscard]] auto fitSpotShadow(const FrameScene::SpotLight& light) -> FrameScene::Camera;

/// @brief The indices in scene.pointLights of the point lights that cast shadows this frame: those with castsShadows,
///        the closest to 'from' first (ties in the scene's order), at most 'budget' of them.
[[nodiscard]] auto selectShadowedPointLights(const FrameScene& scene, const math::Float3& from,
    std::uint32_t budget = maxShadowedPointLights) -> std::vector<std::uint32_t>;

/// @brief The camera of a point light's shadow view of face 'face', for a square tile: a 90 degree perspective
///        projection from the light along pointShadowFaceDirection(face), from max(range / 1000, 5 cm) to its range.
///        The six faces' frusta meet at their edges, so each point within range lies in the face of its major axis.
[[nodiscard]] auto fitPointShadow(const FrameScene::PointLight& light, std::uint32_t face) -> FrameScene::Camera;

/// @brief Gives the shadow views of 'scene' this frame's cameras. A main view's cascades (FrameScene::View::shadow) get
///        the directional light's, fitted to their slices of the main view's camera (shadowCascadeSplits,
///        fitDirectionalShadow); none without either or past the light's cascade count, and their passes then draw
///        nothing. The spot shadow views (FrameScene::View::tile), which all main views share, go in their order to the
///        spot lights selectShadowedSpotLights picks by distance to the camera of the first main view that has one, with fitSpotShadow's
///        camera, and each picked light points at its view (FrameScene::SpotLight::shadowView); the others get none. The point
///        shadow views go likewise to the point lights selectShadowedPointLights picks, six to a light (fitPointShadow's
///        cameras), and each picked light points at its first (FrameScene::PointLight::shadowView). Which light a view
///        serves follows its tile (shadowAtlasTileIndex).
auto fitShadowViews(FrameScene& scene) -> void;
}
