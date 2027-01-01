import modules.bindless;
import modules.color_space;
import modules.common;
import modules.depth;

// The ground-grid pass (render_passes::GroundGridPass): an endless grid on the plane Z = 0 with the X and Y axes, drawn onto
// a view's "Final" by one triangle over the whole view, through the view's unjittered camera. Each pixel's ray meets the
// plane, and the lines are computed there, so the grid has no border. Its spacing is a power of ten that follows how
// large a pixel is on the plane: the finest lines fade in and out as it changes, across the view and as the camera moves,
// so no spacing switches at once. Each fragment compares its depth with the view's "Depth" and draws dimmed where the
// geometry hides it. Blended with premultiplied alpha. The struct mirrors GroundGridConstants
// (aegis/render_passes/gpu_types.cppm).

struct PushConstants
{
    common::Camera* camera;
    bindless::SampledImageDescriptor depth;
    float2 viewSize; // Pixels
    // Linear, straight alpha
    float4 minorColor;
    float4 majorColor;
    float4 axisXColor;
    float4 axisYColor;
    float width;       // Pixels
    float hiddenAlpha; // The share of its alpha a hidden fragment keeps
    float depthBias;   // A fraction of the view depth a fragment may lie behind "Depth" and still count as shown
    uint encodeSrgb;
}

[[vk::push_constant]] ConstantBuffer<PushConstants> push;

// The spacings in meters. A table, as pow() is off by some bits, which would part the lines of two spacings far from the
// origin. The first is never shown: the second, the finest, is whole where the first would begin to fade in.
static const int SPACING_COUNT = 10;
static const float SPACINGS[SPACING_COUNT] = { 0.001, 0.01, 0.1, 1.0, 10.0, 100.0, 1000.0, 10000.0, 100000.0, 1000000.0 };
static const float FIRST_EXPONENT = -3.0;

// A spacing begins to fade in where its cells cover as many pixels as a square MIN_CELL_PIXELS wide, and is whole at
// WHOLE_CELL_PIXELS: at most ten times as wide, where the next finer one begins
static const float MIN_CELL_PIXELS = 8.0;
static const float WHOLE_CELL_PIXELS = 20.0;

// The sine of the angle between the ray and the plane below which the grid fades out, towards the horizon
static const float HORIZON_FADE = 0.06;
// The share of the way from the near to the far plane from which the grid fades out, rather than end at the far plane
static const float FAR_FADE = 0.5;

/// The part of a pixel's ray between the near and the far plane, relative to the camera's position, in world axes.
struct Ray
{
    float3 start;
    float3 extent; // From the near plane to the far one
}

// The ray of the point 'pixel' of the view. Both ends are linear in 'pixel'.
func rayAt(float2 pixel) -> Ray
{
    // Through the jittered projection, moved back by the jitter: the grid draws unjittered, as the debug lines do
    let uv = pixel / push.viewSize + push.camera->jitter * 0.5;
    let start = depth::viewPositionFromDepth(uv, depth::NEAR, push.camera->inverseJitteredProjection);
    let end = depth::viewPositionFromDepth(uv, depth::FAR, push.camera->inverseJitteredProjection);
    let view = push.camera->view;
    let rotation = float3x3(view[0].xyz, view[1].xyz, view[2].xyz);
    return { mul(start, rotation), mul(end - start, rotation) };
}

// How much a line covers the pixel 'pixels' pixels from its center: whole within its half width, fading out over the
// pixel past it (debug_lines.slang's edge).
func lineCoverage(float2 pixels) -> float2
{
    return saturate(push.width * 0.5 + 0.5 - pixels);
}

// How much the lines at the multiples of 'spacing' cover the pixel at 'camera' + 'offset' on the plane, 'footprint'
// meters large along X and Y.
func gridCoverage(float2 camera, float2 offset, float2 footprint, float spacing) -> float
{
    // The camera's place in its cell first, so 'offset' keeps its precision far from the origin
    let inCell = camera - spacing * round(camera / spacing) + offset;
    let distance = abs(inCell - spacing * round(inCell / spacing));
    let coverage = lineCoverage(distance / footprint);
    return max(coverage.x, coverage.y);
}

// A color as "Final" holds it, premultiplied.
func premultiplied(float4 color) -> float4
{
    return float4((push.encodeSrgb != 0 ? colorSpace::encodeSrgb(color.rgb) : color.rgb) * color.a, color.a);
}

[shader("vertex")]
func vertexMain(uint vertexID : SV_VertexID, out float4 position : SV_Position)
{
    // A triangle whose middle covers the view
    position = float4(vertexID == 1 ? 3.0 : -1.0, vertexID == 2 ? 3.0 : -1.0, depth::NEAR, 1.0);
}

[shader("fragment")]
func fragmentMain(float4 position : SV_Position, out float4 color : SV_Target)
{
    let ray = rayAt(position.xy);
    let camera = push.camera->position;

    // Where the ray meets the plane, as a share of the way from the near to the far plane
    if (abs(ray.extent.z) < 1e-6)
        discard;
    let t = -(camera.z + ray.start.z) / ray.extent.z;
    if (t <= 0.0 || t >= 1.0)
        discard;
    let sine = abs(ray.extent.z) / length(ray.extent);
    let fade = smoothstep(0.0, HORIZON_FADE, sine) * (1.0 - smoothstep(FAR_FADE, 1.0, t));
    let offset = ray.start + ray.extent * t;

    // How far that point moves on the plane from this pixel to the next one right and below: derived rather than taken from
    // the neighbors (ddx), which may not meet the plane
    let right = rayAt(position.xy + float2(1.0, 0.0));
    let below = rayAt(position.xy + float2(0.0, 1.0));
    let startX = right.start - ray.start;
    let startY = below.start - ray.start;
    let extentX = right.extent - ray.extent;
    let extentY = below.extent - ray.extent;
    let moveX = startX + extentX * t - ray.extent * ((startX.z + extentX.z * t) / ray.extent.z);
    let moveY = startY + extentY * t - ray.extent * ((startY.z + extentY.z * t) / ray.extent.z);
    let footprint = max(float2(length(float2(moveX.x, moveY.x)), length(float2(moveX.y, moveY.y))), 1e-9);

    // The finest spacing shown here, and how far it has faded in. It follows the pixel's area on the plane, which doesn't
    // change as the camera turns about Z: by its longer side, the lines would thin out too early where the view is shallow.
    let size = max(sqrt(abs(moveX.x * moveY.y - moveX.y * moveY.x)), 1e-9);
    let level = clamp(log2(size * MIN_CELL_PIXELS) / log2(10.0) - FIRST_EXPONENT, 0.0, float(SPACING_COUNT - 3));
    let finest = min(int(level) + 1, SPACING_COUNT - 3);
    let shown = smoothstep(0.0, log2(WHOLE_CELL_PIXELS / MIN_CELL_PIXELS) / log2(10.0), float(finest) - level);

    // As the finest spacing fades in, the next one turns from the minor to the major color; past that all lines are major.
    // The brightest wins where lines of several spacings meet, as a coarse line is also one of every finer spacing.
    let minor = premultiplied(push.minorColor);
    let major = premultiplied(push.majorColor);
    color = minor * shown * gridCoverage(camera.xy, offset.xy, footprint, SPACINGS[finest]);
    color = max(color, lerp(minor, major, shown) * gridCoverage(camera.xy, offset.xy, footprint, SPACINGS[finest + 1]));
    color = max(color, major * gridCoverage(camera.xy, offset.xy, footprint, SPACINGS[finest + 2]));

    // The axes over the grid's lines there: the X axis is where Y is 0
    let axes = lineCoverage(abs(camera.yx + offset.yx) / footprint.yx);
    color = lerp(color, premultiplied(push.axisXColor), axes.x);
    color = lerp(color, premultiplied(push.axisYColor), axes.y);

    // The view's depth at this pixel as a view depth, through the jittered projection it was drawn with
    let sceneDepth = bindless::texture2D(push.depth).Load(int3(int2(position.xy), 0)).r;
    let sceneViewDepth = -depth::viewPositionFromDepth(position.xy / push.viewSize, sceneDepth, push.camera->inverseJitteredProjection).z;
    let hidden = dot(offset, push.camera->forward) > sceneViewDepth * (1.0 + push.depthBias);
    color *= fade * (hidden ? push.hiddenAlpha : 1.0);
}
