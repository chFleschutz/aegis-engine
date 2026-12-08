module depth;

import modules.common;

// Positions from a view's "Depth" (D32_SFLOAT, 0 at the near plane to 1 at the far plane), so no pass stores them: the
// lighting pass shades with them, and screen-space effects reuse them. A position comes back as precise as the depth
// is at its distance from the camera, wherever the camera is in the world.

namespace depth
{
    /// The view-space point at 'uv' (0 to 1 across the view, y down: a pixel's center over the view's size) and
    /// 'depth' (the view's "Depth" there), through 'inverseProjection': the inverse of the projection the depth was
    /// drawn with (common::Camera::inverseJitteredProjection). The cleared depth (1, where nothing opaque was drawn)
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
