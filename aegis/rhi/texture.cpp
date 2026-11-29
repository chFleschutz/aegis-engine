module aegis.rhi;
import std;
import :texture;
import :device;
import aegis.rhi.types;

namespace aegis::rhi
{
auto createTexture(Device& device, const Texture::Desc& desc) -> std::expected<Texture, Error>
{
    auto image = device.createImage(Image::Desc{
        .name = desc.name,
        .type = desc.type,
        .extent = desc.extent,
        .format = desc.format,
        .usage = desc.usage,
        .mipLevels = desc.mipLevels,
        .arrayLayers = desc.arrayLayers,
    });
    if (!image)
        return std::unexpected{ image.error() };

    // The resolved mip count: desc.mipLevels may be the fullMipChain sentinel. The usage is what makes
    // Device write the view's bindless descriptors; without it the texture is invisible to shaders.
    auto view = device.createImageView(*image,
        ImageView::Desc{
            .name = desc.name,
            .extent = desc.extent,
            .format = desc.format,
            .range = ImageView::Range{
                .baseMipLevel = 0,
                .mipLevelCount = device.get(*image).mipLevels(),
                .baseArrayLayer = 0,
                .arrayLayerCount = desc.arrayLayers,
            },
            .usage = desc.usage,
        });
    if (!view)
        return std::unexpected{ view.error() };

    return Texture{ *image, *view };
}

auto recreateTexture(Device& device, const Texture& texture, const Texture::Desc& desc) -> std::expected<void, Error>
{
    auto image = device.replace(texture.image,
        Image::Desc{
            .name = desc.name,
            .type = desc.type,
            .extent = desc.extent,
            .format = desc.format,
            .usage = desc.usage,
            .mipLevels = desc.mipLevels,
            .arrayLayers = desc.arrayLayers,
        });
    if (!image)
        return std::unexpected{ image.error() };

    auto view = device.replace(texture.view,
        *image,
        ImageView::Desc{
            .name = desc.name,
            .extent = desc.extent,
            .format = desc.format,
            .range = ImageView::Range{
                .mipLevelCount = device.get(*image).mipLevels(),
                .arrayLayerCount = desc.arrayLayers,
            },
            .usage = desc.usage,
        });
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
