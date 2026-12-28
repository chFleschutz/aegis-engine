import modules.bindless;
import modules.common;
import modules.depth;

// The ambient occlusion's spatial denoise: a 5x5 Gaussian over "NoisyAmbientOcclusion" (ambient_occlusion/horizons.slang)
// that leaves out neighbours off the pixel's surface, those far from its plane or facing another way, so occlusion never
// bleeds across an edge. Writes "AmbientOcclusion" (render_passes::AmbientOcclusionPass).

struct PushConstants
{
    common::Camera* camera;                  // The view's, which drew the depth
    bindless::StorageImageDescriptor output; // "AmbientOcclusion"
    bindless::SampledImageDescriptor input;  // "NoisyAmbientOcclusion"
    bindless::SampledImageDescriptor depth;
    bindless::StorageImageDescriptor normal; // The G-buffer's, world space
}

[[vk::push_constant]] ConstantBuffer<PushConstants> push;

/// Pixels the filter reaches on each side of the pixel.
static const int RADIUS = 2;
/// The Gaussian's standard deviation in pixels.
static const float SIGMA = 1.5;
/// The fraction of the pixel's distance from the camera a neighbour may lie off its plane before it is left out.
static const float PLANE_TOLERANCE = 0.02;
/// The power the cosine between two normals is raised to: the higher, the sooner a neighbour facing away drops out.
static const float NORMAL_POWER = 8.0;

[shader("compute")]
[numthreads(16, 16, 1)]
func main(uint3 dispatchThreadID: SV_DispatchThreadID)
{
    let output = bindless::storage2D(push.output);
    uint2 size;
    output.GetDimensions(size.x, size.y);
    if (any(dispatchThreadID.xy >= size))
        return;
    let pixel = int2(dispatchThreadID.xy);
    let depthMap = bindless::texture2D(push.depth);
    let noisy = bindless::texture2D(push.input);
    let normals = bindless::storage2D(push.normal);
    let inverseProjection = push.camera->inverseJitteredProjection;

    let centerDepth = depthMap.Load(int3(pixel, 0)).r;
    let centerNormal = normals[pixel].xyz;
    if (depth::isCleared(centerDepth) || dot(centerNormal, centerNormal) < 1e-8)
    {
        output[pixel] = float4(noisy.Load(int3(pixel, 0)).r);
        return;
    }

    let center = depth::viewPositionFromDepth((float2(pixel) + 0.5) / float2(size), centerDepth, inverseProjection);
    let worldNormal = normalize(centerNormal);
    let rotation = float3x3(push.camera->view[0].xyz, push.camera->view[1].xyz, push.camera->view[2].xyz);
    let viewNormal = mul(rotation, worldNormal);
    let tolerance = PLANE_TOLERANCE * max(-center.z, 1e-3);

    float sum = 0.0;
    float weights = 0.0;
    for (int y = -RADIUS; y <= RADIUS; ++y)
    {
        for (int x = -RADIUS; x <= RADIUS; ++x)
        {
            let neighbour = clamp(pixel + int2(x, y), int2(0), int2(size) - 1);
            let neighbourDepth = depthMap.Load(int3(neighbour, 0)).r;
            if (depth::isCleared(neighbourDepth))
                continue;
            let position = depth::viewPositionFromDepth((float2(neighbour) + 0.5) / float2(size), neighbourDepth, inverseProjection);
            let planeDistance = abs(dot(viewNormal, position - center));
            let normal = normals[neighbour].xyz;
            let facing = saturate(dot(worldNormal, normal * rsqrt(max(dot(normal, normal), 1e-8))));
            let weight = exp(-float(x * x + y * y) / (2.0 * SIGMA * SIGMA))
                * saturate(1.0 - planeDistance / tolerance)
                * pow(facing, NORMAL_POWER);
            sum += weight * noisy.Load(int3(neighbour, 0)).r;
            weights += weight;
        }
    }
    // The pixel itself always counts (weight 1), so 'weights' is never zero.
    output[pixel] = float4(sum / max(weights, 1e-4));
}
