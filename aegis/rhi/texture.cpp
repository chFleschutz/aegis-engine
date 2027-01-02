module aegis.rhi;
import std;
import :texture;
import :device;
import aegis.rhi.types;

namespace aegis::rhi
{
namespace
{
auto imageDesc(const Texture::Desc& desc) -> Image::Desc
{
    return {
        .name = desc.name,
        .type = desc.type,
        .extent = desc.extent,
        .format = desc.format,
        .usage = desc.usage,
        .mipLevels = desc.mipLevels,
        .arrayLayers = desc.arrayLayers,
    };
}

// 'mipLevels' is the image's resolved mip count: desc.mipLevels may be the fullMipChain sentinel. The usage is what
// makes Device write the view's bindless descriptors; without it the texture is invisible to shaders.
auto viewDesc(const Texture::Desc& desc, std::uint32_t mipLevels) -> ImageView::Desc
{
    return {
        .name = desc.name,
        .type = desc.viewType,
        .range = ImageView::Range{
            .baseMipLevel = 0,
            .mipLevelCount = mipLevels,
            .baseArrayLayer = 0,
            .arrayLayerCount = desc.arrayLayers,
        },
        .usage = desc.usage,
    };
}
}

auto createTexture(Device& device, const Texture::Desc& desc) -> std::expected<Texture, Error>
{
    auto image = device.createImage(imageDesc(desc));
    if (!image)
        return std::unexpected{ image.error() };

    auto view = device.createImageView(*image, viewDesc(desc, device.get(*image).mipLevels()));
    if (!view)
    {
        device.free(*image);
        return std::unexpected{ view.error() };
    }

    return Texture{ *image, *view };
}

auto recreateTexture(Device& device, const Texture& texture, const Texture::Desc& desc) -> std::expected<void, Error>
{
    auto image = device.replace(texture.image, imageDesc(desc));
    if (!image)
        return std::unexpected{ image.error() };

    auto view = device.replace(texture.view, *image, viewDesc(desc, device.get(*image).mipLevels()));
    if (!view)
        return std::unexpected{ view.error() };
    return {};
}

auto freeTexture(Device& device, const Texture& texture) -> void
{
    device.free(texture.view);
    device.free(texture.image);
}
}
