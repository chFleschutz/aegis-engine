export module aegis.asset_library:material_file;

import std;
import aegis.assets;
import aegis.reflect;
import aegis.serialize;

export namespace aegis::detail
{
/// @brief The template a material file names. Only one exists until custom shaders: the engine content's PBR
///        template ('pbrTemplate', built in code), named by assets::engine::pbrTemplate.
/// @return Why 'file' names no template, naming its template ID.
[[nodiscard]] auto materialFileTemplate(const serialize::MaterialFile& file, std::shared_ptr<const assets::MaterialTemplate> pbrTemplate)
    -> std::expected<std::shared_ptr<const assets::MaterialTemplate>, std::string>;

/// @brief Loads a texture a material file names by ID (the checker, or null, if it fails).
using MaterialTextureLoader = std::function<std::shared_ptr<assets::Texture>(assets::AssetId id)>;

/// @brief A material file's value of the parameter 'value.key', read as the kind of the parameter's default in
///        'materialTemplate'. A texture value is an asset ID, loaded through 'loadTexture'.
/// @return Why the value cannot be taken: a parameter the template lacks, or a value of another kind, naming the key.
[[nodiscard]] auto materialFileValue(const assets::MaterialTemplate& materialTemplate, const reflect::Node& value,
    const MaterialTextureLoader& loadTexture) -> std::expected<assets::MaterialValue, std::string>;
}
