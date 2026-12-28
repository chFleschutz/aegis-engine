module fog;

import modules.lighting;

// Exponential height fog: fog whose density falls off exponentially with height above the fog's height, integrated in
// closed form along the ray from the camera to each point, so it costs a few instructions and needs no volume. A view's
// lighting block holds it (lighting::Fog, render_passes::LightingUniforms' fog members, from aegis::HeightFog). It is
// applied in HDR, before temporal AA and auto exposure: by the lighting pass to every G-buffer pixel, and by the
// forward pass to the blended surfaces and the sprites at their own depth, the sky at the view's far plane and the
// point-light billboards at their lights.

namespace fog
{
    /// Below this, the optical depth takes its limit for a level ray (the height term's ratio is 1).
    static const float LEVEL_RAY_EPSILON = 1e-4;
    /// Exponents are clamped to this, so the exponentials stay finite: beyond it the fog is fully opaque (far below its
    /// height), or absent (far above). A ray with both ends beyond it on one side has equal exponentials and takes the level
    /// ray's limit, just as opaque, or absent: their difference, 0, would be no fog on either side.
    static const float MAX_EXPONENT = 80.0;

    /// The fog's optical depth between the camera at 'cameraPosition' and 'worldPosition': the integral of
    /// density * exp(-heightFalloff * (z - height)) along the ray, from 'startDistance' along it to the point. With
    /// startZ the ray's height where the fog starts, length the ray's length from there and dz its rise over it, that is
    /// density * exp(-heightFalloff * (startZ - height)) * length * (1 - exp(-heightFalloff * dz)) / (heightFalloff * dz),
    /// written as the difference of the two ends' exponentials so a ray far below or above the fog stays finite. Its C++
    /// twin is render_passes::detail::fogOpticalDepth (gpu_types.cppm), which the unit tests pin: change them together.
    public func opticalDepth(lighting::Fog fog, float3 cameraPosition, float3 worldPosition) -> float
    {
        let ray = worldPosition - cameraPosition;
        let distance = length(ray);
        let rayLength = max(distance - fog.startDistance, 0.0);
        if (rayLength <= 0.0)
            return 0.0;
        let direction = ray / distance;
        let startZ = cameraPosition.z + direction.z * fog.startDistance;
        let dz = direction.z * rayLength;
        let falloffRise = fog.heightFalloff * dz;
        let start = exp(clamp(-fog.heightFalloff * (startZ - fog.height), -MAX_EXPONENT, MAX_EXPONENT));
        let end = exp(clamp(-fog.heightFalloff * (startZ + dz - fog.height), -MAX_EXPONENT, MAX_EXPONENT));
        if (abs(falloffRise) < LEVEL_RAY_EPSILON || start == end)
            return fog.density * start * rayLength;
        return fog.density * rayLength * (start - end) / falloffRise;
    }

    /// What the view's fog adds to a point.
    struct Veil
    {
        float3 color;
        float opacity; // 0: no fog, and 'color' is not to be used
    }

    /// The view's fog in front of 'worldPosition': its color, brightened towards the directional light by its sun
    /// scattering, and its opacity there (1 - exp(-opticalDepth), at most maxOpacity).
    func veil(float3 worldPosition, lighting::Lighting* lighting) -> Veil
    {
        let fog = lighting->fog;
        if (fog.enabled == 0)
            return Veil(float3(0.0), 0.0);
        let cameraPosition = lighting->cameraPosition.xyz;
        let opacity = min(1.0 - exp(-opticalDepth(fog, cameraPosition, worldPosition)), fog.maxOpacity);
        if (!(opacity > 0.0))
            return Veil(float3(0.0), 0.0);

        float3 fogColor = fog.color;
        if (fog.sunIntensity > 0.0)
        {
            let viewDirection = normalize(worldPosition - cameraPosition);
            let towardsSun = normalize(lighting->directional.direction.xyz);
            fogColor += fog.sunColor * fog.sunIntensity * pow(saturate(dot(viewDirection, towardsSun)), fog.sunExponent);
        }
        return Veil(fogColor, opacity);
    }

    /// 'color', seen at 'worldPosition' through the view's fog: blended towards the fog's color by its opacity there
    /// (1 - exp(-opticalDepth), at most maxOpacity), the fog's color brightened towards the directional light by its
    /// sun scattering. Unchanged without fog.
    public func apply(float3 color, float3 worldPosition, lighting::Lighting* lighting) -> float3
    {
        let fog = veil(worldPosition, lighting);
        if (fog.opacity <= 0.0)
            return color;
        return lerp(color, fog.color, fog.opacity);
    }

    /// apply for a premultiplied 'color', drawn with rhi::BlendMode::Premultiplied: its rgb is dimmed by the fog, whose
    /// color is added only by the share 'color.a' covers, since what shows through already has it. An alpha of 0 (an
    /// additive draw) is only dimmed.
    public func applyPremultiplied(float4 color, float3 worldPosition, lighting::Lighting* lighting) -> float4
    {
        let fog = veil(worldPosition, lighting);
        if (fog.opacity <= 0.0)
            return color;
        return float4(lerp(color.rgb, fog.color * color.a, fog.opacity), color.a);
    }
}
