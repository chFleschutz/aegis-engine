import modules.bindless;
import modules.depth;
import modules.fog;
import modules.lighting;

// Draws the environment cube behind everything: depth is forced to the far plane's and tested nearer-or-equal against
// the G-buffer depth, so only pixels no geometry covered receive the sky. The sky is seen through the view's fog at the
// far plane's distance along each direction, so the horizon fades into the fog as distant geometry does.

struct PushConstants
{
    float4x4 viewProjection; // Rotation only: the sky never moves with the camera
    bindless::TextureDescriptor skybox;
    lighting::Lighting* lighting; // The view's, for its fog
}

[[vk::push_constant]] ConstantBuffer<PushConstants> push;

// A unit cube, 12 triangles wound to face inwards (front faces culled).
static const float3 CORNERS[8] = {
    float3(-1.0, -1.0, -1.0), float3( 1.0, -1.0, -1.0), float3( 1.0,  1.0, -1.0), float3(-1.0,  1.0, -1.0),
    float3(-1.0, -1.0,  1.0), float3( 1.0, -1.0,  1.0), float3( 1.0,  1.0,  1.0), float3(-1.0,  1.0,  1.0),
};
static const uint INDICES[36] = {
    0, 3, 2, 2, 1, 0,
    1, 2, 5, 5, 2, 6,
    4, 5, 6, 6, 7, 4,
    0, 4, 7, 7, 3, 0,
    2, 3, 7, 7, 6, 2,
    5, 4, 0, 0, 1, 5,
};

struct VSOut
{
    float4 position : SV_Position;
    [vk::location(0)] float3 localPos;
}

[shader("vertex")]
func vertexMain(uint vertexID : SV_VertexID, out VSOut output)
{
    let position = CORNERS[INDICES[vertexID]];
    float4 clipPos = mul(push.viewProjection, float4(position, 1.0));
    output.position = float4(clipPos.xy, depth::FAR * clipPos.w, clipPos.w); // On the far plane after the divide by w
    output.localPos = position;
}

[shader("fragment")]
func fragmentMain(VSOut input, out float4 color : SV_Target)
{
    // The cube's axes are the world's: localPos is the direction from the camera
    let lighting = push.lighting;
    let skyPosition = lighting->cameraPosition.xyz + normalize(input.localPos) * lighting->fog.skyDistance;
    color = float4(fog::apply(push.skybox.sampleCube(input.localPos).rgb, skyPosition, lighting), 1.0);
}
