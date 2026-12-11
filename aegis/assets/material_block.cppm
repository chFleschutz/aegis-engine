export module aegis.assets:material_block;
import std;
import :texture;
import aegis.assets.data;

// A material's parameter block as shaders read it. Here, not beside Material in aegis.assets.data, because a texture
// parameter is written as its descriptors, which only a Texture on the GPU has.

export namespace aegis::assets
{
/// @brief Writes 'material''s parameter block into 'block' (at least its template's parameterSize() bytes): what
///        detail::writeParameters writes for its template and overrides.
auto writeParameterBlock(const Material& material, std::span<std::byte> block) -> void;
}

export namespace aegis::assets::detail
{
/// @brief Serializes every parameter of 'materialTemplate' into 'block' (at least parameterSize()
///        bytes): the override from 'overrides' if present, otherwise the default. A texture is written as its
///        descriptor (Texture::descriptor), a null one as invalid indices (0xFFFFFFFF).
auto writeParameters(const MaterialTemplate& materialTemplate,
    const std::unordered_map<std::string, MaterialValue>& overrides, std::span<std::byte> block) -> void;
}
