module aegis.render_passes.scene;
import std;
import aegis.rhi;

namespace aegis::render_passes
{
auto colorLutSize(rhi::Extent2D extent) -> std::optional<std::uint32_t>
{
    const std::uint32_t size = extent.y;
    if (size < colorLutMinSize || size > colorLutMaxSize || extent.x != size * size)
        return std::nullopt;
    return size;
}
}
