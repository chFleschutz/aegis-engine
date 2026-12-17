module aegis.ui;
import std;
import aegis.core;
import aegis.math;

namespace aegis::ui
{
namespace
{
// A visible control and the rectangle its ancestors clip it to, if any: one hit test candidate.
struct Candidate
{
    Control* control{ nullptr };
    std::optional<Rect> clip;
};

auto contains(const Rect& rect, math::Float2 point) -> bool
{
    return point.x >= rect.left() && point.x < rect.right() && point.y >= rect.top() && point.y < rect.bottom();
}

auto intersect(const Rect& a, const Rect& b) -> Rect
{
    const math::Float2 start{ std::max(a.left(), b.left()), std::max(a.top(), b.top()) };
    const math::Float2 end{ std::min(a.right(), b.right()), std::min(a.bottom(), b.bottom()) };
    return Rect{ .position = start, .size = math::max(end - start, math::Float2{}) };
}

auto hits(const Candidate& candidate, math::Float2 point) -> bool
{
    return contains(candidate.control->rect(), point) && (!candidate.clip || contains(*candidate.clip, point));
}

// Whether Tab may move the focus to the control
auto tabStop(const Control& control) -> bool
{
    return control.focusMode() == FocusMode::All && !control.disabled();
}
}

// Walks the tree in draw order: the visible controls become candidates, and controls that may no longer have input
// state (hidden, disabled, a second focus or press) lose it.
class InputWalk
{
public:
    std::vector<Candidate> candidates;
    Control* focused{ nullptr };
    Control* pressed{ nullptr };

    void visit(Control& control, const std::optional<Rect>& clip)
    {
        if (!control.visible())
        {
            control.clearInputState();
            return;
        }
        control.m_hovered = false;
        if (control.m_disabled)
        {
            control.m_pressed = false;
            control.m_focused = false;
        }
        if (control.m_focused && (focused || control.focusMode() == FocusMode::None))
            control.m_focused = false;
        if (control.m_focused)
            focused = &control;
        if (control.m_pressed && pressed)
            control.m_pressed = false;
        if (control.m_pressed)
            pressed = &control;

        candidates.push_back(Candidate{ .control = &control, .clip = clip });
        std::optional<Rect> childClip = clip;
        if (control.clipChildren())
            childClip = clip ? intersect(*clip, control.rect()) : control.rect();
        for (const auto& child : control.children())
            visit(*child, childClip);
    }
};

auto ControlTree::focused() -> Control*
{
    return const_cast<Control*>(std::as_const(*this).focused());
}

auto ControlTree::focused() const -> const Control*
{
    std::vector<const Control*> pending{ m_root.get() };
    while (!pending.empty())
    {
        const Control* control = pending.back();
        pending.pop_back();
        if (control->hasFocus())
            return control;
        for (const auto& child : control->children())
            pending.push_back(child.get());
    }
    return nullptr;
}

auto ControlTree::handleInput(const InputFrame& frame) -> InputResult
{
    InputWalk walk;
    walk.visit(*m_root, std::nullopt);
    Control*& focused = walk.focused;
    Control*& pressed = walk.pressed;

    auto setFocus = [&focused](Control* control) {
        if (focused == control)
            return;
        if (focused)
            focused->m_focused = false;
        focused = control;
        if (focused)
            focused->m_focused = true;
    };
    auto endPress = [&pressed] {
        if (pressed)
            pressed->m_pressed = false;
        pressed = nullptr;
    };

    InputResult result;
    std::vector<ControlEvent>& events = result.events;

    // The pointer
    Control* hit = nullptr;
    if (frame.cursor)
    {
        for (const Candidate& candidate : walk.candidates | std::views::reverse)
        {
            if (candidate.control->mouseFilter() == MouseFilter::Stop && hits(candidate, *frame.cursor))
            {
                hit = candidate.control;
                break;
            }
        }
    }
    // A press already held takes the pointer, unless the cursor has left the tree
    bool captured = frame.cursor && pressed;
    if (!frame.cursor)
    {
        endPress();
    }
    else
    {
        // A press whose release the host never reported ends without one
        if (pressed && (frame.primaryPressed || (!frame.primaryDown && !frame.primaryReleased)))
            endPress();
        if (frame.primaryPressed)
        {
            if (hit && !hit->disabled())
            {
                pressed = hit;
                pressed->m_pressed = true;
                captured = true;
                if (hit->focusMode() != FocusMode::None)
                    setFocus(hit);
                hit->pointerPressed(*frame.cursor, events);
            }
            else
            {
                setFocus(nullptr);
            }
        }
        if (pressed)
        {
            pressed->pointerDragged(*frame.cursor, events);
            if (frame.primaryReleased)
            {
                Control* released = pressed;
                endPress();
                released->pointerReleased(hit == released, events);
            }
        }
    }
    Control* hovered = pressed ? (hit == pressed ? hit : nullptr) : hit;
    if (hovered && !hovered->disabled())
        hovered->m_hovered = true;
    result.pointerConsumed = m_modal || hit != nullptr || captured;

    // The keyboard
    if (core::hasFlag(frame.keysPressed, InputKey::Tab))
    {
        // The tab stops, and the focused control where it sits among them when it is none (focus mode Click), so
        // Tab moves on from there
        std::vector<Control*> order;
        for (const Candidate& candidate : walk.candidates)
        {
            if (tabStop(*candidate.control) || candidate.control == focused)
                order.push_back(candidate.control);
        }
        if (!order.empty())
        {
            const auto at = std::ranges::find(order, focused);
            const auto count = static_cast<std::ptrdiff_t>(order.size());
            std::ptrdiff_t next = frame.shiftDown ? count - 1 : 0;
            if (at != order.end())
            {
                const std::ptrdiff_t index = at - order.begin();
                next = (index + (frame.shiftDown ? count - 1 : 1)) % count;
            }
            setFocus(order[static_cast<std::size_t>(next)]);
        }
    }
    if (focused)
    {
        for (const InputKey key : { InputKey::Enter, InputKey::Space, InputKey::Left, InputKey::Right })
        {
            if (core::hasFlag(frame.keysPressed, key))
                focused->keyPressed(key, events);
        }
    }
    if (core::hasFlag(frame.keysPressed, InputKey::Escape))
    {
        // A modal tree cancels; a HUD lets go of the focus and leaves Escape to the game (its pause, say)
        if (m_modal)
            events.push_back(ControlEvent{ .control = m_root->id(), .kind = ControlEventKind::Cancel });
        else
            setFocus(nullptr);
    }
    result.keyboardConsumed = m_modal;
    if (focused)
        result.keysConsumed = InputKey::Tab | InputKey::Enter | InputKey::Space | InputKey::Left | InputKey::Right;
    return result;
}
}
