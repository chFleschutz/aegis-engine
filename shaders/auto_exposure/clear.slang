// Auto exposure, step 1: zeroes "ExposureHistogram" before histogram.slang counts this frame's pixels into it
// (render_passes::AutoExposurePass).

static const uint BIN_COUNT = 256; // render_passes::exposureHistogramBins

struct PushConstants
{
    uint* histogram; // "ExposureHistogram": BIN_COUNT counts
}

[[vk::push_constant]] ConstantBuffer<PushConstants> push;

[shader("compute")]
[numthreads(BIN_COUNT, 1, 1)]
func main(uint3 dispatchID: SV_DispatchThreadID)
{
    push.histogram[dispatchID.x] = 0;
}
