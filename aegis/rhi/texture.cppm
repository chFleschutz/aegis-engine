export module aegis.rhi:texture;
import std;
import :common;
import :fwd;
import :resource_handle;
import aegis.rhi.types;

export namespace aegis::rhi
{
/// @brief An image and a view of all its mips, owned together.
struct Texture
{
    struct Desc
    {
        std::string_view name;
        ImageType type{ ImageType::Dim2D };
        Extent3D extent;
        Format format;
        ImageUsage usage;
        std::uint32_t mipLevels{ 1 };
        std::uint32_t arrayLayers{ 1 };
        /// @brief The view's type; none: detail::defaultViewType, so Dim2DArray only over several layers. An array
        ///        texture that may shrink to one layer names Dim2DArray, so shaders keep sampling it as an array.
        std::optional<ImageViewType> viewType;
    };

    ImageHandle image;
    ImageViewHandle view;
};

/// @brief Creates the image and a view of all its mips, with bindless descriptors for what 'desc.usage' allows.
///        The caller owns both: free the view and the image with Device::free.
[[nodiscard]] auto createTexture(Device& device, const Texture::Desc& desc) -> std::expected<Texture, Error>;

/// @brief Replaces the image and the view behind the texture's handles, which stay valid, with ones for 'desc'
///        (usually another extent). The old ones are freed once the GPU is done with them.
/// @warning Rewrites the view's bindless descriptors: wait for the device to idle first.
/// @note After an error only freeTexture is valid for the texture: its view may still be the one of the old image,
///       which goes once the GPU is done with it.
[[nodiscard]] auto recreateTexture(Device& device, const Texture& texture, const Texture::Desc& desc)
    -> std::expected<void, Error>;

/// @brief Frees the texture's view and image.
auto freeTexture(Device& device, const Texture& texture) -> void;
}
