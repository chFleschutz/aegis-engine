module unlit_surface;

import modules.bindless;
import modules.surface;

// The unlit material template's surface shader (content/unlit.template): a colour the lighting pass passes through,
// which covers or fades by its map's alpha where the material blends.

/// The parameter block, in the order of unlit.template's parameters.
public struct UnlitParams
{
    public float3 color;
    public float intensity; // Times the color and its map: above 1, brighter than white
    public bindless::TextureDescriptor colorMap;
}

public struct UnlitSurface : ISurface
{
    public typealias Params = UnlitParams;

    public static func shadingModel() -> ShadingModel { return ShadingModel.Unlit; }

    public static func evaluate(UnlitParams* material, SurfaceInput input) -> SurfaceOutput
    {
        let color = material->colorMap.sample(input.uv);

        SurfaceOutput output;
        output.albedo = float3(0.0);
        output.normal = float3(0.0);
        output.ambientOcclusion = 0.0;
        output.roughness = 0.0;
        output.metallic = 0.0;
        output.emissive = color.rgb * material->color * material->intensity;
        output.alpha = color.a; // Only a blending alpha mode uses it
        output.alphaCutoff = 0.0; // Never discards, masked or not
        return output;
    }
}

public typealias Surface = UnlitSurface;
