import modules.bindless;

// Auto exposure, step 3: one workgroup averages the bins of "ExposureHistogram", leaving out the darkest and the
// brightest TRIM of the pixels, turns the average into the exposure that maps it to middle grey and moves last
// frame's "Exposure" towards that by this frame's step (render_passes::AutoExposurePass). The C++ twins are
// render_passes::detail::meteredExposure, targetExposure and adaptExposure.

static const uint BIN_COUNT = 256;             // render_passes::exposureHistogramBins, one per thread
static const float TRIM = 0.05;                // render_passes::exposureHistogramTrim
static const float MIDDLE_GREY = 0.18;         // render_passes::middleGrey
static const float MIN_EXPOSURE_RANGE = 0.001; // render_passes::detail::minExposureRange

struct PushConstants
{
    uint* histogram;                           // "ExposureHistogram": BIN_COUNT counts
    bindless::StorageImageDescriptor exposure; // "Exposure": last frame's multiplier, replaced by this frame's
    float minExposure;                         // EV: the range of the bins and the clamp of the metered average
    float maxExposure;
    float compensation; // EV added to the target
    float brighter;     // The log2 step towards a lower target (the scene got brighter); 1 snaps
    float darker;       // The log2 step towards a higher target
}

[[vk::push_constant]] ConstantBuffer<PushConstants> push;

groupshared uint g_bins[BIN_COUNT];

// The trimmed average EV of the bins: each bin counts at its centre, a bin on the edge of the trimmed part in part.
func meteredExposure() -> float
{
    let range = max(push.maxExposure - push.minExposure, MIN_EXPOSURE_RANGE);
    float total = 0.0;
    for (uint i = 0; i < BIN_COUNT; ++i)
        total += float(g_bins[i]);
    let low = total * TRIM;
    let high = total * (1.0 - TRIM);

    float counted = 0.0;
    float weighted = 0.0;
    float weights = 0.0;
    for (uint i = 0; i < BIN_COUNT; ++i)
    {
        let count = float(g_bins[i]);
        let weight = max(min(counted + count, high) - max(counted, low), 0.0);
        let centre = push.minExposure + (float(i) + 0.5) / float(BIN_COUNT) * range;
        weighted += weight * centre;
        weights += weight;
        counted += count;
    }
    return weights > 0.0 ? weighted / weights : push.minExposure + 0.5 * range;
}

[shader("compute")]
[numthreads(BIN_COUNT, 1, 1)]
func main(uint groupIndex: SV_GroupIndex)
{
    g_bins[groupIndex] = push.histogram[groupIndex];
    GroupMemoryBarrierWithGroupSync();
    if (groupIndex != 0)
        return;

    let metered = clamp(meteredExposure(), push.minExposure, max(push.maxExposure, push.minExposure));
    let target = exp2(log2(MIDDLE_GREY) - metered + push.compensation);

    let exposure = bindless::storage2D(push.exposure);
    let current = exposure[uint2(0, 0)].r;
    // A brighter scene asks for less exposure. A step of 1 snaps, whatever "Exposure" held (a fresh one holds anything).
    let step = target < current ? push.brighter : push.darker;
    let adapted = step >= 1.0 ? target : exp2(lerp(log2(current), log2(target), step));
    exposure[uint2(0, 0)] = float4(adapted, 0.0, 0.0, 1.0);
}
