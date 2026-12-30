module aegis.assets.store;
import std;
import aegis.core;

namespace aegis::assets
{
namespace
{
// The pixels of an embedded image with all its mips, from 'store' (AssetStore::loadEmbeddedTexture).
auto textureData(const ModelImage& image, bool srgb, const AssetStore& store) -> std::expected<TextureData, Error>
{
    const auto* decoded = image.data.pixels.empty() ? nullptr : &image.data;
    auto loaded = store.loadEmbeddedTexture(image.encoded, { .name = image.name, .srgb = srgb }, decoded);
    if (!loaded)
        return std::unexpected{ std::move(loaded.error()) };
    return std::move(loaded->texture);
}
}

auto prepareModel(ModelData model, const AssetStore& store) -> std::expected<PreparedModel, Error>
{
    PreparedModel prepared{ .model = std::move(model), .textures = {} };
    prepared.textures.reserve(prepared.model.images.size());
    for (const auto& image : prepared.model.images)
    {
        if (!image.uri.empty())
        {
            prepared.textures.emplace_back(); // An external image is a texture asset of its own
            continue;
        }
        // Color data is sRGB; normal, metal/roughness and occlusion data are linear, unless the image's settings say otherwise.
        auto data = textureData(image, textureSrgb(image.settings, image.srgb), store);
        if (!data)
        {
            log::warn("The texture '{}' is left out ({})", image.name, describe(data.error()));
            prepared.textures.emplace_back();
            continue;
        }
        prepared.textures.emplace_back(std::move(*data));
    }
    return prepared;
}
}
