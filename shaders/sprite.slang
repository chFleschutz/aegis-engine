import modules.bindless;
import modules.common;
import modules.fog;
import modules.lighting;

// Sprites (render_passes::SpriteRenderSystem): textured, unlit quads turned to the camera, one instance each, blended
// into the scene color after lighting in the order of the buffer, seen through the view's fog. One pipeline draws every
// blend: the fragment stage outputs premultiplied alpha, with an alpha of 0 for an additive sprite. The structs mirror
// render_passes::SpriteData and SpriteConstants (aegis/render_passes/gpu_types.cppm).

// render_passes::SpriteBlend
static const uint BLEND_ALPHA = 0;
static const uint BLEND_ADDITIVE = 1;
static const uint BLEND_PREMULTIPLIED = 2;

struct Sprite
{
    float3 position;
    float3 axis; // Zero: facing the camera
    float2 size;
    float4 color;
    float4 uvRect; // Offset, scale
    bindless::TextureDescriptor texture;
    uint textured;
    uint blend;
}

struct PushConstants
{
    Sprite* sprites;
    common::Camera* camera;
    lighting::Lighting* lighting; // The view's, for its fog
}

[[vk::push_constant]] ConstantBuffer<PushConstants> push;

// The quad's corners as two triangles: x to its right, y to its top (render_passes::detail::spriteCorners has the four)
static const float2 CORNERS[6] = {
    float2(-0.5, -0.5),
    float2( 0.5, -0.5),
    float2(-0.5,  0.5),
    float2(-0.5,  0.5),
    float2( 0.5, -0.5),
    float2( 0.5,  0.5),
};

// Below this share of the distance to the camera, a beam is seen end on and has no width (spriteCorners)
static const float END_ON_EPSILON = 1e-6;

struct VSOut
{
    float4 position : SV_Position;
    [vk::location(0)] float3 worldPosition;
    [vk::location(1)] float2 uv;
    [vk::location(2)] nointerpolation uint sprite;
}

[shader("vertex")]
func vertexMain(uint vertexID : SV_VertexID, uint instanceID : SV_InstanceID, out VSOut output)
{
    let sprite = push.sprites[instanceID];
    let camera = push.camera;
    let corner = CORNERS[vertexID];

    float3 right = camera->view[0].xyz;
    float3 up = camera->view[1].xyz;
    if (any(sprite.axis != 0.0))
    {
        let toCamera = camera->position - sprite.position;
        let side = cross(sprite.axis, toCamera);
        let sideLength = length(side);
        up = sprite.axis;
        right = sideLength > END_ON_EPSILON * length(toCamera) ? side / sideLength : float3(0.0);
    }

    output.worldPosition = sprite.position + right * (corner.x * sprite.size.x) + up * (corner.y * sprite.size.y);
    output.position = mul(camera->jitteredViewProjection, float4(output.worldPosition, 1.0));
    output.uv = sprite.uvRect.xy + float2(corner.x + 0.5, 0.5 - corner.y) * sprite.uvRect.zw;
    output.sprite = instanceID;
}

[shader("fragment")]
func fragmentMain(VSOut input, out float4 color : SV_Target)
{
    let sprite = push.sprites[input.sprite];
    float4 texel = sprite.color;
    if (sprite.textured != 0)
        texel *= sprite.texture.sample(input.uv);

    float4 premultiplied = float4(texel.rgb * texel.a, texel.a); // BLEND_ALPHA
    if (sprite.blend == BLEND_ADDITIVE)
        premultiplied.a = 0.0;
    else if (sprite.blend == BLEND_PREMULTIPLIED)
        premultiplied = texel;
    color = fog::applyPremultiplied(premultiplied, input.worldPosition, push.lighting);
}
