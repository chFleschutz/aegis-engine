module aegis.ui;
import std;
import aegis.math;

namespace aegis::ui
{
namespace
{
auto inside(const Rect& rect, math::Float2 point) -> bool
{
    return point.x >= rect.left() && point.x < rect.right() && point.y >= rect.top() && point.y < rect.bottom();
}
}

auto ScrollBar::width(const Control& owner) -> float
{
    return owner.themeConstant("scrollBarWidth", ControlState::Normal, themeType).value_or(8.0f);
}

auto ScrollBar::step(const Control& owner) -> float
{
    return owner.themeConstant("scrollStep", ControlState::Normal, themeType).value_or(48.0f);
}

void ScrollBar::setRange(float content, float viewport)
{
    m_content = std::max(content, 0.0f);
    m_viewport = std::max(viewport, 0.0f);
    m_offset = std::clamp(m_offset, 0.0f, maxOffset());
}

auto ScrollBar::scrollBy(float delta) -> bool
{
    const float moved = std::clamp(m_offset + delta, 0.0f, maxOffset());
    if (moved == m_offset)
        return false;
    m_offset = moved;
    return true;
}

void ScrollBar::show(const Rect& track)
{
    m_shown = true;
    m_track = track;
}

void ScrollBar::hide()
{
    m_shown = false;
    m_dragging = false;
}

auto ScrollBar::grabber() const -> Rect
{
    const std::size_t along = axis();
    const float length = m_track.size[along];
    const float share = m_content > 0.0f ? std::min(m_viewport / m_content, 1.0f) : 1.0f;
    const float grabberLength = std::min(std::max(length * share, m_track.size[1 - along]), length);
    const float most = maxOffset();
    const float place = most > 0.0f ? std::clamp(m_offset / most, 0.0f, 1.0f) : 0.0f;
    Rect placed = m_track;
    placed.position[along] += (length - grabberLength) * place;
    placed.size[along] = grabberLength;
    return placed;
}

auto ScrollBar::contains(math::Float2 point) const -> bool
{
    return m_shown && inside(m_track, point);
}

void ScrollBar::pointerMoved(math::Float2 position)
{
    m_pointer = position;
}

auto ScrollBar::pointerPressed(math::Float2 position) -> bool
{
    m_pointer = position;
    m_dragging = false;
    if (!contains(position))
        return false;
    const std::size_t along = axis();
    const Rect taken = grabber();
    const float at = position[along];
    if (at >= taken.position[along] && at < taken.position[along] + taken.size[along])
    {
        m_dragging = true;
        m_grabOffset = at - taken.position[along];
        m_dragPosition = at;
    }
    else
    {
        scrollBy(at < taken.position[along] ? -m_viewport : m_viewport);
    }
    return true;
}

auto ScrollBar::pointerDragged(math::Float2 position) -> bool
{
    m_pointer = position;
    const std::size_t along = axis();
    // Only a move changes the offset: taking the grabber and holding it still keeps the offset as it is
    if (!m_dragging || position[along] == m_dragPosition)
        return false;
    m_dragPosition = position[along];
    const float travel = m_track.size[along] - grabber().size[along];
    if (travel <= 0.0f)
        return false;
    const float place = std::clamp((position[along] - m_grabOffset - m_track.position[along]) / travel, 0.0f, 1.0f);
    const float moved = place * maxOffset();
    if (moved == m_offset)
        return false;
    m_offset = moved;
    return true;
}

void ScrollBar::pointerReleased()
{
    m_dragging = false;
}

void ScrollBar::draw(const Control& owner, DrawList& list) const
{
    if (!m_shown)
        return;
    const ControlState state = owner.disabled() ? ControlState::Disabled : ControlState::Normal;
    if (const StyleBox* scroll = owner.themeStyleBox("scroll", state, themeType))
        list.addStyleBox(m_track, *scroll);

    const Rect taken = grabber();
    std::string_view name = "grabber";
    if (dragging(owner))
        name = "grabberPressed";
    else if (owner.isHovered() && m_pointer && inside(taken, *m_pointer))
        name = "grabberHighlight";
    if (const StyleBox* box = owner.themeStyleBox(name, state, themeType))
        list.addStyleBox(taken, *box);
}
}
