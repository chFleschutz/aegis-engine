module aegis.ui;
import std;
import aegis.math;

namespace aegis::ui
{
auto popupRect(const Rect& anchor, math::Float2 size, const Rect& bounds) -> Rect
{
    const float below = std::max(bounds.bottom() - anchor.bottom(), 0.0f);
    const float above = std::max(anchor.top() - bounds.top(), 0.0f);
    float y = anchor.bottom();
    float height = size.y;
    if (size.y > below)
    {
        if (size.y <= above)
            y = anchor.top() - size.y;
        else if (above > below)
        {
            height = above;
            y = anchor.top() - above;
        }
        else
            height = below;
    }
    const float width = std::min(size.x, bounds.size.x);
    const float x = std::clamp(anchor.left(), bounds.left(), bounds.right() - width);
    return Rect{ .position = { x, y }, .size = { width, height } };
}

auto Control::shown() const -> bool
{
    return m_visible && (!m_popup || static_cast<const Popup*>(this)->isOpen());
}

auto Control::isOpenPopup() const -> bool
{
    return m_popup && static_cast<const Popup*>(this)->isOpen();
}

Popup::Popup()
{
    m_popup = true;
    setMouseFilter(MouseFilter::Stop);
}

void Popup::open(const Rect& anchor)
{
    if (!visible())
        return;
    m_anchor = anchor;
    if (!m_open)
        m_order = 0;
    m_open = true;
}

void Popup::close()
{
    m_open = false;
}

void Popup::draw(DrawList& list) const
{
    if (const StyleBox* panel = themeStyleBox("panel"))
        list.addStyleBox(rect(), *panel);
}

auto Popup::contentMinimumSize() const -> math::Float2
{
    math::Float2 largest;
    for (const Control* child : placedChildren())
        largest = math::max(largest, child->minimumSize());
    return largest;
}
}
