import modules.bindless;
import modules.common;
import modules.depth;

// The debug-line pass (render_passes::DebugLinePass): world-space segments drawn onto a view's "Final" as screen-facing
// quads a fixed number of pixels wide, one instance per segment, through the view's unjittered camera. Each fragment
// compares its depth with the view's "Depth" and draws dimmed where the geometry hides it. Blended with premultiplied
// alpha. The structs mirror render_passes::DebugLines::Segment and DebugLineConstants (aegis/render_passes/gpu_types.cppm).

struct Segment
{
    float3 from;
    float3 to;
    float4 color; // Linear, straight alpha
}

struct PushConstants
{
    Segment* segments;
    common::Camera* camera;
    bindless::SampledImageDescriptor depth;
    float2 viewSize;   // Pixels
    float width;       // Pixels
    float hiddenAlpha; // The share of its alpha a hidden fragment keeps
    float depthBias;   // A fraction of the view depth a fragment may lie behind "Depth" and still count as shown
    uint encodeSrgb;
}

[[vk::push_constant]] ConstantBuffer<PushConstants> push;

// The corners of a segment's quad: x picks the end (0 'from', 1 'to'), y the side of the line (-1 or 1)
static const float2 CORNERS[6] = {
    float2(0.0, -1.0),
    float2(1.0, -1.0),
    float2(0.0,  1.0),
    float2(0.0,  1.0),
    float2(1.0, -1.0),
    float2(1.0,  1.0),
};

// How far past the line's half width the quad reaches, in pixels, for its edge to fade out
static const float EDGE_FALLOFF = 1.0;

struct VSOut
{
    float4 position : SV_Position;
    [vk::location(0)] float viewDepth; // Along the camera's axis
    [vk::location(1)] noperspective float across; // Pixels from the line's center, across it: linear on screen
    [vk::location(2)] nointerpolation float4 color;
}

[shader("vertex")]
func vertexMain(uint vertexID : SV_VertexID, uint instanceID : SV_InstanceID, out VSOut output)
{
    let segment = push.segments[instanceID];
    let corner = CORNERS[vertexID];
    output.color = segment.color;

    var viewA = mul(push.camera->view, float4(segment.from, 1.0));
    var viewB = mul(push.camera->view, float4(segment.to, 1.0));
    var clipA = mul(push.camera->projection, viewA);
    var clipB = mul(push.camera->projection, viewB);

    // Cut the segment at the near plane: an end behind it has no place on screen to widen the line from
    let distanceA = depth::nearPlaneDistance(clipA);
    let distanceB = depth::nearPlaneDistance(clipB);
    if (distanceA < 0.0 && distanceB < 0.0)
    {
        output.position = float4(2.0, 2.0, 2.0, 1.0); // Every corner on one point outside the view: nothing draws
        output.viewDepth = 0.0;
        output.across = 0.0;
        return;
    }
    if (distanceA < 0.0)
    {
        let t = distanceA / (distanceA - distanceB);
        viewA = lerp(viewA, viewB, t);
        clipA = lerp(clipA, clipB, t);
    }
    else if (distanceB < 0.0)
    {
        let t = distanceB / (distanceB - distanceA);
        viewB = lerp(viewB, viewA, t);
        clipB = lerp(clipB, clipA, t);
    }

    // The line's direction and its normal in pixels; a segment seen end on widens along x
    let pixelA = clipA.xy / clipA.w * 0.5 * push.viewSize;
    let pixelB = clipB.xy / clipB.w * 0.5 * push.viewSize;
    let delta = pixelB - pixelA;
    let span = length(delta);
    let direction = span > 1e-4 ? delta / span : float2(1.0, 0.0);
    let normal = float2(-direction.y, direction.x);

    // Widened across the line and lengthened past each end by the half width, so the corners of a box close
    let halfWidth = push.width * 0.5 + EDGE_FALLOFF;
    let end = corner.x == 0.0 ? clipA : clipB;
    let along = corner.x == 0.0 ? -1.0 : 1.0;
    let offset = (normal * corner.y + direction * along) * halfWidth;
    // Pixels to normalized device coordinates (2 across the view), then to clip space at the end's w
    output.position = float4(end.xy + offset * 2.0 / push.viewSize * end.w, end.z, end.w);
    output.viewDepth = -(corner.x == 0.0 ? viewA.z : viewB.z);
    output.across = corner.y * halfWidth;
}

// Linear to sRGB, for a target that holds encoded values.
func encodeSrgb(float3 value) -> float3
{
    let c = saturate(value);
    return select(c <= 0.0031308, c * 12.92, 1.055 * pow(c, 1.0 / 2.4) - 0.055);
}

[shader("fragment")]
func fragmentMain(VSOut input, out float4 color : SV_Target)
{
    // The line's coverage of the pixel: whole within its half width, fading out over the pixel past it
    let coverage = saturate(push.width * 0.5 + 0.5 - abs(input.across));
    if (coverage <= 0.0)
        discard;

    // The view's depth at this pixel as a view depth, through the jittered projection it was drawn with
    let pixel = int2(input.position.xy);
    let sceneDepth = bindless::texture2D(push.depth).Load(int3(pixel, 0)).r;
    let uv = input.position.xy / push.viewSize;
    let sceneViewDepth = -depth::viewPositionFromDepth(uv, sceneDepth, push.camera->inverseJitteredProjection).z;
    let hidden = input.viewDepth > sceneViewDepth * (1.0 + push.depthBias);

    let alpha = input.color.a * coverage * (hidden ? push.hiddenAlpha : 1.0);
    let rgb = push.encodeSrgb != 0 ? encodeSrgb(input.color.rgb) : input.color.rgb;
    color = float4(rgb * alpha, alpha);
}
