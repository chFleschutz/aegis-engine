import modules.bindless;

// One mip and layer of a frame-graph texture as an image a UI shows: "Inspect" (RGBA16F, its scope's extent), point
// sampled from the source, the range [rangeMin, rangeMax] mapped to [0, 1], one channel alone as grey
// (render_passes::TextureInspectPass). inspect2D reads a 2D view, inspectArray one layer of an array view.

struct PushConstants
{
    bindless::StorageImageDescriptor output; // "Inspect"
    bindless::SampledImageDescriptor source; // Every mip and layer
    uint mip;
    uint layer;                              // inspectArray only
    uint channels;                           // Bits: 1 red, 2 green, 4 blue, 8 alpha (render_passes::InspectChannels)
    float rangeMin;
    float rangeMax;
}

[[vk::push_constant]] ConstantBuffer<PushConstants> push;

// The source texel nearest the middle of the output's pixel 'pixel', in a source of 'sourceSize' texels
func sourceTexel(uint2 pixel, uint2 outputSize, uint2 sourceSize) -> int2
{
    let position = (float2(pixel) + 0.5) * float2(sourceSize) / float2(outputSize);
    return int2(min(uint2(position), sourceSize - 1));
}

// What 'value' shows as
func shown(float4 value) -> float4
{
    let width = push.rangeMax - push.rangeMin;
    let mapped = width > 0.0 ? saturate((value - push.rangeMin) / width) : float4(value > push.rangeMin);
    let picked = (uint4(1, 2, 4, 8) & push.channels) != 0;
    if (countbits(push.channels & 15) == 1)
    {
        let grey = dot(mapped, float4(picked));
        return float4(grey, grey, grey, 1.0);
    }
    return float4(mapped.rgb * float3(picked.rgb), 1.0);
}

[shader("compute")]
[numthreads(16, 16, 1)]
func inspect2D(uint3 dispatchID: SV_DispatchThreadID)
{
    let output = bindless::storage2D(push.output);
    uint2 outputSize;
    output.GetDimensions(outputSize.x, outputSize.y);
    if (any(dispatchID.xy >= outputSize))
        return;

    let source = bindless::texture2D(push.source);
    uint2 sourceSize;
    uint mipCount;
    source.GetDimensions(push.mip, sourceSize.x, sourceSize.y, mipCount);
    let texel = sourceTexel(dispatchID.xy, outputSize, sourceSize);
    output[dispatchID.xy] = shown(source.Load(int3(texel, int(push.mip))));
}

[shader("compute")]
[numthreads(16, 16, 1)]
func inspectArray(uint3 dispatchID: SV_DispatchThreadID)
{
    let output = bindless::storage2D(push.output);
    uint2 outputSize;
    output.GetDimensions(outputSize.x, outputSize.y);
    if (any(dispatchID.xy >= outputSize))
        return;

    let source = bindless::texture2DArray(push.source);
    uint2 sourceSize;
    uint layerCount;
    uint mipCount;
    source.GetDimensions(push.mip, sourceSize.x, sourceSize.y, layerCount, mipCount);
    let texel = sourceTexel(dispatchID.xy, outputSize, sourceSize);
    output[dispatchID.xy] = shown(source.Load(int4(texel, int(push.layer), int(push.mip))));
}
