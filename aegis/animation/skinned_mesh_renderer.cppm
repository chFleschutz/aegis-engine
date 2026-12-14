export module aegis.animation:skinned_mesh_renderer;

import std;
import aegis.assets.data;
import aegis.world;

// Apart from :components, which imports aegis.reflect: importing aegis.world beside it there hides std's comparisons of
// std::string and std::string_view from the module's importers (Clang).
export namespace aegis::animation
{
/// @brief Draws a mesh skinned by the Pose on another entity: the meshes that share a skin (a body and its clothes) share
///        one Pose, on the entity a model's scene puts it on (serialize::modelScene). The mesh is drawn in the Pose
///        entity's space; the renderer's own entity only places it in the hierarchy.
struct SkinnedMeshRenderer
{
    assets::AssetRef<assets::StaticMesh> mesh;
    assets::AssetRef<assets::Material> material;
    /// @brief The entity whose Pose moves the mesh's joints
    EntityRef pose;
};
}
