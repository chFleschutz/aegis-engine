export module aegis.assets.data:engine_content;
import :asset_id;

/// The assets of the engine's `content/` folder, named in code. These are the IDs in the folder's sidecars,
/// not reserved values: the files are normal assets that the database finds like any other.
export namespace aegis::assets::engine
{
inline constexpr AssetId white{ 0xd458ba241de4545aULL };         // white.png, sRGB
inline constexpr AssetId black{ 0xaa1e14dc04e18a02ULL };         // black.png, sRGB
inline constexpr AssetId normal{ 0xae5c7466854a6d39ULL };        // normal.png, a flat tangent-space normal
inline constexpr AssetId checker{ 0x05a13dd0b08222b4ULL };       // checker.png, the magenta and black fallback texture
inline constexpr AssetId cube{ 0xd8d05a38ac6ef7eeULL };          // cube.obj, the fallback mesh
inline constexpr AssetId sphere{ 0x5912fe622dcba6dcULL };        // sphere.obj, a sphere as big as the cube (tools/make-preview-assets.py)
inline constexpr AssetId plane{ 0xc3d8e830f28fc737ULL };         // plane.obj, a 1x1 plane facing +Z
inline constexpr AssetId pbrTemplate{ 0xd569ac68e5f612cbULL };   // pbr.template, the PBR material template (DefaultAssets::pbrTemplate)
inline constexpr AssetId unlitTemplate{ 0x5a02a4a93dfb6c8dULL }; // unlit.template, the unlit material template (DefaultAssets::unlitTemplate)
inline constexpr AssetId defaultFont{ 0x3c9e71b05a2d84f6ULL };   // fonts/Inter-Regular.ttf, the default UI theme's font
inline constexpr AssetId neutralLut{ 0xabe0a3ac073f5df6ULL };    // neutral_lut.png, the color lookup table a look is graded from (tools/make-neutral-lut.py)

/// editor/preview_sky.hdr, the sky of the editor's previews (tools/make-preview-assets.py). For the editor: a pak has it
/// only if one of its assets names it (cookRoots), so game code can't load it by this constant.
inline constexpr AssetId previewSky{ 0xa44a1f4980327690ULL };
}
