module lighting;

import modules.bindless;
import modules.constants;
import modules.depth;
import modules.pbr;
import modules.surface;

// The shading of a surface point by a view's lights: the ambient light (the sky's image-based lighting), the
// directional light, shadowed by its cascades' shadow maps, and the point and spot lights, the shadowed ones through
// their tiles of the shadow atlas: one per spot light, six per point light. The point and spot lights come from the point's light cluster, which
// the light culling pass (light_culling.slang) fills. The lighting pass (lighting.slang) shades its G-buffer pixels
// with it; a pass that lights surfaces itself calls lighting::shade too, so every pass shades alike.

namespace lighting
{
    public struct AmbientLight
    {
        public float4 color; // rgb, intensity
    }

    public struct DirectionalLight
    {
        public float4 direction;
        public float4 color; // rgb, intensity
    }

    /// render_passes::LightData: a point or spot light; a point light's cone lets everything through. A shadowed spot
    /// light carries its shadow view's matrix and its tile of the shadow atlas, a shadowed point light the index of its
    /// PointShadow.
    public struct Light
    {
        public float3 position;
        public float range;
        public float3 color;
        public float intensity;
        public float3 direction; // Where a spot light's cone points
        public float coneScale;
        public float coneOffset;
        public float shadowBias;            // Texels of its tile a shaded point moves along its normal
        public float shadowTexelSize;       // Meters a texel of its tile spans per meter along its axis
        public float4 shadowRegion;         // Its tile in the atlas's uv: offset xy, size zw; zero: unshadowed
        public float4x4 shadowViewProjection;
        public uint pointShadow; // A point light's entry of Lighting::pointShadows; NO_POINT_SHADOW: unshadowed
    }

    /// render_passes::noPointShadow
    public static const uint NO_POINT_SHADOW = 0xffffffff;
    /// render_passes::maxShadowedPointLights
    public static const uint MAX_SHADOWED_POINT_LIGHTS = 2;
    /// render_passes::pointShadowFaces
    public static const uint POINT_SHADOW_FACES = 6;

    /// render_passes::PointShadowData: a point light's shadow, the depth of its six shadow views
    /// (render_passes::fitPointShadow), one per cube face (+x, -x, +y, -y, +z, -z), in their tiles of the shadow atlas.
    public struct PointShadow
    {
        public float4x4 faceViewProjections[POINT_SHADOW_FACES];
        public float4 faceRegions[POINT_SHADOW_FACES]; // Each face's tile in the atlas's uv: offset xy, size zw
        public float bias;                             // Texels of its tiles a shaded point moves along its normal
        public float texelSize;                        // Meters a texel of a tile spans per meter along its face's axis
    }

    /// render_passes::ShadowCascadeData: one cascade of the directional light's shadow, the depth of one of its shadow
    /// views (render_passes::fitDirectionalShadow) in the cascade's layer of the shadow map.
    public struct ShadowCascade
    {
        public float4x4 viewProjection;
        public float texelSize; // Meters a texel spans
        public float splitFar;  // Meters along the camera's axis where the cascade ends
    }

    /// render_passes::maxShadowCascades
    public static const uint MAX_SHADOW_CASCADES = 4;

    // A view's light clusters: its frustum split into screen tiles and exponential depth slices
    // (render_passes::lightClusterTilesX and the others next to it). A cluster's index counts tiles across, then down,
    // then slices.
    public static const uint CLUSTER_TILES_X = 16;
    public static const uint CLUSTER_TILES_Y = 9;
    public static const uint CLUSTER_SLICES = 24;
    public static const uint CLUSTER_COUNT = CLUSTER_TILES_X * CLUSTER_TILES_Y * CLUSTER_SLICES;
    public static const uint MAX_CLUSTER_LIGHTS = 256;

    /// render_passes::LightClusterData: a cluster's lights, 'count' indices into the light buffer from 'offset' in the
    /// light index buffer.
    public struct LightCluster
    {
        public uint offset;
        public uint count;
    }

    /// render_passes::detail::ClusterBounds: a box in the camera's view space.
    public struct ClusterBounds
    {
        public float3 min;
        public float3 max;
    }

    /// The directional light's shadow: its cascades, each covering the camera's axis up to its splitFar.
    public struct DirectionalShadow
    {
        public float4 cameraForward; // The axis the cascades split along
        public ShadowCascade cascades[MAX_SHADOW_CASCADES];
        public float bias;           // Texels of its cascade a shaded point moves along its normal
        public float blend;          // The fraction at the far end of each cascade blended into the next
        public uint cascadeCount;    // 0: the directional light is unshadowed
        public bindless::TextureDescriptor map; // An array, a layer per cascade, with a comparison sampler
    }

    /// Where a point falls among the cascades: the first that covers it, and how far it is blended into the next
    /// one (0 to 1; the last cascade blends into no shadow). Past the last, cascade is the cascade count.
    public struct CascadeSelection
    {
        public uint cascade;
        public float blend;
    }

    /// The maps render_passes::Ibl bakes from the sky, which the ambient light reflects.
    public struct Environment
    {
        public bindless::TextureDescriptor irradiance;  // Cube
        public bindless::TextureDescriptor prefiltered; // Cube
        public bindless::TextureDescriptor brdfLut;
    }

    /// The view's height fog (render_passes::LightingUniforms' fog members), which fog::apply (modules/fog.slang) applies.
    public struct Fog
    {
        public float3 color;
        public float density;       // Per meter, at 'height'
        public float height;        // World Z, meters
        public float heightFalloff; // Per meter above 'height'
        public float startDistance; // Meters from the camera with no fog
        public float maxOpacity;
        public float3 sunColor;
        public float sunIntensity; // 0 without a directional light
        public float sunExponent;
        public float skyDistance;  // Meters from the camera the sky is fogged at: the view's far plane
        public uint enabled;       // 0: no fog
    }

    /// render_passes::LightingUniforms: a view's lights, one block per view and frame in flight.
    public struct Lighting
    {
        public float4 cameraPosition;
        public AmbientLight ambient;
        public DirectionalLight directional;
        uint64_t lightAddress; // Light*: the point lights, then the spot lights
        public uint pointLightCount;
        public uint spotLightCount;
        public float ambientOcclusionFactor;
        public int viewMode; // The lighting pass's debug view (render_passes::LightingViewMode); 0: the scene color
        public DirectionalShadow shadow;
        public bindless::TextureDescriptor shadowAtlas; // With a comparison sampler
        public uint atlasShadows;                       // 0: the spot and point lights are unshadowed
        public PointShadow pointShadows[MAX_SHADOWED_POINT_LIGHTS];
        public Environment environment;
        uint64_t clusterAddress;    // LightCluster[CLUSTER_COUNT]; 0: shade loops over every light
        uint64_t lightIndexAddress; // uint[CLUSTER_COUNT * MAX_CLUSTER_LIGHTS]: indices into lights
        public float2 clusterExtent; // The view's size in pixels, which its tiles divide
        public float clusterNear;    // Meters along the camera's axis where the first slice starts
        public float clusterFar;     // Meters along the camera's axis the slices are spread to
        public Fog fog;

        public property Light* lights
        {
            get { return (Light*)lightAddress; }
        }

        public property bool clustered
        {
            get { return clusterAddress != 0; }
        }

        public property LightCluster* clusters
        {
            get { return (LightCluster*)clusterAddress; }
        }

        public property uint* lightIndices
        {
            get { return (uint*)lightIndexAddress; }
        }
    }

    /// A surface point to shade, in world space.
    public struct SurfacePoint
    {
        public float3 position;
        public float3 normal; // Need not be normalized
        public float3 albedo;
        public float ambientOcclusion; // The material's; shade fades it by Lighting::ambientOcclusionFactor
        public float roughness;
        public float metallic;
        public float3 emissive;
        public ShadingModel shadingModel;
    }

    static const float EMISSIVE_INTENSITY = 2.0;
    /// The last mip of the prefiltered map, the roughest reflection (render_passes::maxReflectionLod).
    static const float MAX_REFLECTION_LOD = 4.0;

    /// The material's ambient occlusion faded by the view's AO factor: 0 turns it off, 1 (default) applies it fully.
    public func ambientOcclusion(Lighting* lighting, float materialOcclusion) -> float
    {
        return lerp(1.0, materialOcclusion, lighting->ambientOcclusionFactor);
    }

    func ambientLight(Lighting* lighting, float3 N, float3 V, float3 albedo, float ao,
                      float roughness, float metallic, float3 F0) -> float3
    {
        let environment = lighting->environment;
        float3 R = reflect(-V, N);
        float NdotV = max(dot(N, V), 0.0);

        float3 F = PBR::specularReflection(NdotV, F0, roughness);
        float3 kS = F;
        float3 kD = (1.0 - kS) * (1.0 - metallic);

        float3 diffuse = albedo * environment.irradiance.sampleCubeLevel(N, 0).rgb;

        float3 prefilter = environment.prefiltered.sampleCubeLevel(R, roughness * MAX_REFLECTION_LOD).rgb;
        float2 brdf = environment.brdfLut.sampleLevel(float2(NdotV, roughness), 0).rg;
        float3 specular = prefilter * (kS * brdf.x + brdf.y);

        float3 ambient = (kD * diffuse + specular) * ao;
        return ambient * lighting->ambient.color.rgb * lighting->ambient.color.w;
    }

    /// The cascade of the directional light's shadow that covers 'position', by its distance along the camera's axis.
    public func shadowCascade(Lighting* lighting, float3 position) -> CascadeSelection
    {
        let count = lighting->shadow.cascadeCount;
        float distance = dot(position - lighting->cameraPosition.xyz, lighting->shadow.cameraForward.xyz);
        CascadeSelection selection;
        selection.cascade = 0;
        selection.blend = 0.0;
        while (selection.cascade < count && distance > lighting->shadow.cascades[selection.cascade].splitFar)
            selection.cascade++;
        if (selection.cascade == count)
            return selection;

        float near = selection.cascade == 0 ? 0.0 : lighting->shadow.cascades[selection.cascade - 1].splitFar;
        float far = lighting->shadow.cascades[selection.cascade].splitFar;
        float band = max((far - near) * lighting->shadow.blend, constants::EPSILON);
        selection.blend = saturate((distance - (far - band)) / band);
        return selection;
    }

    /// How much of the directional light reaches 'position' through one cascade's map: 3x3 comparison taps, each a
    /// bilinear blend of four texels (PCF). The point moves along its normal by the light's bias in the cascade's
    /// texels, more the more it faces away from the light, so a surface doesn't shadow itself (acne). Outside the map,
    /// it is lit.
    func cascadeShadow(Lighting* lighting, uint index, float3 position, float3 N) -> float
    {
        let cascade = lighting->shadow.cascades[index];
        float3 L = normalize(lighting->directional.direction.xyz);
        float NdotL = saturate(dot(N, L));
        float offset = lighting->shadow.bias * cascade.texelSize * (1.0 + 2.0 * (1.0 - NdotL));
        float4 clip = mul(cascade.viewProjection, float4(position + N * offset, 1.0));
        float3 ndc = clip.xyz / clip.w;
        float2 uv = ndc.xy * 0.5 + 0.5;
        if (any(uv < 0.0) || any(uv > 1.0) || depth::isPastFarPlane(ndc.z))
            return 1.0;

        let map = bindless::texture2DArray(lighting->shadow.map.image);
        let comparison = bindless::comparisonSampler(lighting->shadow.map.sampler);
        uint3 size;
        map.GetDimensions(size.x, size.y, size.z);
        float2 texel = 1.0 / float2(size.xy);
        float lit = 0.0;
        for (int y = -1; y <= 1; y++)
        {
            for (int x = -1; x <= 1; x++)
                lit += map.SampleCmpLevelZero(comparison, float3(uv + float2(x, y) * texel, float(index)), ndc.z);
        }
        return lit / 9.0;
    }

    /// How much of the directional light reaches 'position' (1: all, 0: none), from the cascade that covers it,
    /// blended into the next one near its far end. Past the last cascade, it is lit.
    public func directionalShadow(Lighting* lighting, float3 position, float3 N) -> float
    {
        let selection = shadowCascade(lighting, position);
        let count = lighting->shadow.cascadeCount;
        if (selection.cascade >= count)
            return 1.0;

        float lit = cascadeShadow(lighting, selection.cascade, position, N);
        if (selection.blend > 0.0)
        {
            float next = selection.cascade + 1 < count ? cascadeShadow(lighting, selection.cascade + 1, position, N) : 1.0;
            lit = lerp(lit, next, selection.blend);
        }
        return lit;
    }

    /// How much light reaches the point at 'local' (0 to 1 across the tile) and 'pointDepth' through the tile 'region' of
    /// the shadow atlas: 3x3 comparison taps, kept inside the tile so its neighbours don't bleed in.
    func atlasShadow(Lighting* lighting, float4 region, float2 local, float pointDepth) -> float
    {
        let map = bindless::texture2D(lighting->shadowAtlas.image);
        let comparison = bindless::comparisonSampler(lighting->shadowAtlas.sampler);
        uint2 size;
        map.GetDimensions(size.x, size.y);
        float2 texel = 1.0 / float2(size);
        // A bilinear tap reads half a texel around its center: keep the taps' centers 1.5 texels inside the tile.
        float2 lowest = region.xy + 1.5 * texel;
        float2 highest = region.xy + region.zw - 1.5 * texel;
        float2 uv = region.xy + local * region.zw;
        float lit = 0.0;
        for (int y = -1; y <= 1; y++)
        {
            for (int x = -1; x <= 1; x++)
                lit += map.SampleCmpLevelZero(comparison, clamp(uv + float2(x, y) * texel, lowest, highest), pointDepth);
        }
        return lit / 9.0;
    }

    /// How much of a spot light reaches 'position' through its tile of the shadow atlas (atlasShadow). The point moves
    /// along its normal by the light's bias in texels of the tile at its distance, more the more it faces away from the
    /// light. Outside the light's view, or for a light without a tile, it is lit.
    func spotShadow(Lighting* lighting, Light light, float3 position, float3 N, float3 L) -> float
    {
        if (lighting->atlasShadows == 0 || light.shadowRegion.z <= 0.0)
            return 1.0;

        float distance = max(dot(position - light.position, light.direction), 0.0);
        float NdotL = saturate(dot(N, L));
        float offset = light.shadowBias * light.shadowTexelSize * distance * (1.0 + 2.0 * (1.0 - NdotL));
        float4 clip = mul(light.shadowViewProjection, float4(position + N * offset, 1.0));
        if (clip.w <= 0.0)
            return 1.0;
        float3 ndc = clip.xyz / clip.w;
        float2 local = ndc.xy * 0.5 + 0.5;
        if (any(local < 0.0) || any(local > 1.0) || depth::isPastFarPlane(ndc.z))
            return 1.0;
        return atlasShadow(lighting, light.shadowRegion, local, ndc.z);
    }

    /// The cube face of a point light's shadow that covers the direction 'toPoint' from the light: the face of its major
    /// axis, +x, -x, +y, -y, +z, -z (render_passes::pointShadowFaceDirection).
    public func pointShadowFace(float3 toPoint) -> uint
    {
        float3 size = abs(toPoint);
        if (size.x >= size.y && size.x >= size.z)
            return toPoint.x >= 0.0 ? 0 : 1;
        if (size.y >= size.z)
            return toPoint.y >= 0.0 ? 2 : 3;
        return toPoint.z >= 0.0 ? 4 : 5;
    }

    /// How much of a point light reaches 'position' through the tile of its shadow's face that covers it
    /// (pointShadowFace, atlasShadow). The point moves along its normal by the light's bias in texels of the tile at its
    /// distance along the face's axis, more the more it faces away from the light; a point the move carries past the
    /// face's edge reads the tile's edge. For a light without a shadow, it is lit.
    func pointShadow(Lighting* lighting, Light light, float3 position, float3 N, float3 L) -> float
    {
        if (lighting->atlasShadows == 0 || light.pointShadow >= MAX_SHADOWED_POINT_LIGHTS)
            return 1.0;

        // Through the pointer, so only the face's matrix and tile are read, not the whole entry.
        PointShadow* shadow = &lighting->pointShadows[light.pointShadow];
        float3 toPoint = position - light.position;
        uint face = pointShadowFace(toPoint);
        float distance = abs(toPoint[face / 2]);
        float NdotL = saturate(dot(N, L));
        float offset = shadow->bias * shadow->texelSize * distance * (1.0 + 2.0 * (1.0 - NdotL));
        float4 clip = mul(shadow->faceViewProjections[face], float4(position + N * offset, 1.0));
        if (clip.w <= 0.0)
            return 1.0;
        float3 ndc = clip.xyz / clip.w;
        if (depth::isPastFarPlane(ndc.z))
            return 1.0;
        return atlasShadow(lighting, shadow->faceRegions[face], saturate(ndc.xy * 0.5 + 0.5), ndc.z);
    }

    func directionalLight(Lighting* lighting, float3 position, float3 N, float3 V, float3 albedo, float roughness,
                          float metallic, float3 F0) -> float3
    {
        float3 L = normalize(lighting->directional.direction.xyz);
        float3 radiance = lighting->directional.color.rgb * lighting->directional.color.w;
        if (dot(N, L) <= 0.0)
            return float3(0.0);
        radiance *= directionalShadow(lighting, position, N);
        return PBR::computeLighting(N, V, L, albedo, roughness, metallic, radiance, F0);
    }

    // A point or spot light: they shade alike
    func punctualLight(Lighting* lighting, Light light, float3 position, float3 N, float3 V, float3 albedo,
                       float roughness, float metallic, float3 F0) -> float3
    {
        float3 toLight = light.position - position;
        float distance = length(toLight);
        if (distance >= light.range)
            return float3(0.0);
        float3 L = toLight / max(distance, constants::EPSILON);

        float attenuation = PBR::distanceAttenuation(distance, light.range) *
                            PBR::coneAttenuation(light.direction, light.coneScale, light.coneOffset, -L);
        if (attenuation <= 0.0)
            return float3(0.0);
        if (light.pointShadow == NO_POINT_SHADOW)
            attenuation *= spotShadow(lighting, light, position, N, L);
        else
            attenuation *= pointShadow(lighting, light, position, N, L);
        float3 radiance = light.color * light.intensity * attenuation;
        return PBR::computeLighting(N, V, L, albedo, roughness, metallic, radiance, F0);
    }

    // The point and spot lights of the cluster 'cluster', or all of them when the view isn't clustered.
    func punctualLights(Lighting* lighting, uint cluster, float3 position, float3 N, float3 V, float3 albedo,
                        float roughness, float metallic, float3 F0) -> float3
    {
        float3 Lo = float3(0.0);
        let lights = lighting->lights;
        if (lighting->clustered)
        {
            let entry = lighting->clusters[cluster];
            for (uint i = 0; i < entry.count; i++)
                Lo += punctualLight(lighting, lights[lighting->lightIndices[entry.offset + i]], position, N, V, albedo, roughness, metallic, F0);
            return Lo;
        }

        let lightCount = lighting->pointLightCount + lighting->spotLightCount;
        for (uint i = 0; i < lightCount; i++)
            Lo += punctualLight(lighting, lights[i], position, N, V, albedo, roughness, metallic, F0);
        return Lo;
    }

    /// Meters along the view camera's axis to 'position', in world space.
    public func viewDepth(Lighting* lighting, float3 position) -> float
    {
        return dot(position - lighting->cameraPosition.xyz, lighting->shadow.cameraForward.xyz);
    }

    /// render_passes::detail::clusterSlice: the depth slice of a point 'viewDepth' meters along the camera's axis.
    public func clusterSlice(float viewDepth, float near, float far) -> uint
    {
        // Not '<=': a NaN depth takes the first slice too.
        if (!(viewDepth > near))
            return 0;
        float fraction = log(viewDepth / near) / log(far / near);
        return uint(clamp(fraction * float(CLUSTER_SLICES), 0.0, float(CLUSTER_SLICES - 1)));
    }

    /// render_passes::detail::clusterIndex: the cluster of the pixel at 'pixel' (its center, in pixels from the
    /// view's top left corner; SV_Position's xy), 'viewDepth' meters along the camera's axis (viewDepth). 0 when the
    /// view isn't clustered.
    public func clusterIndex(Lighting* lighting, float2 pixel, float viewDepth) -> uint
    {
        if (!lighting->clustered)
            return 0;
        float2 tile = pixel * float2(CLUSTER_TILES_X, CLUSTER_TILES_Y) / lighting->clusterExtent;
        uint x = uint(clamp(tile.x, 0.0, float(CLUSTER_TILES_X - 1)));
        uint y = uint(clamp(tile.y, 0.0, float(CLUSTER_TILES_Y - 1)));
        uint slice = clusterSlice(viewDepth, lighting->clusterNear, lighting->clusterFar);
        return x + y * CLUSTER_TILES_X + slice * CLUSTER_TILES_X * CLUSTER_TILES_Y;
    }

    /// The point and spot lights the cluster 'cluster' shades with: all of them when the view isn't clustered.
    public func clusterLightCount(Lighting* lighting, uint cluster) -> uint
    {
        if (lighting->clustered)
            return lighting->clusters[cluster].count;
        return lighting->pointLightCount + lighting->spotLightCount;
    }

    // The view-space point of the camera's frustum at the NDC position (x, y, depth).
    func unproject(float4x4 inverseProjection, float x, float y, float depth) -> float3
    {
        float4 point = mul(inverseProjection, float4(x, y, depth, 1.0));
        return point.xyz / point.w;
    }

    /// render_passes::detail::clusterBounds: the view-space box around the cluster 'cluster' of a camera whose inverse
    /// projection is 'inverseProjection', the corners of its tile carried along to its slice's depths. The first slice
    /// starts at the camera's near plane and the last ends at its far plane.
    public func clusterBounds(float4x4 inverseProjection, uint cluster, float near, float far) -> ClusterBounds
    {
        uint x = cluster % CLUSTER_TILES_X;
        uint y = cluster / CLUSTER_TILES_X % CLUSTER_TILES_Y;
        uint slice = cluster / (CLUSTER_TILES_X * CLUSTER_TILES_Y);
        float sliceNear = near * pow(far / near, float(slice) / float(CLUSTER_SLICES));
        float sliceFar = near * pow(far / near, float(slice + 1) / float(CLUSTER_SLICES));

        ClusterBounds bounds;
        bounds.min = float3(3.402823466e+38);
        bounds.max = float3(-3.402823466e+38);
        for (uint corner = 0; corner < 4; corner++)
        {
            // The tile's corner in normalized device coordinates, which run from -1 to 1 across the view, y down.
            float cornerX = -1.0 + 2.0 * float(x + (corner & 1)) / float(CLUSTER_TILES_X);
            float cornerY = -1.0 + 2.0 * float(y + (corner >> 1)) / float(CLUSTER_TILES_Y);
            // Along the edge through the corner from the near plane to the far plane.
            float3 nearPlane = unproject(inverseProjection, cornerX, cornerY, depth::NEAR);
            float3 farPlane = unproject(inverseProjection, cornerX, cornerY, depth::FAR);
            float from = slice == 0 ? 0.0 : saturate((sliceNear + nearPlane.z) / (nearPlane.z - farPlane.z));
            float to = slice + 1 == CLUSTER_SLICES ? 1.0 : saturate((sliceFar + nearPlane.z) / (nearPlane.z - farPlane.z));
            float3 first = lerp(nearPlane, farPlane, from);
            float3 last = lerp(nearPlane, farPlane, to);
            bounds.min = min(bounds.min, min(first, last));
            bounds.max = max(bounds.max, max(first, last));
        }
        return bounds;
    }

    /// render_passes::detail::sphereTouchesBox: whether a light's sphere ('center', 'radius', in view space) touches
    /// 'box'.
    public func sphereTouchesBox(float3 center, float radius, ClusterBounds box) -> bool
    {
        float3 offset = center - clamp(center, box.min, box.max);
        return dot(offset, offset) <= radius * radius;
    }

    /// The color 'point' leaves towards the view's camera: its emissive plus every light it reflects, the point and spot
    /// lights from its light cluster 'cluster' (clusterIndex). An unlit point's color is its emissive, as it is.
    /// At most constants::MAX_HALF_FLOAT, so the scene color stays finite.
    public func shade(Lighting* lighting, SurfacePoint point, uint cluster) -> float3
    {
        if (point.shadingModel == ShadingModel::Unlit)
            return clamp(point.emissive, 0.0, constants::MAX_HALF_FLOAT);

        float ao = ambientOcclusion(lighting, point.ambientOcclusion);
        float3 N = normalize(point.normal);
        float3 V = normalize(lighting->cameraPosition.xyz - point.position);

        // Tint reflections for metallic surfaces
        float3 F0 = lerp(float3(PBR::F_DIELECTRIC), point.albedo, point.metallic);

        float3 Lo = point.emissive * EMISSIVE_INTENSITY;
        Lo += ambientLight(lighting, N, V, point.albedo, ao, point.roughness, point.metallic, F0);
        Lo += directionalLight(lighting, point.position, N, V, point.albedo, point.roughness, point.metallic, F0);
        Lo += punctualLights(lighting, cluster, point.position, N, V, point.albedo, point.roughness, point.metallic, F0);
        return clamp(Lo, 0.0, constants::MAX_HALF_FLOAT);
    }
}
