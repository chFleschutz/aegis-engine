// aegis.ui:rects: the rectangle and ancestor tests the implementation units share, so that drawing and hit testing
// clip to one rectangle and take the same edges of it.
// An implementation partition: aegis.ui's own, kept out of what its importers see.
module aegis.ui:rects;
import std;
import aegis.math;
import :control;
import :geometry;

namespace aegis::ui
{
// Whether `point` is in `rect`: the left and top edges are inside, the right and bottom ones outside
inline auto inside(const Rect& rect, math::Float2 point) -> bool
{
    return point.x >= rect.left() && point.x < rect.right() && point.y >= rect.top() && point.y < rect.bottom();
}

// The part `a` and `b` share; of size zero on an axis where they don't overlap
inline auto intersect(const Rect& a, const Rect& b) -> Rect
{
    const float left = std::max(a.left(), b.left());
    const float top = std::max(a.top(), b.top());
    const float right = std::min(a.right(), b.right());
    const float bottom = std::min(a.bottom(), b.bottom());
    return { .position = { left, top }, .size = { std::max(right - left, 0.0f), std::max(bottom - top, 0.0f) } };
}

// Whether `control` is `ancestor` or below it
inline auto isWithin(const Control& control, const Control& ancestor) -> bool
{
    for (const Control* current = &control; current; current = current->parent())
    {
        if (current == &ancestor)
            return true;
    }
    return false;
}
}
