import modules.bindless;
import modules.color_space;

// An image of linear colors in the ImGui UI (aegis::Presentation::drawLinearImage): one quad, its colors sRGB encoded
// for the UI's target, which holds encoded values, and blended with straight alpha as ImGui blends its own draws.

// Mirrored by render_passes::LinearImageConstants.
struct PushConstants
{
    float4 rect; // Left, top, right and bottom in normalized device coordinates
    bindless::SampledImageDescriptor image;
    bindless::SamplerDescriptor sampler;
}

[[vk::push_constant]] ConstantBuffer<PushConstants> push;

// The corners of the quad's two triangles, as fractions of it
static const float2 CORNERS[6] = {
    float2(0.0, 0.0),
    float2(1.0, 0.0),
    float2(0.0, 1.0),
    float2(0.0, 1.0),
    float2(1.0, 0.0),
    float2(1.0, 1.0),
};

struct VSOut
{
    float4 position : SV_Position;
    [vk::location(0)] float2 uv;
}

[shader("vertex")]
func vertexMain(uint vertexID : SV_VertexID, out VSOut output)
{
    let corner = CORNERS[vertexID];
    output.position = float4(lerp(push.rect.xy, push.rect.zw, corner), 0.0, 1.0);
    output.uv = corner;
}

[shader("fragment")]
func fragmentMain(VSOut input, out float4 color : SV_Target)
{
    let sampled = bindless::texture2D(push.image).Sample(bindless::sampler(push.sampler), input.uv);
    color = float4(colorSpace::encodeSrgb(sampled.rgb), sampled.a);
}
