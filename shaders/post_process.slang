import modules.bindless;

// HDR color ("TemporalColor", + bloom) -> exposed, color graded, tone mapped, looked up in the color lookup table,
// gamma corrected final image. A lighting view mode's channel (viewChannel) skips bloom, exposure, grading, tone mapping
// and the lookup table: only gamma.

// The color grading steps (render_passes::ColorGradingSteps): each runs only while its settings differ from neutral,
// so a frame without grading stays as it was
static const uint GRADE_WHITE_BALANCE = 1 << 0;
static const uint GRADE_CONTRAST = 1 << 1;
static const uint GRADE_SATURATION = 1 << 2;
static const uint GRADE_VIGNETTE = 1 << 3;
static const uint GRADE_COLOR_LUT = 1 << 4; // After tone mapping, unlike the others

static const float MIDDLE_GREY = 0.18; // render_passes::middleGrey: the contrast's pivot

struct PushConstants
{
    bindless::StorageImageDescriptor final;
    bindless::StorageImageDescriptor color;
    bindless::StorageImageDescriptor bloom; // Without a bloom pass: color, with bloomIntensity 0
    int toneMappingMode;
    float bloomIntensity;
    float exposure; // Unless autoExposure
    float gamma;
    bindless::StorageImageDescriptor exposureImage; // "Exposure": auto exposure's multiplier in texel (0, 0)
    uint autoExposure;
    uint viewChannel; // 1: 'color' is a lighting view mode's channel: no bloom, exposure, grading or tone mapping
    // Color grading, in linear HDR between exposure and tone mapping: the GRADE_* steps in 'grading' only
    float3x3 whiteBalance; // The white balance with the color filter folded in (render_passes::whiteBalance)
    float contrast;        // In log2 around MIDDLE_GREY
    float saturation;      // Around the luminance
    float vignetteIntensity;
    float vignetteSmoothness;
    uint grading;
    // The color lookup table, after tone mapping (GRADE_COLOR_LUT): an N×N×N table in an N²×N image, N slices side by
    // side, red across a slice, green down it and blue picking the slice; its values as stored (UNORM), sRGB encoded
    bindless::TextureDescriptor colorLut;
    uint colorLutSize; // N
    float colorLutIntensity;
}

[[vk::push_constant]] ConstantBuffer<PushConstants> push;

func luminance(float3 color) -> float
{
    return dot(color, float3(0.2126, 0.7152, 0.0722));
}

// 'color' graded by push's steps; 'pixel' and 'size' place the vignette
func grade(float3 color, uint2 pixel, uint2 size) -> float3
{
    // A saturated color can leave the white balance below 0 in a channel, which tone mapping and gamma can't take
    if ((push.grading & GRADE_WHITE_BALANCE) != 0)
        color = max(mul(push.whiteBalance, color), float3(0.0));
    if ((push.grading & GRADE_CONTRAST) != 0)
    {
        // Each channel's distance from middle grey in stops, scaled; black stays black unless contrast is 0
        let stops = log2(max(color, float3(1e-10)) / MIDDLE_GREY);
        color = MIDDLE_GREY * exp2(stops * push.contrast);
    }
    if ((push.grading & GRADE_SATURATION) != 0)
    {
        let grey = luminance(color);
        color = max(grey + (color - grey) * push.saturation, float3(0.0));
    }
    if ((push.grading & GRADE_VIGNETTE) != 0)
    {
        // The distance from the image's center in units of half its shorter side, so the vignette is round whatever
        // the aspect ratio: 1 touches the nearer edges, the corners lie further out
        let offset = (float2(pixel) + 0.5 - float2(size) * 0.5) / (0.5 * float(min(size.x, size.y)));
        let r = length(offset);
        let smoothness = max(push.vignetteSmoothness, 0.01); // A file may hold 0, where smoothstep has no edge
        color *= 1.0 - push.vignetteIntensity * smoothstep(1.0 - smoothness, 1.0 + smoothness, r);
    }
    return color;
}

func toneMapReinhard(float3 color) -> float3
{
    return color / (color + float3(1.0));
}

func toneMapACES(float3 color) -> float3
{
    const float A = 2.51;
    const float B = 0.03;
    const float C = 2.43;
    const float D = 0.59;
    const float E = 0.14;
    return clamp((color * (A * color + B)) / (color * (C * color + D) + E), 0.0, 1.0);
}

func applyToneMapping(float3 color) -> float3
{
    switch (push.toneMappingMode)
    {
    case 0: return toneMapReinhard(color);
    case 1: return toneMapACES(color);
    default: return color;
    }
}

func encodeSrgb(float3 value) -> float3
{
    let c = saturate(value);
    return select(c <= 0.0031308, c * 12.92, 1.055 * pow(c, 1.0 / 2.4) - 0.055);
}

func decodeSrgb(float3 value) -> float3
{
    let c = saturate(value);
    return select(c <= 0.04045, c / 12.92, pow((c + 0.055) / 1.055, 2.4));
}

// 'color', tone mapped (0 to 1, linear), through the color lookup table: looked up and lerped by its intensity sRGB
// encoded, as the table was graded in an image editor, then decoded back to linear
func applyColorLut(float3 color) -> float3
{
    let encoded = encodeSrgb(color);
    let n = float(push.colorLutSize);
    // Red and green in the slice at texel centers, filtered linearly between them, so the neutral table maps each
    // color to itself; the two nearest slices along blue lerped
    let slice = encoded.b * (n - 1.0);
    let first = min(floor(slice), n - 2.0);
    let along = slice - first;
    let u = (encoded.r * (n - 1.0) + 0.5) / (n * n);
    let v = (encoded.g * (n - 1.0) + 0.5) / n;
    let lower = push.colorLut.sampleLevel(float2(u + first / n, v), 0.0).rgb;
    let upper = push.colorLut.sampleLevel(float2(u + (first + 1.0) / n, v), 0.0).rgb;
    return decodeSrgb(lerp(encoded, lerp(lower, upper, along), push.colorLutIntensity));
}

[shader("compute")]
[numthreads(16, 16, 1)]
func main(uint3 dispatchID: SV_DispatchThreadID)
{
    let finalMap = bindless::storage2D(push.final);
    uint2 size;
    finalMap.GetDimensions(size.x, size.y);
    if (any(dispatchID.xy >= size))
        return;

    float3 sceneColor = bindless::storage2D(push.color)[dispatchID.xy].rgb;
    float3 bloomColor = bindless::storage2D(push.bloom)[dispatchID.xy].rgb;

    float3 color = sceneColor;
    if (push.viewChannel == 0)
    {
        color += push.bloomIntensity * bloomColor;
        let exposure = push.autoExposure != 0 ? bindless::storage2D(push.exposureImage)[uint2(0, 0)].r : push.exposure;
        color = applyToneMapping(grade(color * exposure, dispatchID.xy, size));
        if ((push.grading & GRADE_COLOR_LUT) != 0)
            color = applyColorLut(color);
    }
    // Only what displays it right on the target: gamma, unless the target encodes by itself
    color = pow(color, float3(1.0 / push.gamma));
    finalMap[dispatchID.xy] = float4(color, 1.0);
}
