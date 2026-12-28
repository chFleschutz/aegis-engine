import modules.bindless;
import modules.depth;

// One mip of a main view's depth pyramid (render_passes::DepthPyramidPass): each texel holds the farthest depth of
// the texels it covers in the level below, "Depth" for mip 0. A texel covers 2x2 of them; on an odd extent the last column or row also covers the one left over, so no texel below is left out.

struct PushConstants
{
    bindless::StorageImageDescriptor output; // Mip n
    bindless::SampledImageDescriptor input;  // Mip n - 1, or "Depth" for mip 0
}

[[vk::push_constant]] ConstantBuffer<PushConstants> push;

[shader("compute")]
[numthreads(16, 16, 1)]
func main(uint3 dispatchID: SV_DispatchThreadID)
{
    let output = bindless::storage2D(push.output);
    uint2 outputSize;
    output.GetDimensions(outputSize.x, outputSize.y);
    if (any(dispatchID.xy >= outputSize))
        return;

    let input = bindless::texture2D(push.input);
    uint2 inputSize;
    input.GetDimensions(inputSize.x, inputSize.y);

    // The texels below this one covers: its 2x2, up to the input's edge for the last column and row.
    let first = min(dispatchID.xy * 2, inputSize - 1);
    let last = select(dispatchID.xy == outputSize - 1, inputSize - 1, min(first + 1, inputSize - 1));

    float farthest = depth::NEAR;
    for (uint y = first.y; y <= last.y; ++y)
    {
        for (uint x = first.x; x <= last.x; ++x)
            farthest = depth::farthest(farthest, input.Load(int3(int2(x, y), 0)).r);
    }
    output[dispatchID.xy] = float4(farthest, 0.0, 0.0, 0.0);
}
