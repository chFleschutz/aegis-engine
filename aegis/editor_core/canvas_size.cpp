module aegis.editor.core;
import std;
import aegis.math;

namespace aegis::editor
{
auto typedCanvasSize(int width, int height) -> PixelSize
{
    const auto side = [](int typed) { return static_cast<std::uint32_t>(std::clamp(typed, minCanvasSide, maxCanvasSide)); };
    return { .width = side(width), .height = side(height) };
}

auto fitInside(PixelSize image, math::Float2 area) -> math::Float2
{
    const math::Float2 size{ static_cast<float>(std::max(image.width, 1u)), static_cast<float>(std::max(image.height, 1u)) };
    const float scale = std::min(area.x / size.x, area.y / size.y);
    return { std::max(std::floor(size.x * scale), 1.0f), std::max(std::floor(size.y * scale), 1.0f) };
}
}
