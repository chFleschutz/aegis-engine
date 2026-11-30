import modules.bindless;

// Auto exposure, step 2: counts the pixels of "TemporalColor" into the bins of "ExposureHistogram" by their log2
// luminance, first in workgroup-shared memory, then with one atomic per bin into the buffer
// (render_passes::AutoExposurePass; render_passes::detail::exposureHistogramBin is the C++ twin of 'bin').

static const uint BIN_COUNT = 256;             // render_passes::exposureHistogramBins, one per thread of a workgroup
static const float MIN_EXPOSURE_RANGE = 0.001; // render_passes::detail::minExposureRange

struct PushConstants
{
    uint* histogram;                        // "ExposureHistogram": BIN_COUNT counts, zeroed by clear.slang
    bindless::StorageImageDescriptor color; // "TemporalColor"
    float minExposure;                      // EV: the low end of the first bin
    float maxExposure;                      // EV: the high end of the last bin
}

[[vk::push_constant]] ConstantBuffer<PushConstants> push;

groupshared uint g_bins[BIN_COUNT];

func luminance(float3 color) -> float
{
    return dot(color, float3(0.2126, 0.7152, 0.0722));
}

// The bin of a pixel of 'value' luminance: the range split evenly, anything below it in the first, above it in the last.
func bin(float value) -> uint
{
    let range = max(push.maxExposure - push.minExposure, MIN_EXPOSURE_RANGE);
    let ev = log2(max(value, 1e-10));
    let position = saturate((ev - push.minExposure) / range);
    return min(uint(position * float(BIN_COUNT)), BIN_COUNT - 1);
}

[shader("compute")]
[numthreads(16, 16, 1)]
func main(uint3 dispatchID: SV_DispatchThreadID, uint groupIndex: SV_GroupIndex)
{
    g_bins[groupIndex] = 0;
    GroupMemoryBarrierWithGroupSync();

    let color = bindless::storage2D(push.color);
    uint2 size;
    color.GetDimensions(size.x, size.y);
    if (all(dispatchID.xy < size))
        InterlockedAdd(g_bins[bin(luminance(color[dispatchID.xy].rgb))], 1);
    GroupMemoryBarrierWithGroupSync();

    let count = g_bins[groupIndex];
    if (count > 0)
        InterlockedAdd(push.histogram[groupIndex], count);
}
