import modules.bindless;

// Bloom, step 3: back up to mip 0, each mip blends in a 3x3 tent-filtered upsample of the one below, which already
// averages every mip under it. Mip 0 ends as the plain average of all mips.

struct PushConstants
{
    bindless::StorageImageDescriptor output; // Mip n, read and rewritten
    bindless::TextureDescriptor input;       // Mip n + 1, clamped
    float filterScale;
    float share; // Of mip n + 1 in the result (render_passes::detail::bloomUpsampleShare)
}

[[vk::push_constant]] ConstantBuffer<PushConstants> push;

[shader("compute")]
[numthreads(16, 16, 1)]
func main(uint3 dispatchID: SV_DispatchThreadID)
{
    let outputImage = bindless::storage2D(push.output);
    uint2 outputSize;
    outputImage.GetDimensions(outputSize.x, outputSize.y);
    if (any(dispatchID.xy >= outputSize))
        return;

    float2 texelSize = 1.0 / float2(outputSize);
    float2 uv = (float2(dispatchID.xy) + 0.5) * texelSize;
    float2 step = texelSize * push.filterScale;

    // Take 9 samples around the current texel (e)
    // a - b - c
    // d - e - f
    // g - h - i
    let input = push.input;
    float3 a = input.sampleLevel(float2(uv.x - step.x, uv.y - step.y), 0).rgb;
    float3 b = input.sampleLevel(float2(uv.x,          uv.y - step.y), 0).rgb;
    float3 c = input.sampleLevel(float2(uv.x + step.x, uv.y - step.y), 0).rgb;
    float3 d = input.sampleLevel(float2(uv.x - step.x, uv.y), 0).rgb;
    float3 e = input.sampleLevel(float2(uv.x,          uv.y), 0).rgb;
    float3 f = input.sampleLevel(float2(uv.x + step.x, uv.y), 0).rgb;
    float3 g = input.sampleLevel(float2(uv.x - step.x, uv.y + step.y), 0).rgb;
    float3 h = input.sampleLevel(float2(uv.x,          uv.y + step.y), 0).rgb;
    float3 i = input.sampleLevel(float2(uv.x + step.x, uv.y + step.y), 0).rgb;

    // Apply 3x3 gaussian filter weights
    //        | 1 2 1 |
    // 1/16 * | 2 4 2 |
    //        | 1 2 1 |
    float3 below = (a + c + g + i) * 0.0625 + (b + d + f + h) * 0.125 + e * 0.25;
    float3 own = outputImage[dispatchID.xy].rgb;
    outputImage[dispatchID.xy] = float4(lerp(own, below, push.share), 1.0);
}
