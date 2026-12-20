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

// A press counts on from the last one on its control within this many seconds and pixels of it
constexpr double CLICK_INTERVAL = 0.4;
constexpr float CLICK_DISTANCE = 4.0f;

// The keys a focused control may read, in the order Control::keyPressed gets them: every key but the tree's own, Tab
// and Escape
constexpr std::array CONTROL_KEYS{
    InputKey::Enter,
    InputKey::Space,
    InputKey::Left,
    InputKey::Right,
    InputKey::Up,
    InputKey::Down,
    InputKey::Home,
    InputKey::End,
    InputKey::PageUp,
    InputKey::PageDown,
    InputKey::Backspace,
    InputKey::Delete,
    InputKey::SelectAll,
    InputKey::Copy,
    InputKey::Cut,
};
constexpr InputKey ALL_CONTROL_KEYS = std::ranges::fold_left(CONTROL_KEYS, InputKey::None, std::bit_or{});
constexpr InputKey ALL_KEYS = ALL_CONTROL_KEYS | InputKey::Tab | InputKey::Escape;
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
            childClip = clip ? intersect(*clip, control.childClip()) : control.childClip();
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

void ControlTree::setFocus(Control* control)
{
    if (control)
    {
        if (!contains(*control) || control->disabled() || control->focusMode() == FocusMode::None)
            return;
        for (const Control* each = control; each; each = each->parent())
        {
            if (!each->visible())
                return;
        }
    }
    std::vector<Control*> pending{ m_root.get() };
    while (!pending.empty())
    {
        Control* each = pending.back();
        pending.pop_back();
        each->m_focused = false;
        for (const auto& child : each->children())
            pending.push_back(child.get());
    }
    if (control)
        control->m_focused = true;
}

auto ControlTree::countClicks(const Control* control, math::Float2 position, double time) -> std::uint32_t
{
    const double since = time - m_lastPress.time;
    const bool countsOn = control && control == m_lastPress.control && since >= 0.0 && since <= CLICK_INTERVAL && math::distance(position, m_lastPress.position) <= CLICK_DISTANCE;
    const std::uint32_t clicks = countsOn ? m_lastPress.clicks + 1 : 1;
    m_lastPress = LastPress{ .control = control, .position = position, .time = time, .clicks = clicks };
    return clicks;
}

auto ControlTree::handleInput(const InputFrame& frame) -> InputResult
{
    InputWalk walk;
    walk.visit(*m_root, std::nullopt);
    Control*& focused = walk.focused;
    Control*& pressed = walk.pressed;

    auto moveFocus = [&focused](Control* control) {
        if (focused == control)
            return;
        if (focused)
            focused->m_focused = false;
        focused = control;
        if (!focused)
            return;
        focused->m_focused = true;
        for (Control* ancestor = focused->parent(); ancestor; ancestor = ancestor->parent())
            ancestor->descendantFocused(*focused);
    };
    auto endPress = [&pressed] {
        if (pressed)
            pressed->m_pressed = false;
        pressed = nullptr;
    };

    InputResult result;
    InputResponse response;
    const InputModifiers modifiers{ .shift = frame.shiftDown };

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
            Control* target = hit && !hit->disabled() ? hit : nullptr;
            const std::uint32_t clicks = countClicks(target, *frame.cursor, frame.time);
            if (target)
            {
                pressed = target;
                pressed->m_pressed = true;
                captured = true;
                if (target->focusMode() != FocusMode::None)
                    moveFocus(target);
                target->pointerPressed(*frame.cursor, clicks, modifiers, response);
            }
            else
            {
                moveFocus(nullptr);
            }
        }
        if (pressed)
        {
            pressed->pointerDragged(*frame.cursor, response);
            if (frame.primaryReleased)
            {
                Control* released = pressed;
                endPress();
                released->pointerReleased(hit == released, response);
            }
        }
    }
    Control* hovered = pressed ? (hit == pressed ? hit : nullptr) : hit;
    if (hovered && !hovered->disabled())
    {
        hovered->m_hovered = true;
        if (!pressed)
            hovered->pointerMoved(*frame.cursor);
    }
    result.pointerConsumed = m_modal || hit != nullptr || captured;

    // The wheel: up from the hit target until a control scrolls
    if (hit && frame.wheel != math::Float2{})
    {
        for (Control* control = hit; control; control = control->parent())
        {
            if (!control->disabled() && control->wheelMoved(frame.wheel, modifiers))
                break;
        }
    }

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
            moveFocus(order[static_cast<std::size_t>(next)]);
        }
    }
    // The control these keys go to takes text: every key of the frame is the UI's, even when Escape drops the focus
    const bool textFocus = focused && focused->takesText();
    if (focused)
    {
        if (textFocus && !frame.text.empty())
            focused->textEntered(frame.text, response);
        if (textFocus && frame.paste && !frame.paste->empty())
            focused->pasted(*frame.paste, response);
        const InputKey read = frame.keysPressed & focused->keysRead();
        for (const InputKey key : CONTROL_KEYS)
        {
            if (core::hasFlag(read, key))
                focused->keyPressed(key, modifiers, response);
        }
    }
    if (core::hasFlag(frame.keysPressed, InputKey::Escape))
    {
        // A text field lets go of the focus first, modal or not. Otherwise a modal tree cancels, and a HUD lets go of
        // the focus and leaves Escape to the game (its pause, say)
        if (m_modal && !textFocus)
            response.events.push_back(ControlEvent{ .control = m_root->id(), .kind = ControlEventKind::Cancel });
        else
            moveFocus(nullptr);
    }
    result.keyboardConsumed = m_modal;
    result.textFocus = textFocus;
    if (textFocus)
        result.keysConsumed = ALL_KEYS;
    else if (focused)
        result.keysConsumed = InputKey::Tab | (focused->keysRead() & ALL_CONTROL_KEYS);
    result.events = std::move(response.events);
    result.clipboard = std::move(response.clipboard);
    return result;
}
}
