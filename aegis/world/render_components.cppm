export module aegis.world:render_components;

import std;
import aegis.assets.data;

// The components that bind an entity to the assets it is drawn with. They live with the scene (not in
// aegis.assets, which knows no scene) so the render graph can read them and the app layer can create them.

export namespace aegis
{
struct MeshRenderer
{
    assets::AssetRef<assets::StaticMesh> mesh;
    assets::AssetRef<assets::Material> material;
};

/// @brief The sky of a world: drawn behind the geometry and the source of its image-based lighting.
///        The lighting pass uses the first entity that has one.
struct Sky
{
    assets::AssetRef<assets::Environment> environment;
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
