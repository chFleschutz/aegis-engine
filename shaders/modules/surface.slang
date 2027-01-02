module surface;

import modules.common;
import modules.constants;

// The interface between a technique and a surface shader (the material template's shader code, in shaders/surfaces/).
// A technique file imports one surface module through SURFACE_MODULE, which the build defines per
// (technique, surface shader) pair (aegis_add_shaders TECHNIQUES/SURFACES); each surface module exports
// `typealias Surface` for its ISurface type, so techniques name only `Surface`. A technique never names the
// surface's parameter block: it passes the material's MaterialAddress to evaluateSurface<Surface>.

/// How the lighting pass shades a G-buffer pixel, stored in the ARM target's w (0 = lit, 1 = unlit).
public enum class ShadingModel : uint
{
    Lit = 0,
    Unlit = 1,
}

/// What a technique knows about the surface point it shades.
public struct SurfaceInput
{
    public float2 uv;
    public float3 worldPosition;
    public float3 worldNormal;  // The interpolated normal, as the vertices gave it
    public float4 worldTangent; // The interpolated tangent in xyz, as the vertices gave it (toWorldTangent); w the bitangent sign
    public bool isFrontFace;    // False on a back face, which worldNormal flips the normal of
}

/// A vertex tangent in world space, as a technique's vertex stage passes it on: xyz transformed by the upper 3x3 of the
/// model matrix ('linearModel', not the normal matrix, since a tangent lies in the surface) and normalized, w the bitangent
/// sign. A mirrored instance (common::INSTANCE_MIRRORED) negates the sign: a negative determinant flips the cross
/// product worldNormal builds the bitangent with (docs/adr/0006-preserve-mirrored-transforms.md).
public func toWorldTangent(float3x3 linearModel, float4 tangent, bool mirrored) -> float4
{
    return float4(normalize(mul(linearModel, tangent.xyz)), mirrored ? -tangent.w : tangent.w);
}

/// The SurfaceInput of a fragment. A back face, which only a material that culls nothing (rhi::CullMode::None) draws, is
/// shaded with its final normal flipped (after the normal map), so a double-sided surface is lit like a front face from both sides.
public func toSurfaceInput(float2 uv, float3 worldPosition, float3 worldNormal, float4 worldTangent, bool isFrontFace) -> SurfaceInput
{
    SurfaceInput input;
    input.uv = uv;
    input.worldPosition = worldPosition;
    input.worldNormal = worldNormal;
    input.worldTangent = worldTangent;
    input.isFrontFace = isFrontFace;
    return input;
}

/// The alpha test of a technique's masked build (ALPHA_MASK, see aegis_add_shaders): discards the fragment if the
/// surface's alpha is below its cutoff. Only the masked build calls it, so opaque pipelines keep early depth testing.
public func alphaTest(SurfaceOutput surface)
{
    if (surface.alpha < surface.alphaCutoff)
        discard;
}

/// The properties of a surface point.
public struct SurfaceOutput
{
    public float3 albedo;
    public float3 normal; // Tangent space; zero length uses the vertex normal
    public float ambientOcclusion;
    public float roughness;
    public float metallic;
    public float3 emissive;
    public float alpha;
    public float alphaCutoff = 0.0; // The masked build of a technique discards the point if alpha is below it (alphaTest)
}

/// Where a material's parameter block is: the device address the renderer writes for the material. Its address is
/// visible only in this module, so a technique can't read the block as some other type: evaluateSurface reads it as
/// the Params of the surface shader it evaluates, the one the pipeline was built for.
public struct MaterialAddress
{
    uint64_t address;
}

/// What an instance changes of the look its material gives it (render_passes::InstanceTint, which packs it): 'color' red,
/// green and blue from 0 to 1 in 10 bits each, 'emissive' in 9 bits each with a shared exponent in the top 5, red in the
/// lowest bits. Its members are visible only in this module: a technique passes it on to applyTint.
public struct InstanceTint
{
    uint color;
    uint emissive;

    property float3 unpackedColor
    {
        // Times the reciprocal, which gives exactly 1 for 1023: a division need not
        get { return float3(color & 1023, (color >> 10) & 1023, (color >> 20) & 1023) * (1.0 / 1023.0); }
    }

    property float3 unpackedEmissive
    {
        get
        {
            // 2 to the power of the exponent - 24, by its bits
            let scale = asfloat(((emissive >> 27) + 127 - 24) << 23);
            return float3(emissive & 511, (emissive >> 9) & 511, (emissive >> 18) & 511) * scale;
        }
    }
}

public interface ISurface
{
    /// The material's parameter block, laid out by its template (scalar rules, see README.md). The template's
    /// parameter list must match it field for field: the build writes its layout (surfaces/<name>.layout.json) and
    /// the template loader checks it.
    associatedtype Params;

    static func shadingModel() -> ShadingModel;
    static func evaluate(Params* params, SurfaceInput input) -> SurfaceOutput;
}

/// Evaluates surface shader S at a surface point of a material that S's template lays out. The one place a material's
/// address becomes a typed pointer: its type is S.Params, bound to S.evaluate by the interface.
public func evaluateSurface<S : ISurface>(MaterialAddress material, SurfaceInput input) -> SurfaceOutput
{
    return S.evaluate((S.Params*)material.address, input);
}

/// 'surface', which surface shader S evaluated, with the instance's tint. Its color multiplies the surface's: the albedo of
/// a lit surface, the emission of an unlit one. Its emissive is added after that, and is lit as the material's own. The
/// neutral tint changes no bit, and the alpha stays, so the alpha test needs no tint. 'premultiplied': the surface's color
/// already holds its alpha (AlphaMode::Premultiplied), so the emissive is added times the alpha, none where nothing covers.
public func applyTint<S : ISurface>(SurfaceOutput surface, InstanceTint tint, bool premultiplied = false) -> SurfaceOutput
{
    SurfaceOutput tinted = surface;
    if (S.shadingModel() == ShadingModel.Unlit)
        tinted.emissive *= tint.unpackedColor;
    else
        tinted.albedo *= tint.unpackedColor;
    tinted.emissive += tint.unpackedEmissive * (premultiplied ? saturate(surface.alpha) : 1.0);
    return tinted;
}

/// The world-space normal of a surface point: the surface's tangent-space normal (or the vertex normal, if it gives
/// none), flipped on a back face (see toSurfaceInput). The tangent frame is decoded as MikkTSpace specifies (mikktspace.h),
/// the exact inverse of the transform the normal map was baked with: T and N as interpolated, neither normalized nor
/// made orthogonal, the bitangent sign * cross(N, T), and only the result normalized.
public func worldNormal(SurfaceInput input, SurfaceOutput surface) -> float3
{
    float3 N = input.worldNormal;
    if (length(surface.normal) >= 0.1)
    {
        let T = input.worldTangent.xyz;
        let B = input.worldTangent.w * cross(N, T);
        N = surface.normal.x * T + surface.normal.y * B + surface.normal.z * N;
    }
    N = normalize(N);
    if (!input.isFrontFace)
        N = -N;
    return N;
}

/// The G-buffer texels of a surface point that surface shader S evaluated: its normal in world space (worldNormal),
/// S's shading model in ARM w, its emissive clamped to 0 and the largest half float, the most the target holds (bloom
/// would spread an infinity), and how far it moved on screen since the last frame ('motion', common::motionVector).
public func toGBuffer<S : ISurface>(SurfaceInput input, SurfaceOutput surface, float2 motion) -> common::GBuffer
{
    let N = worldNormal(input, surface);

    common::GBuffer output;
    output.normal = float4(N, 0.0);
    output.albedo = float4(surface.albedo, 1.0);
    output.arm = float4(surface.ambientOcclusion, surface.roughness, surface.metallic, float(uint(S.shadingModel())));
    output.emissive = float4(clamp(surface.emissive, 0.0, constants::MAX_HALF_FLOAT), 1.0);
    output.motion = motion;
    return output;
}
