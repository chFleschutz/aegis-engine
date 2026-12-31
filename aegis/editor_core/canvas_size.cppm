export module aegis.editor.core:canvas_size;
import std;
import aegis.math;
import :settled_extent;

export namespace aegis::editor
{
/// @brief The sizes in pixels the UI document editor offers to draw its document at, the first at first.
inline constexpr std::array canvasSizes{
    PixelSize{ 1920, 1080 },
    PixelSize{ 2560, 1080 },
    PixelSize{ 1920, 1200 },
    PixelSize{ 1024, 768 },
    PixelSize{ 1080, 1920 },
};

/// @brief The limits of each side of a size typed there.
inline constexpr int minCanvasSide{ 16 };
inline constexpr int maxCanvasSide{ 4096 };

/// @brief The size typed as 'width' and 'height', each side brought within the limits.
[[nodiscard]] auto typedCanvasSize(int width, int height) -> PixelSize;

/// @brief The largest size with the aspect of 'image' that fits into 'area', in whole pixels and at least one each way.
[[nodiscard]] auto fitInside(PixelSize image, math::Float2 area) -> math::Float2;
}
