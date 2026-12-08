export module aegis.ui.render:gpu_types;
import std;
import aegis.math;
import aegis.rhi;

// The C++ twins of shaders/ui/canvas.slang's structs, member for member in scalar layout (shaders/modules/README.md).
// Their sizes and offsets are pinned in tests/ui_render/gpu_types.test.cpp. Change them together.
export namespace aegis::ui
{
// What a canvas quad draws (CanvasQuad::kind).
enum class CanvasQuadKind : std::uint32_t
{
    Flat = 0,    // A flat style box: a rounded rectangle with a fill, a border and a shadow
    Texture = 1, // A texture cut into nine slices; a plain texture has margins of 0
    Glyph = 2,   // A glyph's distance field in its font's atlas
};

// One instanced quad of the canvas pass, in the view's pixels (y down). The fields a kind doesn't name are 0.
struct CanvasQuad
{
    // The rectangle's top left and size. A flat box's shadow and antialiased edge reach past it.
    math::Float2 position;
    math::Float2 size;
    // Flat: the fill. Texture: the tint. Glyph: the text's color. Linear.
    math::Float4 color;
    // Flat: the border's color. Glyph: the outline's color. Linear.
    math::Float4 secondColor;
    // Flat: the shadow's color, linear.
    math::Float4 shadowColor;
    // Flat: the corner radii, clockwise from the top left. Texture: the slice margins in pixels on screen (left, top,
    // right, bottom).
    math::Float4 corners;
    // Texture: the slice margins as fractions of the texture (left, top, right, bottom). Glyph: the rectangle in the
    // atlas as uv (left, top, right, bottom).
    math::Float4 uv;
    // Flat: how far the shadow moves.
    math::Float2 shadowOffset;
    // Flat: the border's width. Glyph: the outline's width.
    float borderWidth{ 0.0f };
    // Flat: how far the shadow blurs.
    float shadowSize{ 0.0f };
    CanvasQuadKind kind{ CanvasQuadKind::Flat };
    // Texture: the texture's image. Glyph: the atlas's image.
    rhi::SampledImageDescriptor image{ 0 };
};

// canvas.slang's push constants: one draw of quads, all under one scissor rectangle.
struct CanvasConstants
{
    // The draw's first quad (CanvasQuad), read by the instance index
    rhi::DeviceAddress quads{ 0 };
    // The view's extent in pixels, which positions map to clip space by
    math::Float2 viewSize;
    // Linear, clamped to the edge: for textures and glyphs alike
    rhi::SamplerDescriptor sampler{ 0 };
    // 1 when the target holds encoded values ("Final" without an sRGB frame target): colors are encoded to sRGB
    // before blending. 0 when it stays linear.
    std::uint32_t encodeSrgb{ 0 };
};
}
