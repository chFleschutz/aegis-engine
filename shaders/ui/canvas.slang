import modules.bindless;

// The canvas pass (aegis::ui::CanvasPass): a view's UI as instanced quads in pixels, blended with premultiplied alpha
// over its "Final". Each quad is a flat style box (a rounded rectangle with a border and a shadow), a texture cut into
// nine slices, or an SDF glyph. The structs mirror aegis/ui/render/gpu_types.cppm.

static const uint KIND_FLAT = 0;
static const uint KIND_TEXTURE = 1;
static const uint KIND_GLYPH = 2;

struct CanvasQuad
{
    float2 position;
    float2 size;
    float4 color;       // Flat: fill. Texture: tint. Glyph: text.
    float4 secondColor; // Flat: border. Glyph: outline.
    float4 shadowColor;
    float4 corners;     // Flat: radii, clockwise from the top left. Texture: slice margins on screen (l, t, r, b).
    float4 uv;          // Texture: slice margins as fractions (l, t, r, b). Glyph: atlas uv (l, t, r, b).
    float2 shadowOffset;
    float borderWidth;  // Flat: border. Glyph: outline.
    float shadowSize;
    uint kind;
    bindless::SampledImageDescriptor image;
}

struct PushConstants
{
    CanvasQuad* quads; // The draw's first quad
    float2 viewSize;
    bindless::SamplerDescriptor sampler;
    uint encodeSrgb;
}

[[vk::push_constant]] ConstantBuffer<PushConstants> push;

// The corners of one quad's two triangles, as fractions of it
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
    [vk::location(0)] float2 local; // Flat: pixels from the rectangle's centre
    [vk::location(1)] float2 uv;
    [vk::location(2)] nointerpolation uint quad;
}

// Edge 'index' (0 to 3) of a nine-slice cut: the start, the two cuts and the end.
func sliceEdge(float start, float length, float first, float second, uint index) -> float
{
    switch (index)
    {
    case 0: return start;
    case 1: return start + first;
    case 2: return start + length - second;
    default: return start + length;
    }
}

[shader("vertex")]
func vertexMain(uint vertexID : SV_VertexID, uint instanceID : SV_InstanceID, out VSOut output)
{
    let quad = push.quads[instanceID];
    let slice = vertexID / 6;
    let corner = CORNERS[vertexID % 6];
    output.quad = instanceID;
    output.local = float2(0.0);
    output.uv = float2(0.0);

    // A texture is drawn with nine slices (54 vertices), the other kinds with one quad (6; detail::verticesPerQuad), and
    // no draw mixes them. Should one, a quad of another kind collapses its other slices onto one point, which draws nothing.
    if (quad.kind != KIND_TEXTURE && slice != 0)
    {
        output.position = float4(0.0, 0.0, 0.0, 1.0);
        return;
    }

    float2 pixel;
    if (quad.kind == KIND_FLAT)
    {
        // Room for the antialiased edge, and for the shadow's blur and offset.
        float reach = 1.0;
        if (quad.shadowColor.a > 0.0)
            reach += quad.shadowSize + max(abs(quad.shadowOffset.x), abs(quad.shadowOffset.y));
        pixel = quad.position - reach + corner * (quad.size + 2.0 * reach);
        output.local = pixel - (quad.position + 0.5 * quad.size);
    }
    else if (quad.kind == KIND_TEXTURE)
    {
        let column = slice % 3;
        let row = slice / 3;
        let edge = uint2(column, row) + uint2(corner);
        pixel = float2(sliceEdge(quad.position.x, quad.size.x, quad.corners.x, quad.corners.z, edge.x),
            sliceEdge(quad.position.y, quad.size.y, quad.corners.y, quad.corners.w, edge.y));
        output.uv = float2(sliceEdge(0.0, 1.0, quad.uv.x, quad.uv.z, edge.x), sliceEdge(0.0, 1.0, quad.uv.y, quad.uv.w, edge.y));
    }
    else
    {
        pixel = quad.position + corner * quad.size;
        output.uv = lerp(quad.uv.xy, quad.uv.zw, corner);
    }
    output.position = float4(pixel / push.viewSize * 2.0 - 1.0, 0.0, 1.0);
}

// Linear to sRGB, for a target that holds encoded values.
func encodeSrgb(float3 value) -> float3
{
    let c = saturate(value);
    return select(c <= 0.0031308, c * 12.92, 1.055 * pow(c, 1.0 / 2.4) - 0.055);
}

// A linear color, straight alpha, as the target takes it: encoded if it holds encoded values, and premultiplied.
func toTarget(float4 color) -> float4
{
    let rgb = push.encodeSrgb != 0 ? encodeSrgb(color.rgb) : color.rgb;
    return float4(rgb * color.a, color.a);
}

// The signed distance (negative inside) from 'p' to a rectangle of half size 'halfSize' around the origin, its corners
// rounded by 'radii' (clockwise from the top left, y down).
func roundedRectDistance(float2 p, float2 halfSize, float4 radii) -> float
{
    float radius = p.y < 0.0 ? (p.x < 0.0 ? radii.x : radii.y) : (p.x < 0.0 ? radii.w : radii.z);
    radius = clamp(radius, 0.0, min(halfSize.x, halfSize.y));
    let q = abs(p) - halfSize + radius;
    return min(max(q.x, q.y), 0.0) + length(max(q, 0.0)) - radius;
}

func flatBox(CanvasQuad quad, float2 p) -> float4
{
    let halfSize = 0.5 * quad.size;
    let dist = roundedRectDistance(p, halfSize, quad.corners);
    // A pixel is one unit, so half a unit either side of the edge antialiases it.
    let coverage = saturate(0.5 - dist);
    float4 box = toTarget(quad.color);
    if (quad.borderWidth > 0.0)
    {
        // The border fills what lies outside the shape moved in by its width.
        let border = saturate(0.5 + dist + quad.borderWidth);
        box = lerp(box, toTarget(quad.secondColor), border);
    }
    box *= coverage;

    if (quad.shadowColor.a <= 0.0)
        return box;
    // The shape's distance through a ramp as wide as the blur: a cheap stand-in for a Gaussian.
    let blur = max(quad.shadowSize, 1.0);
    let shadowDist = roundedRectDistance(p - quad.shadowOffset, halfSize, quad.corners);
    let shadow = toTarget(float4(quad.shadowColor.rgb, quad.shadowColor.a * (1.0 - smoothstep(-blur, blur, shadowDist))));
    return box + shadow * (1.0 - box.a);
}

func glyph(CanvasQuad quad, float2 uv) -> float4
{
    let field = bindless::texture2D(quad.image).Sample(bindless::sampler(push.sampler), uv).r;
    // The field is 0.5 at the edge; its screen-space derivative turns it into pixels at any size.
    let pixelsPerUnit = 1.0 / max(length(float2(ddx(field), ddy(field))), 1e-5);
    let dist = (field - 0.5) * pixelsPerUnit; // Pixels, positive inside
    let text = toTarget(quad.color) * saturate(dist + 0.5);
    if (quad.borderWidth <= 0.0)
        return text;
    let outline = toTarget(quad.secondColor) * saturate(dist + quad.borderWidth + 0.5);
    return text + outline * (1.0 - text.a);
}

[shader("fragment")]
func fragmentMain(VSOut input, out float4 color : SV_Target)
{
    let quad = push.quads[input.quad];
    if (quad.kind == KIND_FLAT)
        color = flatBox(quad, input.local);
    else if (quad.kind == KIND_TEXTURE)
        color = toTarget(bindless::texture2D(quad.image).Sample(bindless::sampler(push.sampler), input.uv) * quad.color);
    else
        color = glyph(quad, input.uv);
}
