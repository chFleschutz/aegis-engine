import modules.bindless;
import modules.common;
import modules.depth;

// Ground-truth ambient occlusion (GTAO, in the style of Intel's XeGTAO): through each pixel, a few screen-space slices,
// each searched both ways for the highest horizon within the radius; the arc of the slice between its two horizons is
// integrated cosine-weighted about the pixel's normal projected into it. Writes the noisy visibility (1: nothing
// occludes) into "NoisyAmbientOcclusion"; ambient_occlusion/denoise.slang filters it (render_passes::AmbientOcclusionPass).
// Positions are in the view space of the camera that drew "Depth" (depth::viewPositionFromDepth).

struct PushConstants
{
    common::Camera* camera; // The view's, which drew the depth
    bindless::StorageImageDescriptor output; // "NoisyAmbientOcclusion"
    bindless::SampledImageDescriptor depth;
    bindless::StorageImageDescriptor normal; // The G-buffer's, world space
    float radius;                            // Meters: the farthest a surface occludes from
    float intensity;                         // The power the visibility is raised to
    uint sliceCount;                         // 1 to render_passes::maxAmbientOcclusionSlices
    uint frame;                              // Where the view is in its jitter sequence: rotates the noise while it jitters
}

[[vk::push_constant]] ConstantBuffer<PushConstants> push;

static const float PI = 3.14159265;
static const float HALF_PI = 1.57079633;
/// Samples per slice direction (render_passes::ambientOcclusionSteps).
static const uint STEPS_PER_SLICE = 4;
/// The outer fraction of the radius over which an occluder fades out (XeGTAO's falloff range).
static const float FALLOFF_RANGE = 0.615;
/// Pixels the first sample of a slice is at least away from the pixel, so it never samples the pixel itself.
static const float MIN_SAMPLE_PIXELS = 1.3;
/// The widest the radius spans on screen, which bounds the cost of a surface close to the camera.
static const float MAX_RADIUS_PIXELS = 128.0;
/// The lowest visibility written, so that no crease turns the ambient light fully black.
static const float MIN_VISIBILITY = 0.03;

/// Interleaved gradient noise (Jimenez 2014): 0 to 1, spread evenly over neighbouring pixels.
func interleavedGradientNoise(float2 pixel) -> float
{
    return frac(52.9829189 * frac(dot(pixel, float2(0.06711056, 0.00583715))));
}

/// The view-space point the depth holds at 'pixel', clamped to the view: a sample past its edge takes the edge's.
func viewPosition(int2 pixel, uint2 size) -> float3
{
    let clamped = clamp(pixel, int2(0), int2(size) - 1);
    let pixelDepth = bindless::texture2D(push.depth).Load(int3(clamped, 0)).r;
    return depth::viewPositionFromDepth((float2(clamped) + 0.5) / float2(size), pixelDepth, push.camera->inverseJitteredProjection);
}

/// The cosine of the angle between 'viewVector' and the direction to 'sample' from 'center', blended towards
/// 'lowHorizon' (no occlusion) as the sample's distance nears the radius.
func horizonCosine(float3 sample, float3 center, float3 viewVector, float lowHorizon, float falloffMul, float falloffAdd) -> float
{
    let delta = sample - center;
    let distance = length(delta);
    let weight = saturate(distance * falloffMul + falloffAdd);
    return lerp(lowHorizon, dot(delta, viewVector) / max(distance, 1e-6), weight);
}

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
    let camera = push.camera;

    // The cleared depth: nothing opaque was drawn there, nothing to occlude.
    let centerDepth = bindless::texture2D(push.depth).Load(int3(pixel, 0)).r;
    let worldNormal = bindless::storage2D(push.normal)[pixel].xyz;
    if (depth::isCleared(centerDepth) || dot(worldNormal, worldNormal) < 1e-8)
    {
        output[pixel] = float4(1.0);
        return;
    }

    let center = viewPosition(pixel, size);
    // Into view space through the view's rotation (a camera's view is rigid).
    let rotation = float3x3(camera->view[0].xyz, camera->view[1].xyz, camera->view[2].xyz);
    let normal = normalize(mul(rotation, worldNormal));
    let orthographic = camera->isOrthographic;
    let viewVector = orthographic ? float3(0.0, 0.0, 1.0) : normalize(-center);

    // A pixel spans 2 / (projection[0][0] * width) meters one meter along the camera's axis (all the way for an
    // orthographic projection); pixels are square.
    let pixelMeters = 2.0 / (abs(camera->projection[0][0]) * float(size.x)) * (orthographic ? 1.0 : max(-center.z, 1e-4));
    let radiusPixels = min(push.radius / pixelMeters, MAX_RADIUS_PIXELS);
    if (radiusPixels < 1.0)
    {
        output[pixel] = float4(1.0);
        return;
    }

    // A slice's screen direction and its view-space twin: x and y keep the projection's signs (its y flips).
    let screenToView = float2(sign(camera->projection[0][0]), sign(camera->projection[1][1]));
    let falloffMul = -1.0 / (push.radius * FALLOFF_RANGE);
    let falloffAdd = (1.0 - FALLOFF_RANGE) / FALLOFF_RANGE + 1.0;
    let minStep = MIN_SAMPLE_PIXELS / radiusPixels;

    // Without jitter (Temporal AA off) the noise holds still, so the image does too; with it, Temporal AA averages the
    // rotations over frames.
    let frame = any(camera->jitter != float2(0.0)) ? float(push.frame) : 0.0;
    let sliceNoise = interleavedGradientNoise(float2(pixel) + 5.588238 * frame);
    let stepNoise = interleavedGradientNoise(float2(pixel) + float2(47.0, 17.0) + 5.588238 * frame);

    let sliceCount = max(push.sliceCount, 1u);
    float visibility = 0.0;
    for (uint slice = 0; slice < sliceCount; ++slice)
    {
        let phi = (float(slice) + sliceNoise) * PI / float(sliceCount);
        let omega = float2(cos(phi), sin(phi)); // Pixels, y down
        let direction = float3(omega * screenToView, 0.0);
        let orthoDirection = direction - dot(direction, viewVector) * viewVector;
        let axis = normalize(cross(orthoDirection, viewVector));
        let projectedNormal = normal - axis * dot(normal, axis);
        let projectedLength = length(projectedNormal);
        let signNormal = dot(orthoDirection, projectedNormal) < 0.0 ? -1.0 : 1.0;
        let cosNormal = saturate(dot(projectedNormal, viewVector) / max(projectedLength, 1e-6));
        let n = signNormal * acos(cosNormal);

        // The horizons start at the normal's tangent plane: nothing below it can be seen.
        let lowHorizon0 = cos(n + HALF_PI);
        let lowHorizon1 = cos(n - HALF_PI);
        float horizon0 = lowHorizon0; // Towards +omega
        float horizon1 = lowHorizon1; // Towards -omega
        for (uint step = 0; step < STEPS_PER_SLICE; ++step)
        {
            // Denser near the pixel, where occluders matter most.
            let jitter = frac(stepNoise + float(slice + step * STEPS_PER_SLICE) * 0.6180339887);
            var s = (float(step) + jitter) / float(STEPS_PER_SLICE);
            s = s * s + minStep;
            let offset = int2(round(s * omega * radiusPixels));
            horizon0 = max(horizon0, horizonCosine(viewPosition(pixel + offset, size), center, viewVector, lowHorizon0, falloffMul, falloffAdd));
            horizon1 = max(horizon1, horizonCosine(viewPosition(pixel - offset, size), center, viewVector, lowHorizon1, falloffMul, falloffAdd));
        }

        // The visible arc between the horizons, each kept within a quarter turn of the normal, integrated
        // cosine-weighted about it (GTAO's inner integral, solved).
        let h0 = n + clamp(-acos(clamp(horizon1, -1.0, 1.0)) - n, -HALF_PI, HALF_PI);
        let h1 = n + clamp(acos(clamp(horizon0, -1.0, 1.0)) - n, -HALF_PI, HALF_PI);
        let arc0 = (cosNormal + 2.0 * h0 * sin(n) - cos(2.0 * h0 - n)) / 4.0;
        let arc1 = (cosNormal + 2.0 * h1 * sin(n) - cos(2.0 * h1 - n)) / 4.0;
        // XeGTAO's correction: a slice the normal lies across counts nearly as much as one along it.
        visibility += lerp(projectedLength, 1.0, 0.05) * (arc0 + arc1);
    }
    visibility = saturate(visibility / float(sliceCount));
    visibility = pow(max(visibility, MIN_VISIBILITY), push.intensity);
    output[pixel] = float4(visibility);
}
