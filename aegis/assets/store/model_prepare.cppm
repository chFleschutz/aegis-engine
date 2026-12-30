export module aegis.assets.store:model_prepare;
import std;
import :asset_store;
import aegis.assets.data;

export namespace aegis::assets
{
/// @brief The CPU work of uploading a model the store loaded (AssetStore::loadModel): the pixels of each embedded
///        image with all its mips, read from 'store' (AssetStore::loadEmbeddedTexture, by the image's encoded bytes;
///        the development store writes the import cache's entry if there is none). An image that cannot be
///        decoded is logged and left out of its materials. Touches no device, so it runs on any thread; aegis.assets'
///        Loader::upload does the device work.
[[nodiscard]] auto prepareModel(ModelData model, const AssetStore& store) -> std::expected<PreparedModel, Error>;
}
