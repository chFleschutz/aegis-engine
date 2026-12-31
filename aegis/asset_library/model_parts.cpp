module aegis.asset_library;

import std;
import aegis.assets.data;
import aegis.assets.store;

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

auto readFileSidecar(const assets::AssetStore& store, const assets::ProjectStore* project, const assets::AssetEntry& entry) -> FileSidecar
{
    FileSidecar result{ .sidecar = { .id = entry.id, .importer = std::string{ assets::importerFor(entry.path) } }, .keepReason = {} };
    if (!project)
        result.keepReason = "its asset store is read-only";
    else if (project->readOnly(entry))
        result.keepReason = "its folder is read-only";

    auto text = store.sidecar(entry);
    if (!text)
    {
        // A fresh one in its place would lose the parts' IDs, sockets and settings
        if (result.keepReason.empty())
            result.keepReason = "it is missing or cannot be read";
        return result;
    }
    auto sidecar = assets::parseSidecar(*text);
    if (!sidecar)
    {
        result.keepReason = std::format("it does not parse: {}", assets::describe(sidecar.error()));
        return result;
    }
    std::erase(*text, '\r');
    if (result.keepReason.empty() && assets::writeSidecar(*sidecar) != *text)
        result.keepReason = "it differs from the written form (comments, unknown keys or hand edits) that rewriting would lose";
    result.sidecar = std::move(*sidecar);
    return result;
}

auto saveFileSidecar(assets::ProjectStore* project, const assets::AssetEntry& entry, const FileSidecar& sidecar) -> std::expected<void, assets::Error>
{
    if (!sidecar.keepReason.empty() || !project)
        return assets::makeError(assets::ErrorCode::InvalidData, sidecar.keepReason);
    return project->writeSidecar(entry, sidecar.sidecar);
}

auto recordModelParts(assets::ProjectStore* project, const assets::AssetEntry& entry, FileSidecar sidecar, const ModelPartKeys& keys)
    -> std::expected<RecordedParts, assets::Error>
{
    RecordedParts recorded;
    const auto record = [&](const std::string& key) {
        if (!sidecar.sidecar.subAssets.contains(key))
            recorded.added.push_back(key);
        recorded.ids.emplace(key, sidecar.sidecar.subAssetId(key));
    };
    std::ranges::for_each(keys.textures, record);
    std::ranges::for_each(keys.materials, record);
    for (const auto& primitives : keys.meshes)
        std::ranges::for_each(primitives, record);
    if (keys.defaultMaterial)
        record(*keys.defaultMaterial);
    std::ranges::for_each(keys.skeletons, record);
    std::ranges::for_each(keys.clips, record);

    if (!recorded.added.empty())
        recorded.saved = saveFileSidecar(project, entry, sidecar);
    if (project)
    {
        const std::vector<std::pair<std::string, assets::AssetId>> parts{ recorded.ids.begin(), recorded.ids.end() };
        if (auto added = project->database().addSubAssets(entry.root, entry.path, parts); !added)
            return std::unexpected{ std::move(added.error()) };
    }
    return recorded;
}
}
