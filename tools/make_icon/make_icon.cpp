// aegis-make-icon <image> <icon.ico>: turns a game's icon (project.aegis's 'icon', a PNG) into the Windows icon its
// executables show in Explorer and the taskbar. aegis_add_game runs it at build time (cmake/AegisGame.cmake); no game
// links it.
//
// The .ico holds the image at 16, 32, 48 and 256 texels square, each a 32-bit BGRA bitmap with an empty AND mask (the
// alpha channel is the mask). A non-square image is scaled to fit and centered on transparent texels.

#include <stb/stb_image.h>
#define STB_IMAGE_RESIZE_IMPLEMENTATION
#include <stb/stb_image_resize2.h>

import std;

namespace
{
constexpr std::array<std::uint32_t, 4> SIZES{ 16, 32, 48, 256 };
constexpr std::uint32_t DIRECTORY_SIZE = 6;
constexpr std::uint32_t ENTRY_SIZE = 16;
constexpr std::uint32_t BITMAP_HEADER_SIZE = 40;

struct Image
{
    std::uint32_t width{ 0 };
    std::uint32_t height{ 0 };
    std::vector<unsigned char> rgba; // Rows tightly packed, top row first
};

auto put16(std::vector<unsigned char>& out, std::uint32_t value) -> void
{
    out.push_back(static_cast<unsigned char>(value & 0xFFu));
    out.push_back(static_cast<unsigned char>((value >> 8) & 0xFFu));
}

auto put32(std::vector<unsigned char>& out, std::uint32_t value) -> void
{
    put16(out, value & 0xFFFFu);
    put16(out, value >> 16);
}

auto decode(const std::string& path) -> std::optional<Image>
{
    int width = 0;
    int height = 0;
    int channels = 0;
    const std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> pixels{ stbi_load(path.c_str(), &width, &height, &channels, STBI_rgb_alpha), &stbi_image_free };
    if (!pixels || width <= 0 || height <= 0)
        return std::nullopt;
    Image image{ .width = static_cast<std::uint32_t>(width), .height = static_cast<std::uint32_t>(height) };
    image.rgba.assign(pixels.get(), pixels.get() + std::size_t{ image.width } * image.height * 4);
    return image;
}

// 'source' scaled to fit a 'size' x 'size' square, centered, the rest transparent.
auto fitSquare(const Image& source, std::uint32_t size) -> std::optional<Image>
{
    const auto longest = std::max(source.width, source.height);
    const auto width = std::max(1u, source.width * size / longest);
    const auto height = std::max(1u, source.height * size / longest);
    std::vector<unsigned char> scaled(std::size_t{ width } * height * 4);
    // sRGB color, alpha not premultiplied: stb premultiplies while it filters
    if (!stbir_resize_uint8_srgb(source.rgba.data(), static_cast<int>(source.width), static_cast<int>(source.height), 0, scaled.data(), static_cast<int>(width), static_cast<int>(height), 0, STBIR_RGBA))
        return std::nullopt;

    Image square{ .width = size, .height = size, .rgba = std::vector<unsigned char>(std::size_t{ size } * size * 4, 0) };
    const auto left = (size - width) / 2;
    const auto top = (size - height) / 2;
    for (std::uint32_t y = 0; y < height; ++y)
    {
        const auto* row = scaled.data() + std::size_t{ y } * width * 4;
        std::copy_n(row, std::size_t{ width } * 4, square.rgba.data() + (std::size_t{ top + y } * size + left) * 4);
    }
    return square;
}

// One image of the icon: a BITMAPINFOHEADER of twice the height (color and mask), the BGRA rows bottom up, then the
// AND mask, one bit per texel in rows padded to 4 bytes, all zero.
auto bitmap(const Image& image) -> std::vector<unsigned char>
{
    const auto maskRow = (image.width + 31) / 32 * 4;
    const auto colorSize = image.width * image.height * 4;
    const auto maskSize = maskRow * image.height;

    std::vector<unsigned char> out;
    out.reserve(BITMAP_HEADER_SIZE + colorSize + maskSize);
    put32(out, BITMAP_HEADER_SIZE);
    put32(out, image.width);
    put32(out, image.height * 2);
    put16(out, 1);  // Planes
    put16(out, 32); // Bits per texel
    put32(out, 0);  // BI_RGB
    put32(out, colorSize + maskSize);
    for (int i = 0; i < 4; ++i)
        put32(out, 0); // Resolution and palette: unused
    for (auto y = image.height; y-- > 0;)
    {
        for (std::uint32_t x = 0; x < image.width; ++x)
        {
            const auto* texel = image.rgba.data() + (std::size_t{ y } * image.width + x) * 4;
            out.insert(out.end(), { texel[2], texel[1], texel[0], texel[3] });
        }
    }
    out.resize(out.size() + maskSize, 0);
    return out;
}
}

auto main(int argc, char** argv) -> int
{
    if (argc != 3)
    {
        std::println(std::cerr, "usage: aegis-make-icon <image> <icon.ico>");
        return 2;
    }
    const std::string input{ argv[1] };
    const std::filesystem::path output{ argv[2] };

    const auto source = decode(input);
    if (!source)
    {
        const char* reason = stbi_failure_reason();
        std::println(std::cerr, "aegis-make-icon: can't read the image '{}': {}", input, reason ? reason : "unknown error");
        return 1;
    }

    std::vector<std::vector<unsigned char>> images;
    for (const auto size : SIZES)
    {
        const auto square = fitSquare(*source, size);
        if (!square)
        {
            std::println(std::cerr, "aegis-make-icon: can't scale '{}' to {} texels", input, size);
            return 1;
        }
        images.push_back(bitmap(*square));
    }

    std::vector<unsigned char> icon;
    put16(icon, 0); // Reserved
    put16(icon, 1); // An icon, not a cursor
    put16(icon, static_cast<std::uint32_t>(images.size()));
    auto offset = DIRECTORY_SIZE + ENTRY_SIZE * static_cast<std::uint32_t>(images.size());
    for (std::size_t i = 0; i < images.size(); ++i)
    {
        const auto size = SIZES[i] == 256 ? 0u : SIZES[i]; // 0 means 256
        icon.push_back(static_cast<unsigned char>(size));
        icon.push_back(static_cast<unsigned char>(size));
        icon.push_back(0); // No palette
        icon.push_back(0); // Reserved
        put16(icon, 1);    // Planes
        put16(icon, 32);   // Bits per texel
        put32(icon, static_cast<std::uint32_t>(images[i].size()));
        put32(icon, offset);
        offset += static_cast<std::uint32_t>(images[i].size());
    }
    for (const auto& image : images)
        icon.insert(icon.end(), image.begin(), image.end());

    std::error_code error;
    std::filesystem::create_directories(output.parent_path(), error);
    std::ofstream file{ output, std::ios::binary | std::ios::trunc };
    file.write(reinterpret_cast<const char*>(icon.data()), static_cast<std::streamsize>(icon.size()));
    if (!file.flush())
    {
        std::println(std::cerr, "aegis-make-icon: can't write '{}'", output.string());
        return 1;
    }
    return 0;
}
