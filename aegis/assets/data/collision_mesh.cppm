export module aegis.assets.data:collision_mesh;
import std;
import aegis.math;

export namespace aegis::assets
{
/// @brief The triangles of one mesh part of a model on the CPU, for physics: its positions and indices, in the mesh's
///        own space like its StaticMesh. It has the part's ID, the one its StaticMesh has, and the asset library reads
///        it from the model's import (ImportCache::loadModel), so it loads without a device.
struct CollisionMesh
{
    /// @brief The asset type's name, for the editor (reflect::FieldInfo::assetType)
    static constexpr std::string_view assetType{ "CollisionMesh" };
    /// @brief The type of the database entries it loads from: a model's mesh parts (reflect::FieldInfo::sourceType)
    static constexpr std::string_view sourceType{ "StaticMesh" };

    std::vector<math::Float3> positions;
    /// @brief Three per triangle, each below positions.size().
    std::vector<std::uint32_t> indices;
};
}
