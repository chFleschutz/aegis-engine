module aegis.rhi;
import std;
import :image_view;
import :debug;
import :vulkan_conversions;
import vulkan;

namespace aegis::rhi
{
auto ImageView::sampledDescriptor() const noexcept -> std::optional<SampledImageDescriptor>
{
    return m_sampledDescriptor;
}

auto ImageView::storageDescriptor() const noexcept -> std::optional<StorageImageDescriptor>
{
    return m_storageDescriptor;
}

auto ImageView::create(const Device& device, vk::Image imageSrc, ImageType imageType, Extent3D extent,
    Format format, const Desc& desc) -> std::expected<ImageView, Error>
{
    if (!detail::allowsSwizzle(desc.usage, desc.swizzle))
        return makeError(ErrorCode::InvalidArgument);

    vk::ImageViewCreateInfo viewInfo{
        .image = imageSrc,
        .viewType = toVulkan(desc.type.value_or(detail::defaultViewType(imageType, desc.range.arrayLayerCount))),
        .format = toVulkan(format),
        .components = toVulkan(desc.swizzle),
        .subresourceRange = vk::ImageSubresourceRange{
            .aspectMask = deriveImageAspectFlags(format),
            .baseMipLevel = desc.range.baseMipLevel,
            .levelCount = desc.range.mipLevelCount,
            .baseArrayLayer = desc.range.baseArrayLayer,
            .layerCount = desc.range.arrayLayerCount,
        }
    };

    auto view = device->createImageView(viewInfo);
    if (!view.has_value())
        return makeError(toRHI(view.error()));

    debug::setName(*device, **view, desc.name);

    return ImageView{
        std::move(*view),
        imageSrc,
        extent,
        format,
        desc.range
    };
}

ImageView::ImageView(vk::raii::ImageView view, vk::Image imageSrc, Extent3D extent, Format format, Range range) :
    m_view{ std::move(view) },
    m_imageSrc{ imageSrc },
    m_extent{ extent },
    m_format{ format },
    m_range{ range }
{
}
}
