module pbr;

import modules.constants;

namespace PBR
{
    public static const float F_DIELECTRIC = 0.04;

    /// The smallest roughness computeLighting shades with. The lights have no size, so a smoother surface's highlight
    /// would shrink towards nothing and grow without bound: at this limit its peak (normalDistribution) is about 5100,
    /// which rarely overflows a half float or flickers under temporal anti-aliasing. The environment's reflection keeps
    /// the material's roughness.
    static const float MIN_DIRECT_ROUGHNESS = 0.089;

    // The C++ twins are render_passes::detail::distanceAttenuation, coneAttenuation, normalDistribution and
    // minDirectRoughness (gpu_types.cppm): change them together.

    // Inverse-square falloff windowed to reach zero at 'range' (glTF's KHR_lights_punctual).
    public func distanceAttenuation(float distance, float range) -> float
    {
        float ratio = distance / max(range, constants::EPSILON);
        float window = saturate(1.0 - ratio * ratio * ratio * ratio);
        return window * window / max(distance * distance, constants::EPSILON);
    }

    // A spot light's cone falloff for 'toSurface' (normalized, from the light to the surface): 1 inside the inner
    // cone, 0 outside the outer one. coneScale 0 and coneOffset 1 (a point light) let everything through.
    public func coneAttenuation(float3 direction, float coneScale, float coneOffset, float3 toSurface) -> float
    {
        float factor = saturate(dot(direction, toSurface) * coneScale + coneOffset);
        return factor * factor;
    }

    public func specularReflection(float VdotH, float3 F0) -> float3
    {
        return F0 + (float3(1.0) - F0) * pow(saturate(1.0 - VdotH), 5.0);
    }

    public func specularReflection(float VdotH, float3 F0, float roughness) -> float3
    {
        return F0 + (max(float3(1.0 - roughness), F0) - F0) * pow(clamp(1.0 - VdotH, 0.0, 1.0), 5.0);
    }

    func schlickGGX(float NdotX, float alpha) -> float
    {
        // Schlick-Beckman GGX
        float k = alpha / 2.0;
        return NdotX / max(NdotX * (1.0 - k) + k, constants::EPSILON);
    }

    func normalDistribution(float NdotH, float alpha) -> float
    {
        // Trowbridge-Reitz GGX. computeLighting clamps the roughness, so alpha and the divisor are never 0.
        float alpha2 = alpha * alpha;
        float denom = (NdotH * NdotH) * (alpha2 - 1.0) + 1.0;
        return alpha2 / (constants::PI * denom * denom);
    }

    func geometryOcclusion(float NdotV, float NdotL, float alpha) -> float
    {
        // Smith model with Schlick-GGX
        return schlickGGX(NdotV, alpha) * schlickGGX(NdotL, alpha);
    }

    /// The light a surface reflects towards V from a directional, point or spot light, which shade with a roughness of
    /// at least MIN_DIRECT_ROUGHNESS.
    public func computeLighting(float3 N, float3 V, float3 L, float3 albedo, float roughness, float metallic, float3 radiance, float3 F0) -> float3
    {
        float3 H = normalize(V + L);
        float directRoughness = max(roughness, MIN_DIRECT_ROUGHNESS);
        float alpha = directRoughness * directRoughness;
        float NdotV = max(dot(N, V), 0.0);
        float NdotL = max(dot(N, L), 0.0);
        float NdotH = max(dot(N, H), 0.0);
        float VdotH = max(dot(V, H), 0.0);

        float D = normalDistribution(NdotH, alpha);
        float G = geometryOcclusion(NdotV, NdotL, alpha);
        float3 F = specularReflection(VdotH, F0);

        float3 kS = F;
        float3 kD = (1.0 - kS) * (1.0 - metallic);

        float3 diffuse = kD * albedo / constants::PI;
        float3 specular = (D * G * F) / max(4.0 * NdotV * NdotL, constants::EPSILON);
        return (diffuse + specular) * radiance * NdotL;
    }
}
