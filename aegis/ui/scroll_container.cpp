module aegis.ui;
import std;
import aegis.math;

namespace aegis::ui
{
namespace
{
// The largest minimum size among `control`'s visible children, in UI units: a ScrollContainer's content size
auto largestChild(const Control& control) -> math::Float2
{
    math::Float2 largest;
    for (const auto& child : control.children())
    {
        if (child->visible())
            largest = math::max(largest, child->minimumSize());
    }
    return largest;
}

auto isBelow(const Control& control, const Control& ancestor) -> bool
{
    for (const Control* current = control.parent(); current; current = current->parent())
    {
        if (current == &ancestor)
            return true;
    }
    return false;
}

// Whether a bar of `mode` shows: always, or as the last layout found the content to overflow
// Content that is larger than the viewport by less than this many pixels fits: an anchored rectangle's size is a
// difference of two edges, which rounding leaves a hair under the minimum size it was given
constexpr float fitTolerance = 0.5f;

auto showsBar(ScrollMode mode, const ScrollBar& bar) -> bool
{
    return mode == ScrollMode::ShowAlways || (mode == ScrollMode::Auto && bar.shown());
}
}

ScrollContainer::ScrollContainer()
{
    setMouseFilter(MouseFilter::Stop);
    setClipChildren(true);
}

void ScrollContainer::setScrollOffset(math::Float2 offset)
{
    m_horizontal.setOffset(offset.x);
    m_vertical.setOffset(offset.y);
}

void ScrollContainer::ensureVisible(const Control& control)
{
    if (!isBelow(control, *this) || m_scale <= 0.0f || m_viewportRect.size.x <= 0.0f || m_viewportRect.size.y <= 0.0f)
        return;
    const Rect& target = control.rect();
    // A control no layout has placed yet (one added since the last) has no place to scroll to
    if (target.size.x <= 0.0f && target.size.y <= 0.0f)
        return;
    const auto follow = [&](ScrollBar& bar, ScrollMode mode, std::size_t axis) {
        if (mode == ScrollMode::Disabled)
            return;
        // Where the control is in the content, from where the last layout put it at the offset it placed with
        const float start = (target.position[axis] - m_viewportRect.position[axis]) / m_scale + m_placedOffset[axis];
        const float end = start + target.size[axis] / m_scale;
        // Between these offsets the control is whole in the viewport or, when it is the larger, covers it
        const float low = std::min(start, end - bar.viewportSize());
        const float high = std::max(start, end - bar.viewportSize());
        bar.setOffset(std::clamp(std::clamp(bar.offset(), low, high), 0.0f, bar.maxOffset()));
    };
    follow(m_horizontal, m_horizontalMode, 0);
    follow(m_vertical, m_verticalMode, 1);
}

void ScrollContainer::draw(DrawList& list) const
{
    if (const StyleBox* panel = themeStyleBox("panel"))
        list.addStyleBox(m_viewportRect, *panel);
}

void ScrollContainer::drawOverChildren(DrawList& list) const
{
    m_horizontal.draw(*this, list);
    m_vertical.draw(*this, list);
}

auto ScrollContainer::contentMinimumSize() const -> math::Float2
{
    const math::Float2 children = largestChild(*this);
    const float bar = ScrollBar::width(*this);
    math::Float2 minimum;
    if (m_horizontalMode == ScrollMode::Disabled)
        minimum.x = children.x;
    if (m_verticalMode == ScrollMode::Disabled)
        minimum.y = children.y;
    // A bar takes its width from the other axis
    if (showsBar(m_verticalMode, m_vertical))
        minimum.x += bar;
    if (showsBar(m_horizontalMode, m_horizontal))
        minimum.y += bar;
    return minimum;
}

void ScrollContainer::placeChildren(float scale)
{
    m_scale = scale;
    const Rect& area = rect();
    const float bar = ScrollBar::width(*this) * scale;
    const math::Float2 content = largestChild(*this);
    const math::Float2 contentPixels = content * scale;

    // An Auto bar shows when the content overflows the viewport, which the other bar makes smaller: a bar only ever
    // comes on, so a second round settles
    bool showHorizontal = m_horizontalMode == ScrollMode::ShowAlways;
    bool showVertical = m_verticalMode == ScrollMode::ShowAlways;
    const auto viewportSize = [&] {
        return math::max(area.size - math::Float2{ showVertical ? bar : 0.0f, showHorizontal ? bar : 0.0f }, math::Float2{});
    };
    for (int round = 0; round < 2; ++round)
    {
        const math::Float2 size = viewportSize();
        showHorizontal = showHorizontal || (m_horizontalMode == ScrollMode::Auto && contentPixels.x > size.x + fitTolerance);
        showVertical = showVertical || (m_verticalMode == ScrollMode::Auto && contentPixels.y > size.y + fitTolerance);
    }
    m_viewportRect = Rect{ .position = area.position, .size = viewportSize() };

    // The ranges in UI units; an axis that does not scroll has no content to scroll over, which keeps its offset at 0
    const math::Float2 viewport = scale > 0.0f ? m_viewportRect.size / scale : math::Float2{};
    const auto range = [&](ScrollMode mode, std::size_t axis) {
        const bool scrolls = mode != ScrollMode::Disabled && contentPixels[axis] > m_viewportRect.size[axis] + fitTolerance;
        return scrolls ? content[axis] : 0.0f;
    };
    m_horizontal.setRange(range(m_horizontalMode, 0), viewport.x);
    m_vertical.setRange(range(m_verticalMode, 1), viewport.y);
    if (showHorizontal)
        m_horizontal.show(Rect{ .position = { area.left(), area.bottom() - bar }, .size = { m_viewportRect.size.x, bar } });
    else
        m_horizontal.hide();
    if (showVertical)
        m_vertical.show(Rect{ .position = { area.right() - bar, area.top() }, .size = { bar, m_viewportRect.size.y } });
    else
        m_vertical.hide();

    m_placedOffset = scrollOffset();
    const math::Float2 origin = m_viewportRect.position - m_placedOffset * scale;
    for (const auto& child : children())
    {
        if (child->visible())
            setChildRect(*child, Rect{ .position = origin, .size = math::max(child->minimumSize() * scale, m_viewportRect.size) });
    }
}

void ScrollContainer::pointerPressed(math::Float2 position, std::uint32_t clicks, InputModifiers modifiers, InputResponse& response)
{
    static_cast<void>(clicks);
    static_cast<void>(modifiers);
    static_cast<void>(response);
    // Both, so a bar the press is not on forgets its last drag
    m_horizontal.pointerPressed(position);
    m_vertical.pointerPressed(position);
}

void ScrollContainer::pointerDragged(math::Float2 position, InputResponse& response)
{
    static_cast<void>(response);
    m_horizontal.pointerDragged(position);
    m_vertical.pointerDragged(position);
}

void ScrollContainer::pointerReleased(bool over, InputResponse& response)
{
    static_cast<void>(over);
    static_cast<void>(response);
    m_horizontal.pointerReleased();
    m_vertical.pointerReleased();
}

void ScrollContainer::pointerMoved(math::Float2 position)
{
    m_horizontal.pointerMoved(position);
    m_vertical.pointerMoved(position);
}

auto ScrollContainer::wheelMoved(math::Float2 steps, InputModifiers modifiers) -> bool
{
    // A wheel turned away from the user (positive y) scrolls up, towards a smaller offset; Shift turns it sideways
    math::Float2 delta = steps * -ScrollBar::step(*this);
    if (modifiers.shift)
        delta = { delta.x + delta.y, 0.0f };
    bool scrolled = false;
    if (m_horizontalMode != ScrollMode::Disabled && delta.x != 0.0f)
        scrolled = m_horizontal.scrollBy(delta.x) || scrolled;
    if (m_verticalMode != ScrollMode::Disabled && delta.y != 0.0f)
        scrolled = m_vertical.scrollBy(delta.y) || scrolled;
    return scrolled;
}

void ScrollContainer::descendantFocused(const Control& control)
{
    if (m_followFocus)
        ensureVisible(control);
}
}
