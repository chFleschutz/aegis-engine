export module aegis.render_passes:depth;
import std;
import aegis.math;
import aegis.rhi;

// Which way depth runs, for the pipelines and the C++ twins of the shaders: with math::nearDepth and math::farDepth, the
// only places that say so. shaders/modules/depth.slang holds the shaders' side. Change them together.

export namespace aegis::render_passes
{
/// @brief Passes a depth nearer to the camera than the one stored: what a pipeline that tests depth compares with.
inline constexpr auto nearerDepth = rhi::CompareOp::Greater;
/// @brief Passes a depth as near as the one stored too: the sky's, which draws at the cleared depth, and the shadow
///        maps' comparison samplers.
inline constexpr auto nearerOrEqualDepth = rhi::CompareOp::GreaterOrEqual;
}

export namespace aegis::render_passes::detail
{
/// @brief depth::isNearer: whether the depth 'a' is nearer to the camera than 'b'. As the order of std::min, it gives the
///        nearest depth (depth::nearest), of std::max the farthest (depth::farthest).
[[nodiscard]] constexpr auto isNearerDepth(float a, float b) noexcept -> bool
{
    return a > b;
}

/// @brief depth::nearPlaneDistance: how far the clip-space point 'clip' lies in front of the near plane, in clip space:
///        negative behind it, linear along a line.
[[nodiscard]] constexpr auto nearPlaneDistance(const math::Float4& clip) noexcept -> float
{
    return clip.w - clip.z;
}
}
