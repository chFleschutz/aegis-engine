module depth;

import modules.common;

// Which way depth runs, and positions from it: 1 at the near plane to 0 at the far one, which keeps distant positions
// precise (docs/adr/0022-depth-is-reversed.md). NEAR, FAR and the functions below them are the only shader code that says
// which end of the range is near: every shader that clears, compares or reduces depths goes through them. The C++ side is
// math::nearDepth, math::farDepth and aegis/render_passes/depth.cppm. Change them together.
//
// Positions come from a view's "Depth" (D32_SFLOAT, NEAR to FAR), so no pass stores them: the
// lighting pass shades with them, and screen-space effects reuse them. A position comes back as precise as the depth
// is at its distance from the camera, wherever the camera is in the world.

namespace depth
{
    /// math::nearDepth: the depth of a point on the near plane, after the divide by w.
    public static const float NEAR = 1.0;
    /// math::farDepth: the depth of a point on the far plane, which a depth target is cleared to.
    public static const float FAR = 0.0;

    /// Whether nothing was drawn where a depth target holds 'depth': the sky, and whatever blended surfaces cover it,
    /// which write no depth.
    public func isCleared(float depth) -> bool
    {
        return depth <= FAR;
    }

    /// Whether the depth 'a' is nearer to the camera than 'b' (render_passes::detail::isNearerDepth).
    public func isNearer(float a, float b) -> bool
    {
        return a > b;
    }

    /// The depth nearer to the camera of 'a' and 'b'.
    public func nearest(float a, float b) -> float
    {
        return max(a, b);
    }

    /// The depth farther from the camera of 'a' and 'b'.
    public func farthest(float a, float b) -> float
    {
        return min(a, b);
    }

    /// How far the clip-space point 'clip' lies in front of the near plane, in clip space: negative behind it, linear
    /// along a line (render_passes::detail::nearPlaneDistance).
    public func nearPlaneDistance(float4 clip) -> float
    {
        return clip.w - clip.z;
    }

    /// Whether a point whose depth after the divide by w is 'ndcDepth' lies past the far plane.
    public func isPastFarPlane(float ndcDepth) -> bool
    {
        return ndcDepth < FAR;
    }

    /// The view-space point at 'uv' (0 to 1 across the view, y down: a pixel's center over the view's size) and
    /// 'depth' (the view's "Depth" there), through 'inverseProjection': the inverse of the projection the depth was
    /// drawn with (common::Camera::inverseJitteredProjection). The cleared depth (FAR, where nothing opaque was drawn)
    /// gives a point on the far plane, finite for every projection with one.
    public func viewPositionFromDepth(float2 uv, float depth, float4x4 inverseProjection) -> float3
    {
        // Normalized device coordinates span 2 across the view, uv 1; both have y down (the projection flips it).
        let clip = float4(uv * 2.0 - 1.0, depth, 1.0);
        let view = mul(inverseProjection, clip);
        // In front of the camera w is positive; the floor keeps a degenerate matrix from dividing by zero.
        return view.xyz / max(view.w, 1e-20);
    }

    /// The world-space point at 'uv' and 'depth' of a view drawn through 'camera' (viewPositionFromDepth).
    public func worldPositionFromDepth(float2 uv, float depth, common::Camera* camera) -> float3
    {
        let view = viewPositionFromDepth(uv, depth, camera->inverseJitteredProjection);
        // Back through the view's rotation (its transpose: a camera's view is rigid), then out to the camera's
        // position. Its distance from the origin is added after the divide: one inverse view-projection would carry
        // it through the divide, and a camera 500 m out would lose 50 times the precision.
        let rotation = float3x3(camera->view[0].xyz, camera->view[1].xyz, camera->view[2].xyz);
        return camera->position + mul(view, rotation);
    }
}
