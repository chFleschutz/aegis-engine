export module aegis.asset_library:material_file;

import std;
import aegis.assets.data;
import aegis.reflect;
import aegis.rhi.types;
import aegis.serialize;
import :error;

export namespace aegis
{
/// @brief The engine's material templates (content/pbr.template and content/unlit.template): what the GPU assets
///        (registerGpuAssets, aegis.asset_library.gpu) give the library. Null in a library without them.
struct MaterialTemplates
{
    /// @brief The parameters named in the pbr namespace: what createMaterial defaults to.
    std::shared_ptr<assets::MaterialTemplate> pbr;
    /// @brief A colour the lighting pass passes through, unlit.
    std::shared_ptr<assets::MaterialTemplate> unlit;

    /// @brief The template with the asset ID 'id' (assets::engine::pbrTemplate or unlitTemplate); null for any other.
    [[nodiscard]] auto find(assets::AssetId id) const -> std::shared_ptr<const assets::MaterialTemplate>;
};
}

export namespace aegis::detail
{
/// @brief The template of 'templates' a material file names by its asset ID. Only the engine content's exist until
///        custom shaders.
/// @return InvalidValue if 'file' names no template, naming its template ID.
[[nodiscard]] auto materialFileTemplate(const serialize::MaterialFile& file, const MaterialTemplates& templates)
    -> std::expected<std::shared_ptr<const assets::MaterialTemplate>, AssetLibraryError>;

/// @brief A material file's value of one parameter, before its textures load: the value, or for a texture parameter
///        the ID of the texture it names.
using MaterialFileParameter = std::variant<assets::MaterialValue, assets::AssetId>;

/// @brief A material file's value of the parameter 'value.key', read as 'type', the parameter's type in the file's
///        template; none if the template has no such parameter. A texture value is the asset ID it names, not loaded.
/// @return InvalidValue if the value cannot be taken: a parameter the template lacks, or a value of another kind (with
///         the reflection's error as its cause), naming the key.
[[nodiscard]] auto materialFileParameter(std::optional<assets::ParameterType> type, const reflect::Node& value)
    -> std::expected<MaterialFileParameter, AssetLibraryError>;

/// @brief The same, with the type of the parameter's default in 'materialTemplate'.
[[nodiscard]] auto materialFileParameter(const assets::MaterialTemplate& materialTemplate, const reflect::Node& value)
    -> std::expected<MaterialFileParameter, AssetLibraryError>;

/// @brief Loads a texture a material file names by ID (the checker, or null, if it fails).
using MaterialTextureLoader = std::function<std::shared_ptr<assets::Texture>(assets::AssetId id)>;

/// @brief materialFileParameter, with a texture loaded through 'loadTexture'.
[[nodiscard]] auto materialFileValue(const assets::MaterialTemplate& materialTemplate, const reflect::Node& value,
    const MaterialTextureLoader& loadTexture) -> std::expected<assets::MaterialValue, AssetLibraryError>;

/// @brief A parameter of a PreparedMaterialFile: its key, its value and the file's line that gave it.
struct PreparedMaterialParameter
{
    std::string key;
    MaterialFileParameter value;
    std::uint32_t line{ 0 };
};

/// @brief What a material file's load needs once its file is read: the CPU part of the load, which needs no device and
///        loads no texture, so it can run on a worker.
struct PreparedMaterialFile
{
    std::shared_ptr<const assets::MaterialTemplate> materialTemplate;
    std::vector<PreparedMaterialParameter> parameters; // In the file's order
    assets::AlphaMode alphaMode{ assets::AlphaMode::Opaque };
    rhi::CullMode cullMode{ rhi::CullMode::Back };

    /// @brief The IDs of the textures its parameters name, each once, in the file's order.
    [[nodiscard]] auto textures() const -> std::vector<assets::AssetId>;
};

/// @brief Resolves the template of the material file 'file' (materialFileTemplate) and converts every parameter
///        (materialFileParameter), collecting the IDs of the textures it names.
/// @return Why the file cannot load: its template's error, or a parameter's, its message prefixed with its line
///         ("line 7: ...").
[[nodiscard]] auto prepareMaterialFile(const serialize::MaterialFile& file, const MaterialTemplates& templates)
    -> std::expected<PreparedMaterialFile, AssetLibraryError>;
}
