module aegis.assets.importers;
import std;
import aegis.assets.data;
import aegis.assets.store;
import aegis.core;

namespace aegis::assets
{
namespace
{
class DefaultImporter final : public Importer
{
public:
    [[nodiscard]] auto importModel(const std::filesystem::path& source, core::JobSystem* jobs) const -> std::expected<ModelData, Error> override
    {
        return assets::importModel(source, jobs);
    }

    [[nodiscard]] auto modelImages(const std::filesystem::path& source) const -> std::expected<std::vector<std::string>, Error> override
    {
        return assets::modelImages(source);
    }

    [[nodiscard]] auto importTexture(std::span<const std::byte> encoded, const TextureImport& import, const ImageData* decoded) const
        -> std::expected<TextureData, Error> override
    {
        const auto pixelFormat = import.environment ? PixelFormat::RGBA32F : PixelFormat::RGBA8;
        std::optional<ImageData> ownDecoded;
        if (!decoded || decoded->format != pixelFormat)
        {
            auto image = decodeImage(encoded, import.name, pixelFormat);
            if (!image)
                return std::unexpected{ std::move(image.error()) };
            decoded = &ownDecoded.emplace(std::move(*image));
        }
        return textureFromImage(*decoded, { .srgb = import.srgb, .mips = !import.environment });
    }
};
}

auto importer() -> const Importer&
{
    static const DefaultImporter instance;
    return instance;
}
}
