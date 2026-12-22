module visibility;

import modules.common;

namespace visibility
{
    public func frustumVisible(common::BoundingSphere sphere, common::Frustum frustum) -> bool
    {
        for (int i = 0; i < 6; i++)
        {
            let plane = frustum.planes[i];
            let distance = dot(plane.xyz, sphere.center) + plane.w;
            if (distance < -sphere.radius)
                return false;
        }
        return true;
    }

    /// Whether a camera at 'cameraPosition' may see the front of a triangle of the cone, whose meshlet has 'bounds'. All
    /// in mesh space, where the cone was built.
    public func coneVisible(common::BoundingSphere bounds, common::NormalCone cone, float3 cameraPosition) -> bool
    {
        if (cone.cutoff_s8 == 127)
            return true; // Degenerate cone -> assume always visible

        let cameraToCenter = bounds.center - cameraPosition;
        let centerDistance = length(cameraToCenter);
        if (!isfinite(centerDistance))
            return true; // A mesh scaled to zero along an axis has no mesh space to look from
        return dot(cameraToCenter, cone.axis) < cone.cutoff * centerDistance + bounds.radius;
    }

    /// coneVisible for an orthographic camera, which sees every point along one direction: the limit of coneVisible
    /// as the camera moves away along -viewDirection. The direction is in mesh space too, of any length.
    public func coneVisibleAlong(common::NormalCone cone, float3 viewDirection) -> bool
    {
        if (cone.cutoff_s8 == 127)
            return true; // Degenerate cone -> assume always visible

        let viewLength = length(viewDirection);
        if (!isfinite(viewLength))
            return true; // As for coneVisible
        return dot(viewDirection, cone.axis) < cone.cutoff * viewLength;
    }
}
