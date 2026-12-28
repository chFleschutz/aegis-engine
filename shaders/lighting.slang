import modules.bindless;
import modules.common;
import modules.depth;
import modules.fog;
import modules.lighting;
import modules.surface;

// Deferred PBR lighting: reads the G-buffer and the view's depth, which gives each pixel's position
// (depth::worldPositionFromDepth), and writes HDR scene color. The shading is lighting::shade
// (modules/lighting.slang), with each pixel's light cluster. While the view's ambient occlusion pass runs, the material's
// ambient occlusion is multiplied by its "AmbientOcclusion" (ambient_occlusion/horizons.slang), so the product dims the
// image-based light, and the AmbientOcclusion view mode shows it. Every pixel, lit or unlit, is seen through the view's
// fog (fog::apply); a view mode shows its channel unfogged. Where nothing opaque drew there is nothing to shade: the
// background is black, fogged like the rest.

struct PushConstants
{
    lighting::Lighting* uniforms; // LightingConstants::lighting
    common::Camera* camera;       // The view's, which drew the depth
    bindless::StorageImageDescriptor sceneColor;
    bindless::SampledImageDescriptor depth;
    bindless::StorageImageDescriptor normal;
    bindless::StorageImageDescriptor albedo;
    bindless::StorageImageDescriptor arm;
    bindless::StorageImageDescriptor emissive;
    bindless::StorageImageDescriptor ambientOcclusion; // "AmbientOcclusion", read if screenOcclusion
    uint screenOcclusion;                              // 0: the material's ambient occlusion alone
}

[[vk::push_constant]] ConstantBuffer<PushConstants> push;

// The ShadowCascades view: each cascade in its own color (red, green, blue, yellow; grey past the last), blended as
// the shadow blends them, and darker where the directional light is shadowed.
func shadowCascadesView(float3 position, float3 normal) -> float3
{
    static const float3 colors[lighting::MAX_SHADOW_CASCADES + 1] = {
        float3(1.0, 0.25, 0.25), float3(0.25, 1.0, 0.25), float3(0.25, 0.25, 1.0), float3(1.0, 1.0, 0.25), float3(0.5)
    };
    let selection = lighting::shadowCascade(push.uniforms, position);
    let count = push.uniforms->shadow.cascadeCount;
    let next = selection.cascade + 1 < count ? selection.cascade + 1 : lighting::MAX_SHADOW_CASCADES;
    float3 tint = selection.cascade < count ? lerp(colors[selection.cascade], colors[next], selection.blend) : colors[lighting::MAX_SHADOW_CASCADES];
    return tint * (0.25 + 0.75 * lighting::directionalShadow(push.uniforms, position, normalize(normal)));
}

// The LightClusters view: the lights of each pixel's cluster as a heat map, black for none, then blue, green and yellow
// as they grow, and red for a full cluster, which may have left lights out. Unclustered, every pixel loops over all the
// lights and leaves none out, so it shows their count without red.
func lightClustersView(uint cluster) -> float3
{
    let count = lighting::clusterLightCount(push.uniforms, cluster);
    if (count == 0)
        return float3(0.0);
    if (count >= lighting::MAX_CLUSTER_LIGHTS && push.uniforms->clustered)
        return float3(1.0, 0.0, 0.0);
    float t = min(float(count) / float(lighting::MAX_CLUSTER_LIGHTS), 1.0);
    return t < 0.5 ? lerp(float3(0.0, 0.0, 1.0), float3(0.0, 1.0, 0.0), t * 2.0) : lerp(float3(0.0, 1.0, 0.0), float3(1.0, 1.0, 0.0), t * 2.0 - 1.0);
}

[shader("compute")]
[numthreads(16, 16, 1)]
func main(uint3 dispatchThreadID: SV_DispatchThreadID)
{
    let sceneColorMap = bindless::storage2D(push.sceneColor);
    uint2 outputSize;
    sceneColorMap.GetDimensions(outputSize.x, outputSize.y);
    if (any(dispatchThreadID.xy >= outputSize))
        return;

    int2 pixel = int2(dispatchThreadID.xy);
    float pixelDepth = bindless::texture2D(push.depth).Load(int3(pixel, 0)).r;
    float2 uv = (float2(pixel) + 0.5) / float2(outputSize);
    let position = depth::worldPositionFromDepth(uv, pixelDepth, push.camera);
    // The cleared depth: nothing opaque was drawn there, and the cleared G-buffer's zero normal can't be shaded. The
    // background is black, seen through the fog at the far plane; the forward pass draws a sky over it. A view mode shows
    // the G-buffer alone, so it stays black.
    if (depth::isCleared(pixelDepth))
    {
        float3 background = float3(0.0);
        if (push.uniforms->viewMode == 0)
            background = fog::apply(background, position, push.uniforms);
        sceneColorMap[pixel] = float4(background, 1.0);
        return;
    }

    float4 arm = bindless::storage2D(push.arm)[pixel];

    lighting::SurfacePoint point;
    point.position = position;
    point.normal = bindless::storage2D(push.normal)[pixel].xyz;
    point.albedo = bindless::storage2D(push.albedo)[pixel].xyz;
    point.ambientOcclusion = arm.x;
    if (push.screenOcclusion != 0)
        point.ambientOcclusion *= bindless::storage2D(push.ambientOcclusion)[pixel].r;
    point.roughness = arm.y;
    point.metallic = arm.z;
    point.emissive = bindless::storage2D(push.emissive)[pixel].xyz;
    point.shadingModel = arm.w > 0.5 ? ShadingModel::Unlit : ShadingModel::Lit; // ARM's w (modules/surface.slang)

    let cluster = lighting::clusterIndex(push.uniforms, float2(pixel) + 0.5, lighting::viewDepth(push.uniforms, point.position));
    float3 color = lighting::shade(push.uniforms, point, cluster);
    switch (push.uniforms->viewMode)
    {
    case 1: color = point.albedo; break;
    case 2: color = float3(lighting::ambientOcclusion(push.uniforms, point.ambientOcclusion)); break;
    case 3: color = float3(point.roughness); break;
    case 4: color = float3(point.metallic); break;
    case 5: color = point.emissive; break;
    case 6: color = shadowCascadesView(point.position, point.normal); break;
    case 7: color = lightClustersView(cluster); break;
    case 8: color = normalize(point.normal) * 0.5 + 0.5; break;
    default: color = fog::apply(color, point.position, push.uniforms); break;
    }
    sceneColorMap[pixel] = float4(color, 1.0);
}
