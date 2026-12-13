module aegis.asset_library;

import std;
import aegis.assets.data;

namespace aegis::detail
{
auto modelShape(const assets::ModelData& model) -> ModelShape
{
    ModelShape shape;
    for (const auto& material : model.materials)
        shape.materials.push_back(material.name);
    for (const auto& mesh : model.meshes)
    {
        auto& meshShape = shape.meshes.emplace_back(ModelShape::Mesh{ .name = mesh.name, .fileMaterial = {} });
        for (const auto& primitive : mesh.primitives)
            meshShape.fileMaterial.push_back(primitive.material.has_value());
    }
    for (const auto& skeleton : model.skeletons)
        shape.skeletons.push_back(skeleton.name);
    for (const auto& clip : model.animations)
        shape.clips.push_back(clip.name);
    return shape;
}

auto modelPartKeys(std::span<const std::string> imageKeys, const ModelShape& shape, assets::SubAssetKeys& keys)
    -> std::expected<ModelPartKeys, assets::Error>
{
    ModelPartKeys result;
    for (const auto& key : imageKeys) // Model::textures holds the embedded images in this order
    {
        if (!key.empty())
            result.textures.push_back(key);
    }
    for (std::size_t i = 0; i < shape.materials.size(); ++i)
    {
        auto key = keys.name("Material", shape.materials[i], i);
        if (!key)
            return std::unexpected{ std::move(key.error()) };
        result.materials.push_back(std::move(*key));
    }
    for (std::size_t i = 0; i < shape.meshes.size(); ++i)
    {
        const auto& mesh = shape.meshes[i];
        auto key = keys.name("StaticMesh", mesh.name, i);
        if (!key)
            return std::unexpected{ std::move(key.error()) };
        auto& primitives = result.meshes.emplace_back();
        for (std::size_t j = 0; j < mesh.fileMaterial.size(); ++j)
        {
            primitives.push_back(assets::SubAssetKeys::withIndex(*key, j));
            // Primitives without a material of the file share the load's one default material (see Loader)
            if (!result.defaultMaterial && !mesh.fileMaterial[j])
                result.defaultMaterial = std::string{ assets::SubAssetKeys::defaultMaterial };
        }
    }
    for (std::size_t i = 0; i < shape.skeletons.size(); ++i)
    {
        auto key = keys.name(assets::Skeleton::assetType, shape.skeletons[i], i);
        if (!key)
            return std::unexpected{ std::move(key.error()) };
        result.skeletons.push_back(std::move(*key));
    }
    for (std::size_t i = 0; i < shape.clips.size(); ++i)
    {
        auto key = keys.name(assets::AnimationClip::assetType, shape.clips[i], i);
        if (!key)
            return std::unexpected{ std::move(key.error()) };
        result.clips.push_back(std::move(*key));
    }
    return result;
}
}
