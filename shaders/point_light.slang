import modules.common;
import modules.constants;
import modules.fog;
import modules.lighting;

// Point lights as glowing billboards, alpha blended into the scene color after lighting, seen through the view's fog at
// their light's position.

static const float2 OFFSETS[6] = {
    float2(-1.0, -1.0),
    float2( 1.0, -1.0),
    float2(-1.0,  1.0),
    float2(-1.0,  1.0),
    float2( 1.0, -1.0),
    float2( 1.0,  1.0),
};

struct PushConstants
{
    float4 worldPosition;
    float4 color;
    float radius;
    common::Camera* camera;
    lighting::Lighting* lighting; // The view's, for its fog
}

[[vk::push_constant]] ConstantBuffer<PushConstants> push;

struct VSOut
{
    float4 position : SV_Position;
    [vk::location(0)] float2 fragOffset;
}

[shader("vertex")]
func vertexMain(uint vertexID : SV_VertexID, out VSOut output)
{
    output.fragOffset = OFFSETS[vertexID];
    float4 viewOffset = float4(output.fragOffset, 0.0, 0.0) * push.radius;
    float4 viewPosition = mul(push.camera->view, push.worldPosition);
    output.position = mul(push.camera->jitteredProjection, viewPosition + viewOffset);
}

[shader("fragment")]
func fragmentMain(VSOut input, out float4 color : SV_Target)
{
    float offsetDistance = dot(input.fragOffset, input.fragOffset);
    if (offsetDistance > 1.0)
        discard;

    float cosDistance = (cos(offsetDistance * constants::PI) + 1.0) * 0.5;
    color = float4(fog::apply(push.color.xyz + cosDistance, push.worldPosition.xyz, push.lighting), cosDistance);
}
