module aegis.render_passes.scene;
import std;
import aegis.math;
import aegis.rhi;

namespace aegis::render_passes
{
namespace
{
// The view-space point of the camera's frustum at the NDC position (x, y, depth).
auto unproject(const math::Float4x4& inverseProjection, float x, float y, float depth) -> math::Float3
{
    const auto point = inverseProjection * math::Float4{ x, y, depth, 1.0f };
    return math::Float3{ point } / point.w;
}

// The view-space corners of the camera's frustum between 'near' and 'far' meters along its axis (clamped to its near
// and far planes): the near corners, then the far ones.
auto frustumSlice(const math::Float4x4& projection, float near, float far) -> std::array<math::Float3, 8>
{
    const auto inverseProjection = math::inverse(projection);
    std::array<math::Float3, 8> corners;
    std::size_t i = 0;
    for (const auto [x, y] : { std::pair{ -1.0f, -1.0f }, { 1.0f, -1.0f }, { -1.0f, 1.0f }, { 1.0f, 1.0f } })
    {
        // Along each edge from the near plane to the far plane, to the points 'near' and 'far' deep.
        const auto nearPlane = unproject(inverseProjection, x, y, math::nearDepth);
        const auto farPlane = unproject(inverseProjection, x, y, math::farDepth);
        const auto along = [&](float distance) {
            const float t = std::clamp((distance + nearPlane.z) / (nearPlane.z - farPlane.z), 0.0f, 1.0f);
            return nearPlane + (farPlane - nearPlane) * t;
        };
        corners[i] = along(near);
        corners[i + 4] = along(far);
        ++i;
    }
    return corners;
}

// The view matrix of a light's perspective shadow view from 'position' along 'forward' (normalized): up is the world's
// up unless it looks (nearly) along it.
auto lookAlong(const math::Float3& position, const math::Float3& forward) -> math::Float4x4
{
    const auto worldUp = std::abs(math::dot(forward, math::world::up<float>)) > 0.99f ? math::world::forward<float> : math::world::up<float>;
    const auto side = math::normalize(math::cross(forward, worldUp));
    const auto up = math::cross(side, forward);
    return math::Float4x4::fromRows(
        math::Float4{ side, -math::dot(side, position) },
        math::Float4{ up, -math::dot(up, position) },
        math::Float4{ -forward, math::dot(forward, position) },
        math::Float4{ 0.0f, 0.0f, 0.0f, 1.0f });
}

// The near and far planes of a light's perspective shadow view out to 'range'.
auto shadowDepthRange(float range) -> std::pair<float, float>
{
    const float near = std::max(range / 1000.0f, 0.05f);
    return { near, std::max(range, 2.0f * near) };
}

// The indices of the lights in 'lights' with castsShadows, the closest to 'from' first (ties in their order), at most
// 'budget' of them.
template<typename Light>
auto selectShadowed(std::span<const Light> lights, const math::Float3& from, std::uint32_t budget) -> std::vector<std::uint32_t>
{
    std::vector<std::uint32_t> casting;
    for (std::uint32_t i = 0; i < lights.size(); ++i)
    {
        if (lights[i].castsShadows)
            casting.push_back(i);
    }
    const auto distance = [&](std::uint32_t i) {
        const auto offset = lights[i].position - from;
        return math::dot(offset, offset);
    };
    std::ranges::stable_sort(casting, std::less{}, distance);
    if (casting.size() > budget)
        casting.resize(budget);
    return casting;
}
}

auto spotShadowViewName(std::uint32_t index) -> std::string
{
    return std::format("SpotShadow{}", index);
}

auto pointShadowViewName(std::uint32_t light, std::uint32_t face) -> std::string
{
    return std::format("PointShadow{}Face{}", light, face);
}

auto shadowAtlasTile(std::uint32_t index) -> rhi::Rect2D
{
    const auto perRow = shadowAtlasExtent.x / shadowTileExtent.x;
    return {
        .x = (index % perRow) * shadowTileExtent.x,
        .y = (index / perRow) * shadowTileExtent.y,
        .extent = shadowTileExtent,
    };
}

auto shadowAtlasTileIndex(const rhi::Rect2D& tile) -> std::uint32_t
{
    const auto perRow = shadowAtlasExtent.x / shadowTileExtent.x;
    return (tile.y / shadowTileExtent.y) * perRow + tile.x / shadowTileExtent.x;
}

auto spotShadowTile(std::uint32_t index) -> rhi::Rect2D
{
    return shadowAtlasTile(index);
}

auto pointShadowTile(std::uint32_t light, std::uint32_t face) -> rhi::Rect2D
{
    return shadowAtlasTile(maxShadowedSpotLights + light * pointShadowFaces + face);
}

auto pointShadowFaceDirection(std::uint32_t face) -> math::Float3
{
    const float sign = face % 2 == 0 ? 1.0f : -1.0f;
    switch (face / 2)
    {
    case 0:
        return { sign, 0.0f, 0.0f };
    case 1:
        return { 0.0f, sign, 0.0f };
    default:
        return { 0.0f, 0.0f, sign };
    }
}

auto shadowViewName(std::string_view view, std::uint32_t cascade) -> std::string
{
    return std::format("{}Shadow{}", view, cascade);
}

auto directionalShadowMapSize(const std::optional<FrameScene::DirectionalLight>& light) -> ShadowMapSize
{
    if (!light)
        return { .extent = { 1, 1 }, .layers = 1 };
    return { .extent = shadowMapExtent, .layers = std::clamp(light->shadowCascades, 1u, maxShadowCascades) };
}

auto shadowAtlasSize(const FrameScene& scene) -> rhi::Extent2D
{
    const bool used = std::ranges::any_of(scene.views, [](const FrameScene::View& view) { return view.tile && view.camera; });
    return used ? shadowAtlasExtent : rhi::Extent2D{ 1, 1 };
}

auto shadowCascadeSplits(const FrameScene::DirectionalLight& light, const math::Float4x4& projection) -> std::vector<float>
{
    const auto inverseProjection = math::inverse(projection);
    const float nearPlane = std::max(-unproject(inverseProjection, 0.0f, 0.0f, math::nearDepth).z, 1e-4f);
    const float farPlane = -unproject(inverseProjection, 0.0f, 0.0f, math::farDepth).z;
    const float far = std::max(std::min(light.shadowDistance, farPlane), nearPlane * 1.001f);
    const float lambda = std::clamp(light.shadowSplitLambda, 0.0f, 1.0f);
    const auto count = std::clamp(light.shadowCascades, 1u, maxShadowCascades);

    std::vector<float> splits(count);
    for (std::uint32_t i = 1; i < count; ++i)
    {
        const float fraction = static_cast<float>(i) / static_cast<float>(count);
        const float logarithmic = nearPlane * std::pow(far / nearPlane, fraction);
        const float uniform = nearPlane + (far - nearPlane) * fraction;
        splits[i - 1] = lambda * logarithmic + (1.0f - lambda) * uniform;
    }
    splits.back() = far;
    return splits;
}

auto fitDirectionalShadow(const FrameScene::DirectionalLight& light, const FrameScene::Camera& camera, float near, float far,
    rhi::Extent2D extent) -> FrameScene::Camera
{
    // The bounding sphere of the slice in view space, where it depends on the projection alone.
    const auto corners = frustumSlice(camera.projection, near, far);
    math::Float3 center{ 0.0f };
    for (const auto& corner : corners)
        center = center + corner;
    center = center / static_cast<float>(corners.size());
    float radius{ 0.0f };
    for (const auto& corner : corners)
        radius = std::max(radius, math::length(corner - center));
    radius = std::max(radius, 0.01f);
    const auto worldCenter = math::Float3{ math::inverse(camera.view) * math::Float4{ center, 1.0f } };

    // The light's axes: it looks along -direction; up is the world's up unless the light shines (nearly) along it.
    const auto toLight = math::normalize(light.direction);
    const auto forward = -toLight;
    const auto worldUp = std::abs(forward.z) > 0.99f ? math::world::forward<float> : math::world::up<float>;
    const auto side = math::normalize(math::cross(forward, worldUp));
    const auto up = math::cross(side, forward);

    // The sphere's center in the light's axes, snapped down to whole texels across the map. Snapping moves the map up to
    // a texel from the center, so it reaches a texel further than the sphere: halfWidth = radius + texel, with
    // texel = 2 * halfWidth / extent.
    const float texels = static_cast<float>(std::max(extent.x, 3u));
    const float halfWidth = radius * texels / (texels - 2.0f);
    const float texel = 2.0f * halfWidth / texels;
    const auto snap = [&](float value) { return std::floor(value / texel) * texel; };
    const float x = snap(math::dot(side, worldCenter));
    const float y = snap(math::dot(up, worldCenter));
    const float eye = math::dot(toLight, worldCenter) + radius + shadowCasterReach;

    const auto view = math::Float4x4::fromRows(
        math::Float4{ side, -x },
        math::Float4{ up, -y },
        math::Float4{ toLight, -eye },
        math::Float4{ 0.0f, 0.0f, 0.0f, 1.0f });

    // Right-handed, the near plane at the eye and the far plane past the sphere, y flipped for Vulkan as the cameras' projections are.
    const float depth = 2.0f * radius + shadowCasterReach;
    const auto projection = math::orthographic(halfWidth, halfWidth, 0.0f, depth);

    return {
        .view = view,
        .projection = projection,
        .position = side * x + up * y + toLight * eye,
    };
}

auto selectShadowedSpotLights(const FrameScene& scene, const math::Float3& from, std::uint32_t budget) -> std::vector<std::uint32_t>
{
    return selectShadowed(std::span{ scene.spotLights }, from, budget);
}

auto selectShadowedPointLights(const FrameScene& scene, const math::Float3& from, std::uint32_t budget) -> std::vector<std::uint32_t>
{
    return selectShadowed(std::span{ scene.pointLights }, from, budget);
}

auto fitSpotShadow(const FrameScene::SpotLight& light) -> FrameScene::Camera
{
    // Right-handed, the far plane at the range, y flipped for Vulkan as the cameras' projections are.
    const float fov = std::clamp(2.0f * light.outerConeAngle, 0.01f, maxSpotShadowFov);
    const auto [near, far] = shadowDepthRange(light.range);
    return {
        .view = lookAlong(light.position, math::normalize(light.direction)),
        .projection = math::perspective(fov, 1.0f, near, far),
        .position = light.position,
    };
}

auto fitPointShadow(const FrameScene::PointLight& light, std::uint32_t face) -> FrameScene::Camera
{
    // As fitSpotShadow's, with a quarter turn across: the six faces cover all directions.
    const auto [near, far] = shadowDepthRange(light.range);
    return {
        .view = lookAlong(light.position, pointShadowFaceDirection(face)),
        .projection = math::perspective(std::numbers::pi_v<float> / 2.0f, 1.0f, near, far),
        .position = light.position,
    };
}

auto fitShadowViews(FrameScene& scene) -> void
{
    for (const auto& view : scene.views)
    {
        if (view.kind != ViewKind::Main || !view.shadow)
            continue;
        std::vector<float> splits;
        if (scene.directionalLight && view.camera)
            splits = shadowCascadeSplits(*scene.directionalLight, view.camera->projection);
        for (std::uint32_t cascade = 0; cascade < maxShadowCascades; ++cascade)
        {
            std::optional<FrameScene::Camera> camera;
            if (cascade < splits.size())
            {
                const float near = cascade == 0 ? 0.0f : splits[cascade - 1];
                camera = fitDirectionalShadow(*scene.directionalLight, *view.camera, near, splits[cascade]);
            }
            scene.views[*view.shadow + cascade].camera = camera;
        }
    }

    // The spot and point shadow views: all main views share them, as they share the light records. A view's tile says
    // which spot light, or which face of which point light, it serves. A main view without a camera (one that draws
    // another world) has no say.
    const auto mainView = std::ranges::find_if(scene.views, [](const FrameScene::View& view) { return view.kind == ViewKind::Main && view.camera; });
    std::vector<std::uint32_t> spots;
    std::vector<std::uint32_t> points;
    if (mainView != scene.views.end())
    {
        spots = selectShadowedSpotLights(scene, mainView->camera->position);
        points = selectShadowedPointLights(scene, mainView->camera->position);
    }
    for (std::uint32_t index = 0; index < scene.views.size(); ++index)
    {
        auto& view = scene.views[index];
        if (!view.tile)
            continue;
        view.camera.reset();
        const auto tile = shadowAtlasTileIndex(*view.tile);
        if (tile < maxShadowedSpotLights)
        {
            if (tile < spots.size())
            {
                auto& light = scene.spotLights[spots[tile]];
                view.camera = fitSpotShadow(light);
                light.shadowView = index;
            }
            continue;
        }
        const auto slot = (tile - maxShadowedSpotLights) / pointShadowFaces;
        const auto face = (tile - maxShadowedSpotLights) % pointShadowFaces;
        if (slot < points.size())
        {
            auto& light = scene.pointLights[points[slot]];
            view.camera = fitPointShadow(light, face);
            if (face == 0)
                light.shadowView = index;
        }
    }
}
}
