export module aegis.assets:environment;
import std;
import :texture;

export namespace aegis::assets
{
extern "C++" // Declared in aegis.assets.data (:asset_types), so code without a GPU can name it
{
/// @brief The image-based lighting of a sky: its cube map and the maps derived from it. The BRDF LUT
///        does not depend on the environment and is owned by the renderer.
struct Environment
{
    /// @brief The asset type's name, for the editor (reflect::FieldInfo::assetType)
    static constexpr std::string_view assetType{ AssetTypeName<Environment>::value };

    std::shared_ptr<Texture> skybox;
    std::shared_ptr<Texture> irradiance;
    std::shared_ptr<Texture> prefiltered;
};
}
}
