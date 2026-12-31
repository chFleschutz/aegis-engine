module color_space;

// A color's Rec. 709 luminance and the sRGB transfer functions, written once, so every shader weighs and encodes alike:
// the debug lines and the UI canvas encode what they blend onto a "Final" that holds encoded values, so does the editor
// UI's ui/linear_image.slang onto its target, and post_process.slang encodes for its color lookup table.

namespace colorSpace
{
    /// The Rec. 709 luminance of 'color'.
    public func luminance(float3 color) -> float
    {
        return dot(color, float3(0.2126, 0.7152, 0.0722));
    }

    /// Linear to sRGB: the piecewise transfer function of 'value', clamped to 0 to 1.
    public func encodeSrgb(float3 value) -> float3
    {
        let c = saturate(value);
        return select(c <= 0.0031308, c * 12.92, 1.055 * pow(c, 1.0 / 2.4) - 0.055);
    }

    /// sRGB to linear: the inverse of encodeSrgb.
    public func decodeSrgb(float3 value) -> float3
    {
        let c = saturate(value);
        return select(c <= 0.04045, c / 12.92, pow((c + 0.055) / 1.055, 2.4));
    }
}
