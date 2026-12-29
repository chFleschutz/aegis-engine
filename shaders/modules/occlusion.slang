module occlusion;

import modules.bindless;
import modules.common;
import modules.depth;

// Occlusion culling against a main view's depth pyramid (render_passes::DepthPyramidPass), for phase 2 of two-phase
// occlusion culling: an instance in culling.slang, a meshlet in task.slang. The C++ twins are
// render_passes::detail::projectSphere and pyramidTexels (tests/render_passes/gpu_driven.test.cpp pins them): change
// them together.

namespace occlusion
{
    /// Where a bounding sphere lands on screen: the rectangle the corners of its box project to, in uv (0 to 1 across
    /// the view, y down), and the nearest depth of those corners.
    public struct ScreenBounds
    {
        public float2 uvMin;
        public float2 uvMax;
        public float nearestDepth;
        public bool valid; // false: the box reaches past the near plane, so nothing hides it
    }

    /// Projects 'sphere' with 'viewProjection' (the camera's unjittered one, as the frustum is): its box's eight
    /// corners, which bound it under a perspective and an orthographic projection alike.
    public func projectSphere(common::BoundingSphere sphere, float4x4 viewProjection) -> ScreenBounds
    {
        ScreenBounds bounds;
        bounds.uvMin = float2(1.0);
        bounds.uvMax = float2(0.0);
        bounds.nearestDepth = depth::FAR;
        bounds.valid = true;
        for (uint corner = 0; corner < 8; ++corner)
        {
            let offset = float3((corner & 1) != 0 ? 1.0 : -1.0, (corner & 2) != 0 ? 1.0 : -1.0, (corner & 4) != 0 ? 1.0 : -1.0);
            let clip = mul(viewProjection, float4(sphere.center + offset * sphere.radius, 1.0));
            if (clip.w <= 0.0 || depth::nearPlaneDistance(clip) < 0.0)
            {
                bounds.valid = false;
                return bounds;
            }
            let ndc = clip.xyz / clip.w;
            // Normalized device coordinates and uv both have y down (math::perspective flips it).
            let uv = ndc.xy * 0.5 + 0.5;
            bounds.uvMin = min(bounds.uvMin, uv);
            bounds.uvMax = max(bounds.uvMax, uv);
            bounds.nearestDepth = depth::nearest(bounds.nearestDepth, ndc.z);
        }
        return bounds;
    }

    /// The texels of the pyramid an occlusion test reads: at most 2x2 of mip 'mip', from 'first' to 'last'.
    public struct PyramidTexels
    {
        public uint mip;
        public uint2 first;
        public uint2 last;
        public bool valid; // false: the rectangle needs a mip past the chain's last
    }

    /// The pyramid texels that cover 'bounds' on a "Depth" of 'depthSize' pixels: the rectangle grown by a pixel on
    /// every side (TAA jitters the depth the pyramid reduces by up to half a pixel), in the first mip where it spans
    /// at most 2x2 texels. Mip m's texel t covers the pixels from t * 2^(m+1), and its last texel also those an odd
    /// extent leaves over (render_passes::detail::depthPyramidExtents), so a pixel's texel is clamped to the last.
    public func pyramidTexels(ScreenBounds bounds, uint2 depthSize, Texture2D pyramid) -> PyramidTexels
    {
        let lastPixel = float2(depthSize - 1);
        let pixelMin = clamp(bounds.uvMin * float2(depthSize) - 1.0, float2(0.0), lastPixel);
        let pixelMax = clamp(bounds.uvMax * float2(depthSize) + 1.0, float2(0.0), lastPixel);
        let span = max(pixelMax.x - pixelMin.x, pixelMax.y - pixelMin.y);

        // A range no longer than a texel covers at most two texels.
        uint mip = 0;
        while (float(2u << mip) < span)
            ++mip;

        uint width, height, mipCount;
        pyramid.GetDimensions(0, width, height, mipCount);
        PyramidTexels texels;
        texels.mip = mip;
        texels.first = uint2(0);
        texels.last = uint2(0);
        texels.valid = mip < mipCount;
        if (!texels.valid)
            return texels;
        pyramid.GetDimensions(mip, width, height, mipCount);
        let lastTexel = uint2(width, height) - 1;
        texels.first = min(uint2(pixelMin) >> (mip + 1), lastTexel);
        texels.last = min(uint2(pixelMax) >> (mip + 1), lastTexel);
        return texels;
    }

    /// Whether 'sphere' is hidden: its nearest depth lies behind the farthest depth of every pyramid texel it covers.
    /// A sphere reaching past the near plane, or too large for the chain's last mip, never is.
    public func occluded(common::BoundingSphere sphere, float4x4 viewProjection, bindless::SampledImageDescriptor pyramidDescriptor, uint2 depthSize) -> bool
    {
        let bounds = projectSphere(sphere, viewProjection);
        if (!bounds.valid)
            return false;
        let pyramid = bindless::texture2D(pyramidDescriptor);
        let texels = pyramidTexels(bounds, depthSize, pyramid);
        if (!texels.valid)
            return false;

        let mip = int(texels.mip);
        let farthest = depth::farthest(
            depth::farthest(pyramid.Load(int3(int2(texels.first.x, texels.first.y), mip)).r, pyramid.Load(int3(int2(texels.last.x, texels.first.y), mip)).r),
            depth::farthest(pyramid.Load(int3(int2(texels.first.x, texels.last.y), mip)).r, pyramid.Load(int3(int2(texels.last.x, texels.last.y), mip)).r));
        return depth::isNearer(farthest, bounds.nearestDepth);
    }
}
