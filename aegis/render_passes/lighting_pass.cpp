module aegis.render_passes;
import std;
import aegis.assets;
import aegis.rhi;
import aegis.math;

namespace aegis::render_passes
{
namespace
{
// Whether the view 'view' shades its point and spot lights by cluster this frame: LightCullingPass fills the clusters
// and detail::packLighting hands them to the shader in exactly these cases, so no cluster is read unwritten.
auto shadesByCluster(const FrameScene& scene, std::uint32_t view, std::uint32_t lightCapacity, bool clusteredLights) -> bool
{
    return clusteredLights && scene.camera(view) && detail::shadedLightCount(scene, lightCapacity) > 0;
}
}

// Light update ---------------------------------------------------------------------------------------

LightUpdatePass::LightUpdatePass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene) :
    m_scene{ scene },
    m_lights{ declarations.addBuffer(names::lights, render_graph::access::hostWrite, { .size = sizeof(LightData) * initialCapacity, .perFrame = true }) }
{
}

auto LightUpdatePass::name() const -> std::string_view
{
    return "Light Update";
}

auto LightUpdatePass::prepare(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error>
{
    const auto& scene = m_scene.current();
    const auto count = static_cast<std::uint32_t>(scene.pointLights.size() + scene.spotLights.size());
    if (auto grown = pool.reserveBuffer(m_lights, count, sizeof(LightData)); !grown)
        return std::unexpected{ std::move(grown.error()) };
    return {};
}

auto LightUpdatePass::execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void
{
    const auto lights = detail::packLights(m_scene.current());
    if (!lights.empty())
        pool.write(m_lights, std::as_bytes(std::span{ lights }));
}

// Lighting -------------------------------------------------------------------------------------------

LightingPass::LightingPass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene, PipelineLibrary& pipelines,
    Settings& settings, std::uint32_t view, std::optional<ShadowMaps> shadow, const AmbientOcclusionPass::Settings* ambientOcclusion) :
    m_scene{ scene },
    m_pipelines{ pipelines },
    m_settings{ settings },
    m_view{ view },
    m_cameraData{ declarations.addReference(names::cameraData, render_graph::access::shaderRead) },
    m_depth{ declarations.addReference(names::depth, render_graph::access::sampledCompute) },
    m_gBuffer{
        declarations.addReference(names::normal, render_graph::access::storageReadCompute),
        declarations.addReference(names::albedo, render_graph::access::storageReadCompute),
        declarations.addReference(names::arm, render_graph::access::storageReadCompute),
        declarations.addReference(names::emissive, render_graph::access::storageReadCompute),
    },
    m_sceneColor{ declarations.addTexture(names::sceneColor, render_graph::access::storageWriteCompute, { .format = rhi::Format::RGBA16_SFLOAT }) },
    m_uniforms{ declarations.addBuffer(names::lightingUniforms, render_graph::access::hostWrite, { .size = sizeof(LightingUniforms), .perFrame = true }) },
    m_lights{ declarations.addReference(names::lights, render_graph::access::shaderRead) },
    m_lightClusters{ declarations.addReference(names::lightClusters, render_graph::access::shaderRead) },
    m_lightIndices{ declarations.addReference(names::lightIndices, render_graph::access::shaderRead) },
    m_ambientOcclusionSettings{ ambientOcclusion }
{
    if (ambientOcclusion)
        m_ambientOcclusion = declarations.addReference(names::ambientOcclusion, render_graph::access::storageReadCompute);
    if (shadow)
    {
        m_shadowView = shadow->view;
        m_shadowMap = declarations.addReference(shadow->map, render_graph::access::sampledCompute);
        if (shadow->atlas)
            m_shadowAtlas = declarations.addReference(*shadow->atlas, render_graph::access::sampledCompute);
    }
}

auto LightingPass::name() const -> std::string_view
{
    return "Lighting";
}

auto LightingPass::createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error>
{
    auto pipeline = m_pipelines.compute(pool.device(), "Lighting", "lighting.slang.spv");
    if (!pipeline)
        return std::unexpected{ pipeline.error() };
    m_pipeline = *pipeline;

    auto brdfLut = m_pipelines.brdfLut(pool.device());
    if (!brdfLut)
        return std::unexpected{ brdfLut.error() };
    m_brdfLut = std::move(*brdfLut);

    auto blackCube = m_pipelines.blackCube(pool.device());
    if (!blackCube)
        return std::unexpected{ blackCube.error() };
    m_blackCube = std::move(*blackCube);

    if (m_shadowView)
    {
        // A fetch compares the point's depth with the four nearest texels and blends the results: bilinear PCF. A point
        // outside the map is lit without a fetch (lighting::directionalShadow).
        auto sampler = m_pipelines.sampler(pool.device(), {
                                                              .name = "ShadowMapSampler",
                                                              .mipmapMode = rhi::SamplerMipmapMode::Nearest,
                                                              .addressMode = rhi::SamplerAddressMode::ClampToEdge,
                                                              .maxAnisotropy = 1.0f,
                                                              .compare = nearerOrEqualDepth,
                                                          });
        if (!sampler)
            return std::unexpected{ sampler.error() };
        m_shadowSampler = *sampler;
    }
    return {};
}

auto LightingPass::execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void
{
    const auto& scene = m_scene.current();
    // The light update pass grew the buffer for this frame's lights.
    const auto lightCapacity = static_cast<std::uint32_t>(pool.bufferSize(m_lights) / sizeof(LightData));
    std::optional<detail::ShadowMapInput> shadow;
    if (m_shadowView)
    {
        shadow = detail::ShadowMapInput{
            .view = *m_shadowView,
            .map = { pool.sampledDescriptor(m_shadowMap), m_shadowSampler },
        };
        if (m_shadowAtlas)
            shadow->atlas = rhi::TextureDescriptor{ pool.sampledDescriptor(*m_shadowAtlas), m_shadowSampler };
    }
    std::optional<detail::LightClusterInput> clusters;
    if (m_settings.clusteredLights)
    {
        const auto extent = pool.extent(m_sceneColor);
        clusters = detail::LightClusterInput{
            .clusters = pool.bufferAddress(m_lightClusters),
            .indices = pool.bufferAddress(m_lightIndices),
            .extent = { static_cast<float>(extent.x), static_cast<float>(extent.y) },
        };
    }
    const auto uniforms = detail::packLighting(scene, m_view, pool.bufferAddress(m_lights), lightCapacity,
        m_settings.ambientOcclusionFactor, m_settings.viewMode, shadow, m_brdfLut->descriptor(), m_blackCube->descriptor(), clusters);
    pool.write(m_uniforms, std::as_bytes(std::span{ &uniforms, 1 }));

    LightingConstants constants{
        .lighting = pool.bufferAddress(m_uniforms),
        .camera = pool.bufferAddress(m_cameraData),
        .sceneColor = pool.storageDescriptor(m_sceneColor),
        .depth = pool.sampledDescriptor(m_depth),
        .gBuffer = {
            pool.storageDescriptor(m_gBuffer[0]),
            pool.storageDescriptor(m_gBuffer[1]),
            pool.storageDescriptor(m_gBuffer[2]),
            pool.storageDescriptor(m_gBuffer[3]),
        },
    };
    if (m_ambientOcclusion && detail::ambientOcclusionRuns(*m_ambientOcclusionSettings, scene, m_view))
    {
        constants.ambientOcclusion = pool.storageDescriptor(*m_ambientOcclusion);
        constants.screenOcclusion = 1;
    }

    const auto& cmd = frameInfo.cmd;
    cmd.bindPipeline(*m_pipeline);
    cmd.pushConstants(constants);
    const auto extent = pool.extent(m_sceneColor);
    cmd.dispatch(groupCount(extent.x, computeGroupSize), groupCount(extent.y, computeGroupSize));
}

auto LightingPass::settings() -> std::optional<render_graph::PassSettings>
{
    return passSettingsOf(m_settings);
}

// Light culling --------------------------------------------------------------------------------------

LightCullingPass::LightCullingPass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene,
    PipelineLibrary& pipelines, const LightingPass::Settings& settings, std::uint32_t view) :
    m_scene{ scene },
    m_pipelines{ pipelines },
    m_settings{ settings },
    m_view{ view },
    m_cameraData{ declarations.addReference(names::cameraData, render_graph::access::shaderRead) },
    m_lights{ declarations.addReference(names::lights, render_graph::access::shaderRead) },
    m_clusters{ declarations.addBuffer(names::lightClusters, render_graph::access::storageWriteCompute, { .size = sizeof(LightClusterData) * lightClusterCount }) },
    m_indices{ declarations.addBuffer(names::lightIndices, render_graph::access::storageWriteCompute,
        { .size = sizeof(std::uint32_t) * lightClusterCount * maxClusterLights }) }
{
}

auto LightCullingPass::name() const -> std::string_view
{
    return "Light Culling";
}

auto LightCullingPass::createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error>
{
    auto pipeline = m_pipelines.compute(pool.device(), "LightCulling", "light_culling.slang.spv");
    if (!pipeline)
        return std::unexpected{ pipeline.error() };
    m_pipeline = *pipeline;
    return {};
}

auto LightCullingPass::execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void
{
    const auto& scene = m_scene.current();
    const auto lightCapacity = static_cast<std::uint32_t>(pool.bufferSize(m_lights) / sizeof(LightData));
    if (!shadesByCluster(scene, m_view, lightCapacity, m_settings.clusteredLights))
        return;

    const auto camera = scene.camera(m_view);
    const auto range = detail::clusterDepthRange(camera->projection);
    const auto& cmd = frameInfo.cmd;
    cmd.bindPipeline(*m_pipeline);
    cmd.pushConstants(LightCullingConstants{
        .inverseProjection = math::inverse(camera->projection),
        .camera = pool.bufferAddress(m_cameraData),
        .lights = pool.bufferAddress(m_lights),
        .clusters = pool.bufferAddress(m_clusters),
        .indices = pool.bufferAddress(m_indices),
        .lightCount = detail::shadedLightCount(scene, lightCapacity),
        .near = range.x,
        .far = range.y,
    });
    cmd.dispatch(groupCount(lightClusterCount, lightCullingGroupSize));
}

namespace detail
{
auto packLight(const FrameScene::PointLight& light) -> LightData
{
    return {
        .position = light.position,
        .range = light.range,
        .color = light.color,
        .intensity = light.intensity,
        .direction = math::Float3{ 0.0f },
        .coneScale = 0.0f,
        .coneOffset = 1.0f,
    };
}

auto packLight(const FrameScene::SpotLight& light) -> LightData
{
    // glTF's KHR_lights_punctual: the cone's falloff is linear in the cosine between the inner and the outer cone.
    const float cosOuter = std::cos(light.outerConeAngle);
    const float cosInner = std::max(std::cos(light.innerConeAngle), cosOuter);
    const float coneScale = 1.0f / std::max(cosInner - cosOuter, 1e-3f);
    return {
        .position = light.position,
        .range = light.range,
        .color = light.color,
        .intensity = light.intensity,
        .direction = light.direction,
        .coneScale = coneScale,
        .coneOffset = -cosOuter * coneScale,
    };
}

namespace
{
// The tile 'tile' of "ShadowAtlas" in uv: offset xy, size zw.
auto atlasRegion(const rhi::Rect2D& tile) -> math::Float4
{
    const auto atlas = math::Float2{ static_cast<float>(shadowAtlasExtent.x), static_cast<float>(shadowAtlasExtent.y) };
    return math::Float4{ static_cast<float>(tile.x) / atlas.x, static_cast<float>(tile.y) / atlas.y,
        static_cast<float>(tile.extent.x) / atlas.x, static_cast<float>(tile.extent.y) / atlas.y };
}

// Meters a texel of a perspective shadow view's tile spans one meter along its axis: its projection spans
// 2 / projection[0, 0] meters across the tile there.
auto perspectiveTexelSize(const FrameScene::Camera& camera, const rhi::Rect2D& tile) -> float
{
    return 2.0f / (std::abs(camera.projection[0, 0]) * static_cast<float>(std::max(tile.extent.x, 1u)));
}

// The scene's point lights with point shadows this frame, in the scene's order, with their entries of
// LightingUniforms::pointShadows: as many as fit, in the same order for the records (packLights) and the entries
// (packLighting).
auto pointShadows(const FrameScene& scene) -> std::vector<std::pair<std::uint32_t, PointShadowData>>
{
    std::vector<std::pair<std::uint32_t, PointShadowData>> shadows;
    for (std::uint32_t i = 0; i < scene.pointLights.size() && shadows.size() < maxShadowedPointLights; ++i)
    {
        if (auto shadow = packPointShadow(scene, scene.pointLights[i]))
            shadows.emplace_back(i, *shadow);
    }
    return shadows;
}
}

auto packSpotShadow(LightData& data, const FrameScene::SpotLight& light, const FrameScene::Camera& camera, rhi::Rect2D tile) -> void
{
    data.shadowViewProjection = camera.projection * camera.view;
    data.shadowRegion = atlasRegion(tile);
    data.shadowBias = light.shadowBias;
    data.shadowTexelSize = perspectiveTexelSize(camera, tile);
}

auto packPointShadow(const FrameScene& scene, const FrameScene::PointLight& light) -> std::optional<PointShadowData>
{
    if (!light.shadowView || *light.shadowView + pointShadowFaces > scene.views.size())
        return std::nullopt;
    PointShadowData shadow{ .bias = light.shadowBias };
    for (std::uint32_t face = 0; face < pointShadowFaces; ++face)
    {
        const auto& view = scene.views[*light.shadowView + face];
        if (!view.camera || !view.tile)
            return std::nullopt;
        shadow.faceViewProjections[face] = view.camera->projection * view.camera->view;
        shadow.faceRegions[face] = atlasRegion(*view.tile);
        shadow.texelSize = perspectiveTexelSize(*view.camera, *view.tile);
    }
    return shadow;
}

auto packLights(const FrameScene& scene) -> std::vector<LightData>
{
    std::vector<LightData> lights;
    lights.reserve(scene.pointLights.size() + scene.spotLights.size());
    for (const auto& light : scene.pointLights)
        lights.push_back(packLight(light));
    const auto shadows = pointShadows(scene);
    for (std::uint32_t entry = 0; entry < shadows.size(); ++entry)
        lights[shadows[entry].first].pointShadow = entry;
    for (const auto& light : scene.spotLights)
    {
        auto& data = lights.emplace_back(packLight(light));
        if (!light.shadowView || *light.shadowView >= scene.views.size())
            continue;
        const auto& view = scene.views[*light.shadowView];
        if (view.camera && view.tile)
            packSpotShadow(data, light, *view.camera, *view.tile);
    }
    return lights;
}

auto packLighting(const FrameScene& scene, std::uint32_t view, rhi::DeviceAddress lights, std::uint32_t lightCapacity,
    float ambientOcclusionFactor, LightingViewMode viewMode, std::optional<ShadowMapInput> shadow,
    rhi::TextureDescriptor brdfLut, rhi::TextureDescriptor blackCube, std::optional<LightClusterInput> clusters) -> LightingUniforms
{
    const auto pointCount = std::min(static_cast<std::uint32_t>(scene.pointLights.size()), lightCapacity);
    const auto spotCount = std::min(static_cast<std::uint32_t>(scene.spotLights.size()), lightCapacity - pointCount);
    LightingUniforms uniforms{
        .lights = lights,
        .pointLightCount = pointCount,
        .spotLightCount = spotCount,
        .ambientOcclusionFactor = ambientOcclusionFactor,
        .viewMode = viewMode,
        .irradiance = scene.environment.irradiance.value_or(blackCube),
        .prefiltered = scene.environment.prefiltered.value_or(blackCube),
        .brdfLut = brdfLut,
    };
    if (const auto camera = scene.camera(view))
    {
        // The cascades split along the camera's axis, and the clusters slice along it.
        uniforms.cameraPosition = math::Float4{ camera->position, 1.0f };
        uniforms.cameraForward = math::Float4{ -math::Float3{ camera->view.row(2) }, 0.0f };
        if (shadesByCluster(scene, view, lightCapacity, clusters.has_value()))
        {
            const auto range = clusterDepthRange(camera->projection);
            uniforms.lightClusters = clusters->clusters;
            uniforms.lightIndices = clusters->indices;
            uniforms.clusterExtent = clusters->extent;
            uniforms.clusterNear = range.x;
            uniforms.clusterFar = range.y;
        }
    }
    if (const auto& light = scene.ambientLight)
        uniforms.ambientColor = math::Float4{ light->color, light->intensity };
    if (const auto& light = scene.directionalLight)
    {
        uniforms.directionalColor = math::Float4{ light->color, light->intensity };
        uniforms.directionalDirection = math::Float4{ light->direction, 0.0f };
        const auto camera = scene.camera(view);
        if (shadow && camera)
        {
            // The shadow views hold the cascades' fitted cameras.
            uniforms.shadowBias = light->shadowBias;
            uniforms.shadowCascadeBlend = shadowCascadeBlend;
            const auto splits = shadowCascadeSplits(*light, camera->projection);
            for (std::uint32_t cascade = 0; cascade < splits.size(); ++cascade)
            {
                const auto shadowCamera = scene.camera(shadow->view + cascade);
                if (!shadowCamera)
                    break;
                // The orthographic projection spans 2 / projection[0, 0] meters across the map.
                const auto extent = scene.views[shadow->view + cascade].extent.value_or(shadowMapExtent);
                uniforms.shadowCascades[cascade] = {
                    .viewProjection = shadowCamera->projection * shadowCamera->view,
                    .texelSize = 2.0f / (std::abs(shadowCamera->projection[0, 0]) * static_cast<float>(std::max(extent.x, 1u))),
                    .splitFar = splits[cascade],
                };
                uniforms.shadowCascadeCount = cascade + 1;
            }
            uniforms.directionalShadowMap = shadow->map;
        }
    }
    if (const auto camera = scene.camera(view); scene.fog && camera)
    {
        const auto& fog = *scene.fog;
        uniforms.fogColor = fog.color;
        uniforms.fogDensity = fog.density;
        uniforms.fogHeight = fog.height;
        uniforms.fogHeightFalloff = fog.heightFalloff;
        uniforms.fogStartDistance = fog.startDistance;
        uniforms.fogMaxOpacity = fog.maxOpacity;
        uniforms.fogSunColor = fog.sunColor;
        uniforms.fogSunIntensity = scene.directionalLight ? fog.sunIntensity : 0.0f;
        uniforms.fogSunExponent = fog.sunExponent;
        uniforms.fogSkyDistance = viewFarDistance(camera->projection);
        uniforms.fogEnabled = 1;
    }
    if (shadow && shadow->atlas)
    {
        uniforms.shadowAtlas = *shadow->atlas;
        uniforms.atlasShadows = 1;
        const auto shadows = pointShadows(scene);
        for (std::uint32_t entry = 0; entry < shadows.size(); ++entry)
            uniforms.pointShadows[entry] = shadows[entry].second;
    }
    return uniforms;
}

auto shadedLightCount(const FrameScene& scene, std::uint32_t lightCapacity) -> std::uint32_t
{
    return std::min(static_cast<std::uint32_t>(scene.pointLights.size() + scene.spotLights.size()), lightCapacity);
}

namespace
{
// The view-space point of the camera's frustum at the NDC position (x, y, depth).
auto unproject(const math::Float4x4& inverseProjection, float x, float y, float depth) -> math::Float3
{
    const auto point = inverseProjection * math::Float4{ x, y, depth, 1.0f };
    return math::Float3{ point } / point.w;
}

// Meters along the camera's axis where the depth slice 'slice' starts (lightClusterSlices: where the last one ends).
auto sliceStart(std::uint32_t slice, float near, float far) -> float
{
    return near * std::pow(far / near, static_cast<float>(slice) / static_cast<float>(lightClusterSlices));
}

// The tile or slice 'value' falls into, of 'count' (value counted in them): the first before them, the last past them.
auto bucket(float value, std::uint32_t count) -> std::uint32_t
{
    return static_cast<std::uint32_t>(std::clamp(value, 0.0f, static_cast<float>(count - 1)));
}
}

auto clusterDepthRange(const math::Float4x4& projection) -> math::Float2
{
    const auto inverseProjection = math::inverse(projection);
    const float near = std::max(-unproject(inverseProjection, 0.0f, 0.0f, math::nearDepth).z, 1e-4f);
    const float far = std::max(std::min(viewFarDistance(projection), lightClusterFar), near * 1.001f);
    return { near, far };
}

auto viewFarDistance(const math::Float4x4& projection) -> float
{
    const float farPlane = -unproject(math::inverse(projection), 0.0f, 0.0f, math::farDepth).z;
    // A projection without a far plane puts it at infinity (or past it, a NaN); the fog needs a distance it can integrate
    return std::isfinite(farPlane) ? std::clamp(farPlane, 0.0f, maxViewFarDistance) : maxViewFarDistance;
}

auto clusterSlice(float viewDepth, float near, float far) -> std::uint32_t
{
    // Not '<=': a NaN depth takes the first slice too.
    if (!(viewDepth > near))
        return 0;
    const float fraction = std::log(viewDepth / near) / std::log(far / near);
    return bucket(fraction * static_cast<float>(lightClusterSlices), lightClusterSlices);
}

auto clusterIndex(const math::Float2& pixel, const math::Float2& extent, float viewDepth, float near, float far) -> std::uint32_t
{
    const auto x = bucket(pixel.x * static_cast<float>(lightClusterTilesX) / extent.x, lightClusterTilesX);
    const auto y = bucket(pixel.y * static_cast<float>(lightClusterTilesY) / extent.y, lightClusterTilesY);
    return x + y * lightClusterTilesX + clusterSlice(viewDepth, near, far) * lightClusterTilesX * lightClusterTilesY;
}

auto clusterBounds(const math::Float4x4& inverseProjection, std::uint32_t cluster, float near, float far) -> ClusterBounds
{
    const auto x = cluster % lightClusterTilesX;
    const auto y = cluster / lightClusterTilesX % lightClusterTilesY;
    const auto slice = cluster / (lightClusterTilesX * lightClusterTilesY);
    const float sliceNear = sliceStart(slice, near, far);
    const float sliceFar = sliceStart(slice + 1, near, far);

    // The tile's corners in normalized device coordinates, which run from -1 to 1 across the view, y down like pixels.
    const auto ndc = [](std::uint32_t tile, std::uint32_t tiles) { return -1.0f + 2.0f * static_cast<float>(tile) / static_cast<float>(tiles); };
    ClusterBounds bounds{ .min = math::Float3{ std::numeric_limits<float>::max() }, .max = math::Float3{ std::numeric_limits<float>::lowest() } };
    for (const float cornerX : { ndc(x, lightClusterTilesX), ndc(x + 1, lightClusterTilesX) })
    {
        for (const float cornerY : { ndc(y, lightClusterTilesY), ndc(y + 1, lightClusterTilesY) })
        {
            // Along the edge through the corner from the near plane to the far plane.
            const auto nearPlane = unproject(inverseProjection, cornerX, cornerY, math::nearDepth);
            const auto farPlane = unproject(inverseProjection, cornerX, cornerY, math::farDepth);
            const auto along = [&](float distance) {
                return std::clamp((distance + nearPlane.z) / (nearPlane.z - farPlane.z), 0.0f, 1.0f);
            };
            const float from = slice == 0 ? 0.0f : along(sliceNear);
            const float to = slice + 1 == lightClusterSlices ? 1.0f : along(sliceFar);
            for (const float t : { from, to })
            {
                const auto point = nearPlane + (farPlane - nearPlane) * t;
                bounds.min = math::min(bounds.min, point);
                bounds.max = math::max(bounds.max, point);
            }
        }
    }
    return bounds;
}

auto sphereTouchesBox(const math::Float3& center, float radius, const ClusterBounds& box) -> bool
{
    const auto offset = center - math::clamp(center, box.min, box.max);
    return math::dot(offset, offset) <= radius * radius;
}
}
}
