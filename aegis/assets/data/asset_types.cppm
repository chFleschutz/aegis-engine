export module aegis.assets.data:asset_types;
import std;

// The asset types whose objects live on the GPU, declared here so that code without a GPU (the world's components,
// scene files) can hold AssetRef<StaticMesh> and the like without importing aegis.assets: AssetRef needs its type
// complete only where it is dereferenced. aegis.assets defines them.
//
// A declaration is attached to the module that writes it, and one entity can't be attached to two modules, so a
// plain forward declaration here would name a different class than aegis.assets defines. extern "C++" attaches both
// to the global module instead, so they are one class. Its member functions, defined out of line in aegis.assets'
// implementation units, need extern "C++" there too (docs/agent-notes.md).
export namespace aegis::assets
{
extern "C++"
{
class StaticMesh;
class Material;
class Texture;
struct Environment;
}

/// @brief The name of an asset type (reflect::FieldInfo::assetType, the key of its asset loader): `T::assetType`, the
///        static member a game's own asset type names itself with. The asset types declared above are incomplete here,
///        so their names are specializations, which their `assetType` members repeat.
template<class T>
struct AssetTypeName
{
    static constexpr std::string_view value{ T::assetType };
};

template<>
struct AssetTypeName<StaticMesh>
{
    static constexpr std::string_view value{ "StaticMesh" };
};

template<>
struct AssetTypeName<Material>
{
    static constexpr std::string_view value{ "Material" };
};

template<>
struct AssetTypeName<Texture>
{
    static constexpr std::string_view value{ "Texture" };
};

template<>
struct AssetTypeName<Environment>
{
    static constexpr std::string_view value{ "Environment" };
};

/// @brief The asset type of the database entries an asset of T loads from (reflect::FieldInfo::sourceType, what the
///        editor's asset picker offers): `T::sourceType` when T loads from another type's entries (a CollisionMesh
///        from a StaticMesh part), else T's own name. The asset types declared above load from their own.
template<class T>
struct AssetSourceTypeName
{
    static constexpr std::string_view value = [] {
        if constexpr (requires { T::sourceType; })
            return std::string_view{ T::sourceType };
        else
            return AssetTypeName<T>::value;
    }();
};

template<>
struct AssetSourceTypeName<StaticMesh> : AssetTypeName<StaticMesh>
{
};

template<>
struct AssetSourceTypeName<Material> : AssetTypeName<Material>
{
};

template<>
struct AssetSourceTypeName<Texture> : AssetTypeName<Texture>
{
};

template<>
struct AssetSourceTypeName<Environment> : AssetTypeName<Environment>
{
};
}
