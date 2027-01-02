module aegis.render_passes.scene;
import std;
import aegis.math;

namespace aegis::render_passes
{
namespace
{
constexpr std::uint32_t colorMax{ 1023 };
constexpr std::uint32_t mantissaMax{ 511 };
// The exponent a channel is scaled by: 2 to the power of the stored one minus this
constexpr int exponentBias{ 24 };

// 'value' within 0 to 'max', or 'neutral' if it is not finite
auto clampChannel(float value, float max, float neutral) -> float
{
    return std::isfinite(value) ? std::clamp(value, 0.0f, max) : neutral;
}
}

auto toInstanceTint(const math::Float3& color, const math::Float3& emissive) -> InstanceTint
{
    const auto packColor = [](float value) {
        return static_cast<std::uint32_t>(std::lround(clampChannel(value, 1.0f, 1.0f) * static_cast<float>(colorMax)));
    };
    InstanceTint tint{ .color = packColor(color.x) | packColor(color.y) << 10 | packColor(color.z) << 20, .emissive = 0 };

    const math::Float3 light{
        clampChannel(emissive.x, maxTintEmissive, 0.0f),
        clampChannel(emissive.y, maxTintEmissive, 0.0f),
        clampChannel(emissive.z, maxTintEmissive, 0.0f),
    };
    const float brightest = std::max({ light.x, light.y, light.z });
    if (brightest == 0.0f)
        return tint;
    // The smallest exponent the brightest channel fits its 9 bits with; rounding up may need the next one
    int brightestExponent{ 0 };
    (void)std::frexp(brightest, &brightestExponent);
    int exponent = std::max(brightestExponent + exponentBias - 9, 0);
    const auto mantissa = [&exponent](float value) {
        return static_cast<std::uint32_t>(std::lround(std::ldexp(value, exponentBias - exponent)));
    };
    if (mantissa(brightest) > mantissaMax)
        ++exponent;
    tint.emissive = mantissa(light.x) | mantissa(light.y) << 9 | mantissa(light.z) << 18 | static_cast<std::uint32_t>(exponent) << 27;
    return tint;
}

auto tintColor(InstanceTint tint) -> math::Float3
{
    const auto channel = [tint](std::uint32_t shift) {
        return static_cast<float>((tint.color >> shift) & colorMax) * (1.0f / static_cast<float>(colorMax));
    };
    return { channel(0), channel(10), channel(20) };
}

auto tintEmissive(InstanceTint tint) -> math::Float3
{
    const float scale = std::ldexp(1.0f, static_cast<int>(tint.emissive >> 27) - exponentBias);
    const auto channel = [tint, scale](std::uint32_t shift) {
        return static_cast<float>((tint.emissive >> shift) & mantissaMax) * scale;
    };
    return { channel(0), channel(9), channel(18) };
}
}
