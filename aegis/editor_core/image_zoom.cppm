export module aegis.editor.core:image_zoom;
import std;
import aegis.math;

export namespace aegis::editor
{
/// @brief Where an image lies in the view that shows it (the texture editor's): fitted to the view, or zoomed and panned.
///        Positions and sizes are in pixels, y down, from the view's top left. The zoom is the pixels a texel of the
///        image's full size takes, so showing a smaller mip of the image keeps its rectangle.
class ImageZoom
{
public:
    struct Rect
    {
        math::Float2 min;
        math::Float2 size;
    };

    /// @brief Sets this frame's sizes, each at least 1×1. A fitted image follows them; another one keeps its zoom and what
    ///        it shows in the view's middle.
    void update(math::Float2 view, math::Float2 image);

    /// @brief The whole image as large as the view allows, centered, now and as the view's or the image's size changes.
    void fit();
    /// @brief A pixel per texel, centered.
    void showActualSize();
    /// @brief Multiplies the zoom by 'factor', within limits, while the image keeps its place under the view's 'point'
    ///        (the cursor); beside the image, under the image's nearest point. A part of it stays in the view, as in a pan.
    void zoomAround(math::Float2 point, float factor);
    /// @brief Moves the image by 'delta', a part of it staying in the view.
    void pan(math::Float2 delta);

    [[nodiscard]] auto zoom() const -> float { return m_zoom; }
    /// @brief Whether the image follows the view's size (fit, until it is zoomed or panned).
    [[nodiscard]] auto fitted() const -> bool { return m_fitted; }
    /// @brief The image's rectangle, which may reach past the view.
    [[nodiscard]] auto rect() const -> Rect;

private:
    // The zoom that fits the image into the view
    [[nodiscard]] auto fitZoom() const -> float;
    // Moves the image back until at least a strip of it is in the view
    void keepInView();

    math::Float2 m_view{ 1.0f };
    math::Float2 m_image{ 1.0f };
    math::Float2 m_center{ 0.5f }; // The image's point in the view's middle, across its rectangle (0 to 1 inside it)
    float m_zoom{ 1.0f };
    bool m_fitted{ true };
};
}
