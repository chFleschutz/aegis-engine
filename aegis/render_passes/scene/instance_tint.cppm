export module aegis.render_passes.scene:instance_tint;
import std;
import aegis.math;

export namespace aegis::render_passes
{
/// @brief surface.slang's InstanceTint: what an instance changes of the look its material gives it, packed for the shaders,
///        which apply it in applyTint. The default is the neutral one, which changes no bit of the look.
struct InstanceTint
{
    /// @brief Multiplies the surface's color: red, green and blue of 0 to 1 in 10 bits each, red in the lowest.
    std::uint32_t color{ 0x3fffffffu };
    /// @brief Added to the light the surface gives off: red, green and blue in 9 bits each, red in the lowest, and the
    ///        exponent they share in the top 5.
    std::uint32_t emissive{ 0 };

    auto operator==(const InstanceTint&) const -> bool = default;
};

/// @brief The brightest channel InstanceTint::emissive holds.
inline constexpr float maxTintEmissive{ 65408.0f };

/// @brief 'color' and 'emissive' packed to the nearest values an InstanceTint holds. A channel out of range is clamped
///        (the color's to 0 to 1, the emissive's to 0 to maxTintEmissive), and one that is not finite is the neutral one:
///        1 of the color, 0 of the emissive.
[[nodiscard]] auto toInstanceTint(const math::Float3& color, const math::Float3& emissive) -> InstanceTint;
/// @brief The color 'tint' multiplies by, as the shaders unpack it.
[[nodiscard]] auto tintColor(InstanceTint tint) -> math::Float3;
/// @brief The emissive 'tint' adds, as the shaders unpack it.
[[nodiscard]] auto tintEmissive(InstanceTint tint) -> math::Float3;
}
