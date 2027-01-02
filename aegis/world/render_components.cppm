export module aegis.world:render_components;

import std;
import aegis.assets.data;
import :components;

// The components that bind an entity to the assets it is drawn with. They live with the scene (not in
// aegis.assets, which knows no scene) so the render graph can read them and the app layer can create them.

export namespace aegis
{
struct MeshRenderer
{
    assets::AssetRef<assets::StaticMesh> mesh;
    assets::AssetRef<assets::Material> material;
};

/// @brief Changes the look of one object without a material of its own: what the MeshRenderer and
///        animation::SkinnedMeshRenderer of its entity and of every entity below it draw is multiplied by 'color' and gives
///        off 'emissive' on top. With one Tint below another, the nearest at or above a renderer counts, alone: they don't
///        multiply.
///
///  - On a lit surface 'color' multiplies the albedo, on an unlit one its emission, which is its color. 'emissive' is added
///    after that, and counts as the material's own does: the lighting doubles it on a lit surface and not on an unlit one.
///    On a premultiplied material it is added times the alpha, so what covers nothing doesn't glow.
///  - The alpha stays, and with it what a masked or blended material shows through.
///  - It is part of how the scene looks: the editor shows it while it edits too.
/// @note The fields are for reading and writing at any time; the next frame shows the change. Drawn with 10 bits per
///       channel of 'color' and 9 bits per channel of 'emissive' (render_passes::InstanceTint). A value out of range is
///       clamped, and one that is not finite changes nothing.
/// @note Billboards, decals and particles have colors of their own, which it leaves alone.
struct Tint
{
    math::Float3 color{ 1.0f };    // Linear, 0 to 1: it can only darken, 'emissive' is what brightens
    math::Float3 emissive{ 0.0f }; // Linear, from 0 on: far enough above 1 it blooms
};

/// @brief Marks what the player holds: the MeshRenderer, animation::SkinnedMeshRenderer and Billboard of the entity and
///        of every entity below it are drawn as the main camera would show them with the field of view 'fov', and
///        'depthScale' times as far from it, so no wall the camera cannot reach is in front of them. With one ViewModel
///        below another, the nearest above a renderer counts.
/// @note Only what is drawn changes, and only in a world that began in Play: the transforms, physics and scripts see
///       nothing of it (viewModelTransform gives a script the drawn one), and in the editor the meshes show in place.
/// @note Camera::near still clips: lower it below depthScale times the distance of the nearest part held.
struct ViewModel
{
    float fov = math::radians(55.0f); // Vertical, in radians, whatever the main camera's is
    float depthScale{ 0.3f };         // 0.01 to 1
};

/// @brief Which way a Billboard's quad turns
enum class BillboardFacing
{
    Camera, // Lies in the view's plane, upright on screen
    Axis,   // Its height runs along the entity's forward axis, and it turns about that axis towards the camera: a beam
};

/// @brief How a sprite, such as a Billboard's, blends over what is behind it
enum class SpriteBlend
{
    Alpha,         // Covers it by its alpha
    Additive,      // Adds its color, scaled by its alpha: a glow
    Premultiplied, // Adds its color as it is and covers by its alpha: texture and color hold rgb already scaled by theirs
};

/// @brief Draws a sprite: a textured quad centered on the entity, turned to the camera and unlit, after everything
///        opaque and every blended mesh. It casts no shadow and draws beside the entity's MeshRenderer, if it has one.
/// @note Its size is times the entity's global scale: the width times the length of its right axis, the height times
///       that of its up axis (facing Camera) or its forward axis (facing Axis), so scaling the entity stretches a beam.
struct Billboard
{
    assets::AssetRef<assets::Texture> texture; // None: a plain quad of 'color'; one still loading: nothing is drawn yet
    math::Float4 color{ 1.0f };                // Linear, multiplies the texture; alpha is its opacity (0 to 1)
    float intensity = 1.0f;                    // Multiplies the rgb: above 1 it can bloom
    math::Float2 size{ 1.0f, 1.0f };           // Meters: width, height
    BillboardFacing facing = BillboardFacing::Camera;
    SpriteBlend blend = SpriteBlend::Alpha;
};

/// @brief Projects a material onto the opaque surfaces inside its box: a bullet hole, a stain, a painted line. The box
///        runs from -0.5 to 0.5 on each local axis, placed by the entity's GlobalTransform, so the transform's scale
///        sizes it in meters. It projects along the entity's forward axis, the image's right along the box's right axis
///        and its top at the box's up axis.
/// @note It blends the material's color, normal, ambient occlusion, roughness and metallic over the surface's, by the
///       material's alpha whatever its alpha mode, and never its emissive; its cull mode counts for nothing either. The
///       normal map is read in the box's frame, not turned to the surface. It wants a PBR material: an unlit one shows
///       nothing of its color and blackens the surface.
/// @note Everything opaque inside the box receives it, a character or a ViewModel too, but no blended surface; on an
///       unlit surface it shows nothing.
/// @note It follows a moving object only as its child.
struct Decal
{
    assets::AssetRef<assets::Material> material;
    float opacity{ 1.0f };                  // 0 to 1, times the material's alpha
    float angleFade = math::radians(60.0f); // Radians between the surface and the projection at which it has faded out
    std::int32_t order{ 0 };                // Where decals overlap, a higher one covers a lower one
};

/// @brief The sky of a world: drawn behind the geometry and the source of its image-based lighting.
///        The lighting pass uses the first entity that has one.
struct Sky
{
    assets::AssetRef<assets::Environment> environment;
};

/// @brief How the frame seen through a camera is finished: tone mapping, exposure, gamma, bloom, color grading, a color
///        lookup table and a vignette. Read from the main camera's entity, the base (a main camera without one renders with these
///        defaults), and from each PostProcessVolume's entity, which blends over it in the volume's area; ignored on
///        any other entity.
/// @note Auto exposure's values are in EV: log2 of the scene's luminance, 0 being a luminance of 1.
struct PostProcess
{
    ToneMapping toneMapping = ToneMapping::Aces;
    ExposureMode exposureMode = ExposureMode::Manual;
    float exposure = 1.0f;             // Manual: the multiplier of the frame's colors
    float exposureCompensation = 0.0f; // Auto: EV added to the metered exposure (positive: brighter)
    float minExposure = -10.0f;        // Auto: the darkest scene luminance metered, in EV; darker scenes stay darker
    float maxExposure = 10.0f;         // Auto: the brightest scene luminance metered, in EV; brighter scenes stay brighter
    float adaptationSpeedUp = 3.0f;    // Auto: per second, how fast it adapts as the scene gets brighter
    float adaptationSpeedDown = 1.0f;  // Auto: per second, how fast it adapts as the scene gets darker
    float gamma = 2.2f;
    float bloomIntensity = 0.1f;
    float bloomThreshold = 0.0f;     // The brightness bloom starts at
    float bloomSoftThreshold = 0.5f; // How gradually it starts (0: a hard cut)
    // Color grading, in linear HDR after exposure and before tone mapping
    float temperature = 6500.0f;                     // Kelvin (1500 to 15000): the white light's; lower is warmer
    float tint = 0.0f;                               // -1 green to 1 magenta
    math::Float3 colorFilter = math::Float3{ 1.0f }; // A linear multiplier of each channel
    float contrast = 1.0f;                           // 0 to 2, in log2 around middle grey
    float saturation = 1.0f;                         // 0 to 2, around the luminance
    // Color lookup table, in display space after tone mapping: an N×N×N table in an N²×N image (N from 2 to 64), N
    // slices side by side, red across a slice, green down it and blue picking the slice; imported with "srgb": false
    assets::AssetRef<assets::Texture> colorLut;
    float colorLutIntensity = 1.0f; // 0 to 1: how much of the table's color replaces the frame's
    // Vignette: darkens towards the image's corners
    float vignetteIntensity = 0.0f;  // 0 to 1: how dark the corners get
    float vignetteSmoothness = 0.5f; // 0.01 to 1: how gradually it darkens
};

/// @brief Sets the look of an area: the PostProcess on its entity (the defaults without one) blends over the main
///        camera's, the base, for a main view whose camera is in it (aegis::resolvePostProcess). Unbounded, it covers
///        everything; otherwise its shape is the box from -0.5 to 0.5 on each local axis, placed by the entity's
///        GlobalTransform, so the transform's scale sizes it in meters (by its absolute value).
/// @note Its weight at a point is 1 inside the box, falling to 0 over 'blendDistance' meters outside it. Volumes blend
///       in by weight from the lowest priority to the highest, equal priorities by StableId.
struct PostProcessVolume
{
    bool unbounded = false;     // Everywhere, whatever the transform
    float priority = 0.0f;      // Higher blends in later, over the lower ones
    float blendDistance = 1.0f; // Meters outside the box over which its weight falls from 1 to 0
};
}
