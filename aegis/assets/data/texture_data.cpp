module aegis.assets.data;
import std;

namespace aegis::assets
{
auto mipLevelSize(const TextureData& texture, std::uint32_t level) -> std::size_t
{
    return static_cast<std::size_t>(mipExtent(texture.width, level)) * mipExtent(texture.height, level) * texture.arrayLayers *
           bytesPerTexel(texture.format);
}

auto textureSize(const TextureData& texture) -> std::size_t
{
    return mipLevelOffset(texture, texture.mipLevels);
}

auto mipLevelOffset(const TextureData& texture, std::uint32_t level) -> std::size_t
{
    std::size_t offset{ 0 };
    for (std::uint32_t l = 0; l < level; ++l)
        offset += mipLevelSize(texture, l);
    return offset;
}
}
