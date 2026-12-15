export module aegis.assets.importers:image_import;
import std;
import aegis.assets.data;

export namespace aegis::assets
{
/// @brief Decodes an encoded image (PNG, JPEG, BMP, TGA, Radiance HDR, ...) held in memory. The format
///        is detected from the contents.
/// @param name Names the image in error messages, e.g. its file name.
/// @param format The pixel format to produce; by default RGBA32F for HDR data and RGBA8 for the rest.
///        Converting between them follows stb_image (HDR to 8 bit is tone-mapped, 8 bit to float is
///        gamma-corrected).
/// @return ErrorCode::DecodeFailed if the data is empty, truncated or in an unknown format.
[[nodiscard]] auto decodeImage(std::span<const std::byte> encoded, std::string_view name = {},
    std::optional<PixelFormat> format = std::nullopt) -> std::expected<ImageData, Error>;

/// @brief Reads and decodes an image file; see decodeImage.
/// @return ErrorCode::FileNotFound if 'path' does not exist.
[[nodiscard]] auto decodeImageFile(const std::filesystem::path& path, std::optional<PixelFormat> format = std::nullopt)
    -> std::expected<ImageData, Error>;
}

export namespace aegis::assets::detail
{
/// @brief How many images decodeImage has decoded (or tried to) in this process, for tests that check the import
///        cache spares the decoding.
[[nodiscard]] auto decodedImageCount() noexcept -> std::uint64_t;
}
