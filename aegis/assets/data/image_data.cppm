export module aegis.assets.data:image_data;
import std;
import :error;

export namespace aegis::assets
{
enum class PixelFormat
{
    RGBA8,  // 4 x 8-bit unsigned normalized, as stored in LDR files (PNG, JPEG, ...)
    RGBA32F // 4 x 32-bit float, as decoded from HDR files (Radiance .hdr)
};

/// @brief Bytes of one pixel.
[[nodiscard]] constexpr auto bytesPerPixel(PixelFormat format) noexcept -> std::size_t
{
    return format == PixelFormat::RGBA32F ? 16 : 4;
}

/// @brief A decoded 2D image: tightly packed rows, top row first, four channels per pixel.
/// @note A plain value type without any GPU state, so it can be cached or serialized as it is.
struct ImageData
{
    std::uint32_t width{ 0 };
    std::uint32_t height{ 0 };
    PixelFormat format{ PixelFormat::RGBA8 };
    std::vector<std::byte> pixels; // width * height * bytesPerPixel(format) bytes

    auto operator==(const ImageData&) const -> bool = default;
};
}
