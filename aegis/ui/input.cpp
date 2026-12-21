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

auto inside(const Rect& rect, math::Float2 point) -> bool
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
    return inside(candidate.control->rect(), point) && (!candidate.clip || inside(*candidate.clip, point));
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

namespace
{
// Whether `control` is `ancestor` or below it
auto isWithin(const Control& control, const Control& ancestor) -> bool
{
    for (const Control* current = &control; current; current = current->parent())
    {
        if (current == &ancestor)
            return true;
    }
    return false;
}
}

// Walks the tree in draw order: the shown controls become candidates, and controls that may no longer have input
// state (hidden, in a closed popup, disabled, a second focus or press) lose it. An open popup below the control a walk
// starts at is left for a walk of its own.
class InputWalk
{
public:
    std::vector<Candidate> candidates;
    Control* focused{ nullptr };
    Control* pressed{ nullptr };

    void visit(Control& control, const std::optional<Rect>& clip, bool start = true)
    {
        if (!control.shown())
        {
            control.clearInputState();
            return;
        }
        if (!start && control.isOpenPopup())
            return;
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
        control.forEachChild([&](Control& child) { visit(child, childClip, false); });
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
        control->forEachChild([&pending](const Control& child) { pending.push_back(&child); });
    }
    return nullptr;
}

void ControlTree::setFocus(Control* control)
{
    if (control && !canFocus(*control))
        return;
    focusOnly(control);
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
    updatePopups();
    const bool popupsOpen = !m_popups.empty();

    // The tree, then each open popup on its own, cut to its rectangle: the topmost popup's controls are the last
    // candidates, hit first
    const auto walkTree = [this] {
        InputWalk tree;
        tree.visit(*m_root, std::nullopt);
        for (const OpenPopup& open : m_popups)
            tree.visit(*open.popup, open.popup->rect());
        return tree;
    };
    InputWalk walk = walkTree();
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
        // Up to the nearest popup: the controls below a popup never scroll for one in it
        for (Control* each = focused; !each->m_popup && each->parent();)
        {
            each = each->parent();
            each->descendantFocused(*focused);
        }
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
    const auto hitTarget = [&walk, &frame]() -> Control* {
        if (!frame.cursor)
            return nullptr;
        for (const Candidate& candidate : walk.candidates | std::views::reverse)
        {
            if (candidate.control->mouseFilter() == MouseFilter::Stop && hits(candidate, *frame.cursor))
                return candidate.control;
        }
        return nullptr;
    };
    Control* hit = hitTarget();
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
        // A press outside the topmost popup closes the popups it is outside of, and presses nothing
        std::size_t keep = m_popups.size();
        if (frame.primaryPressed)
        {
            while (keep > 0 && !inside(m_popups[keep - 1].popup->rect(), *frame.cursor))
                --keep;
        }
        if (keep < m_popups.size())
        {
            closePopups(keep);
            countClicks(nullptr, *frame.cursor, frame.time);
            // The closed popups' controls are candidates no more
            walk = walkTree();
            hit = hitTarget();
        }
        else if (frame.primaryPressed)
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
    result.pointerConsumed = m_modal || popupsOpen || hit != nullptr || captured;

    // The wheel: up from the hit target until a control scrolls, a popup the last asked
    if (hit && frame.wheel != math::Float2{})
    {
        for (Control* control = hit; control; control = control->m_popup ? nullptr : control->parent())
        {
            if (!control->disabled() && control->wheelMoved(frame.wheel, modifiers))
                break;
        }
    }

    // The keyboard
    // A hook may have closed or removed a popup since the frame began
    const Popup* topmost = topmostPopup();
    focused = this->focused();
    if (core::hasFlag(frame.keysPressed, InputKey::Tab))
    {
        // The tab stops, and the focused control where it sits among them when it is none (focus mode Click), so
        // Tab moves on from there; within the topmost popup while one is open
        std::vector<Control*> order;
        for (const Candidate& candidate : walk.candidates)
        {
            if (topmost && !isWithin(*candidate.control, *topmost))
                continue;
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
        // A text field lets go of the focus first, modal or not, unless a popup it is not in is open: then the topmost
        // popup closes, and the field keeps its focus (an autocompletion's list over its field). Otherwise a modal tree
        // cancels, and a HUD lets go of the focus and leaves Escape to the game (its pause, say)
        if (topmost && !(textFocus && isWithin(*focused, *topmost)))
        {
            closePopups(m_popups.size() - 1);
            focused = this->focused();
        }
        else if (m_modal && !textFocus)
            response.events.push_back(ControlEvent{ .control = m_root->id(), .kind = ControlEventKind::Cancel });
        else
            moveFocus(nullptr);
    }
    result.keyboardConsumed = m_modal || popupsOpen;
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
