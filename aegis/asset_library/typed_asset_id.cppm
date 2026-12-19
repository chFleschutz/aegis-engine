export module aegis.asset_library:typed_asset_id;

import std;
import aegis.assets.data;

export namespace aegis
{
/// @brief A C++ type that is an asset type: it names itself with `static constexpr std::string_view assetType`, or
///        it is one of the GPU types aegis.assets.data only declares (its name is assets::AssetTypeName<T>), which the
///        library's interface sees incomplete. The cache names a type by assets::AssetTypeName<T>::value.
template<class T>
concept Asset = std::same_as<T, assets::Texture> || std::same_as<T, assets::StaticMesh> || std::same_as<T, assets::Material> || std::same_as<T, assets::Environment> || requires {
    { T::assetType } -> std::convertible_to<std::string_view>;
};

/// @brief An asset of one asset type: what names a slot when its C++ type is not known at compile time. The type is
///        that of a T* (typeid(T*)), whose type info exists while T is incomplete (the GPU types, in the library).
struct TypedAssetId
{
    std::type_index type{ typeid(void) };
    assets::AssetId id;

    template<Asset T>
    [[nodiscard]] static auto of(assets::AssetId id) -> TypedAssetId
    {
        return { typeid(T*), id };
    }

    [[nodiscard]] friend auto operator==(const TypedAssetId&, const TypedAssetId&) -> bool = default;
};
}
