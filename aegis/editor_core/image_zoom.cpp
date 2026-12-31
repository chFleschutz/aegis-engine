module aegis.editor.core;
import std;
import aegis.math;

namespace aegis::editor
{
namespace
{
constexpr float maxTexelPixels{ 64.0f }; // The largest zoom, unless the fitted one is larger (a tiny image)
constexpr float minFitShare{ 0.125f };   // The smallest zoom, as a share of the fitted one or of 1:1, the smaller of them
constexpr float visibleStrip{ 32.0f };   // Pixels of the image a pan leaves in the view

auto atLeastOne(math::Float2 size) -> math::Float2
{
    return { std::max(size.x, 1.0f), std::max(size.y, 1.0f) };
}
}

void ImageZoom::update(math::Float2 view, math::Float2 image)
{
    view = atLeastOne(view);
    image = atLeastOne(image);
    if (view == m_view && image == m_image)
        return;
    m_view = view;
    m_image = image;
    if (m_fitted)
        fit();
    else
        keepInView();
}

void ImageZoom::fit()
{
    m_fitted = true;
    m_zoom = fitZoom();
    m_center = math::Float2{ 0.5f };
}

void ImageZoom::showActualSize()
{
    m_fitted = false;
    m_zoom = 1.0f;
    m_center = math::Float2{ 0.5f };
}

void ImageZoom::zoomAround(math::Float2 point, float factor)
{
    // The limits take in the zoom there is, so a step never goes the other way
    const float fitted = fitZoom();
    const float low = std::min(std::min(fitted, 1.0f) * minFitShare, m_zoom);
    const float high = std::max(std::max(fitted, maxTexelPixels), m_zoom);
    const float zoom = std::clamp(m_zoom * factor, low, high);
    if (zoom == m_zoom)
        return;

    const auto before = rect();
    const math::Float2 held{ std::clamp(point.x, before.min.x, before.min.x + before.size.x), std::clamp(point.y, before.min.y, before.min.y + before.size.y) };
    const math::Float2 at = (held - before.min) / before.size;
    m_fitted = false;
    m_zoom = zoom;
    m_center = at - (held - m_view * 0.5f) / (m_image * zoom);
    keepInView();
}

void ImageZoom::pan(math::Float2 delta)
{
    if (delta == math::Float2{})
        return;
    m_fitted = false;
    m_center = m_center - delta / (m_image * m_zoom);
    keepInView();
}

auto ImageZoom::rect() const -> Rect
{
    const math::Float2 size = m_image * m_zoom;
    return { .min = m_view * 0.5f - m_center * size, .size = size };
}

auto ImageZoom::fitZoom() const -> float
{
    return std::min(m_view.x / m_image.x, m_view.y / m_image.y);
}

void ImageZoom::keepInView()
{
    const math::Float2 size = m_image * m_zoom;
    for (std::size_t axis = 0; axis < 2; ++axis)
    {
        // The image's edge may come this close to the view's opposite one
        const float strip = std::min({ visibleStrip, size[axis], m_view[axis] });
        const float reach = (m_view[axis] * 0.5f - strip) / size[axis];
        m_center[axis] = std::clamp(m_center[axis], -reach, 1.0f + reach);
    }
}
}
