// aegis.ui:drawing: the drawing helpers the controls' implementation units share.
// An implementation partition: aegis.ui's own, kept out of what its importers see.
module aegis.ui:drawing;
import std;
import aegis.math;
import :control;
import :draw_list;
import :geometry;
import :theme;

namespace aegis::ui
{
// `rect` (pixels) less `margins` (UI units) on each edge, never below a size of zero
auto inset(const Rect& rect, const Sides& margins, float scale) -> Rect
{
    const math::Float2 start{ rect.left() + margins.left * scale, rect.top() + margins.top * scale };
    const math::Float2 size{ rect.size.x - (margins.left + margins.right) * scale, rect.size.y - (margins.top + margins.bottom) * scale };
    return Rect{ .position = start, .size = math::max(size, math::Float2{}) };
}

// The width and height `box`'s content margins take, in UI units; zero without a box
auto marginsSize(const StyleBox* box) -> math::Float2
{
    if (!box)
        return {};
    const Sides& margins = contentMargins(*box);
    return { margins.left + margins.right, margins.top + margins.bottom };
}

// The control's `focus` style box over its rectangle, while it has the focus
void drawFocus(const Control& control, DrawList& list)
{
    if (!control.hasFocus())
        return;
    if (const StyleBox* focus = control.themeStyleBox("focus"))
        list.addStyleBox(control.rect(), *focus);
}
}
