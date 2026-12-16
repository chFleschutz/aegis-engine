export module aegis.assets.importers:texture_import;
import std;
import aegis.assets.data;

export namespace aegis::assets
{
/// @brief A 2D texture from a decoded image: RGBA8Srgb or RGBA8Unorm for RGBA8 data, RGBA32Float for RGBA32F
///        data, with the mips 'desc' asks for.
/// @return ErrorCode::InvalidArgument for an empty image or one whose pixels do not match its size.
[[nodiscard]] auto textureFromImage(const ImageData& image, const TextureFromImageDesc& desc) -> std::expected<TextureData, Error>;
}
