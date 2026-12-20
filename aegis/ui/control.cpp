module aegis.ui;
import std;
import aegis.math;

namespace aegis::ui
{
namespace
{
// Where a child of `align` sits in a slot from `start` of length `length`, at its minimum size `minimum` (pixels):
// its start and length on that axis. A slot below the minimum size keeps the minimum and overflows.
auto fitAxis(SizeAlign align, float start, float length, float minimum) -> std::pair<float, float>
{
    switch (align)
    {
    case SizeAlign::Fill: return { start, std::max(length, minimum) };
    case SizeAlign::Start: return { start, minimum };
    case SizeAlign::Center: return { start + (length - minimum) * 0.5f, minimum };
    case SizeAlign::End: return { start + length - minimum, minimum };
    }
    return { start, length };
}
}

auto presetAnchors(AnchorPreset preset) -> Sides
{
    switch (preset)
    {
    case AnchorPreset::TopLeft: return { 0.0f, 0.0f, 0.0f, 0.0f };
    case AnchorPreset::TopRight: return { 1.0f, 0.0f, 1.0f, 0.0f };
    case AnchorPreset::BottomLeft: return { 0.0f, 1.0f, 0.0f, 1.0f };
    case AnchorPreset::BottomRight: return { 1.0f, 1.0f, 1.0f, 1.0f };
    case AnchorPreset::Center: return { 0.5f, 0.5f, 0.5f, 0.5f };
    case AnchorPreset::TopWide: return { 0.0f, 0.0f, 1.0f, 0.0f };
    case AnchorPreset::BottomWide: return { 0.0f, 1.0f, 1.0f, 1.0f };
    case AnchorPreset::LeftWide: return { 0.0f, 0.0f, 0.0f, 1.0f };
    case AnchorPreset::RightWide: return { 1.0f, 0.0f, 1.0f, 1.0f };
    case AnchorPreset::FullRect: return { 0.0f, 0.0f, 1.0f, 1.0f };
    }
    return {};
}

void Control::setAnchors(AnchorPreset preset)
{
    m_anchors = presetAnchors(preset);
}

auto Control::themeState() const -> ControlState
{
    if (m_disabled)
        return ControlState::Disabled;
    if (m_pressed && m_hovered)
        return ControlState::Pressed;
    if (m_hovered)
        return ControlState::Hover;
    if (m_focused)
        return ControlState::Focused;
    return ControlState::Normal;
}

auto Control::removeChild(const Control& child) -> std::unique_ptr<Control>
{
    std::unique_ptr<Control> removed = detachChild(child);
    if (removed)
        removed->clearInputState();
    return removed;
}

auto Control::detachChild(const Control& child) -> std::unique_ptr<Control>
{
    auto found = std::ranges::find(m_children, &child, &std::unique_ptr<Control>::get);
    if (found == m_children.end())
        return nullptr;
    std::unique_ptr<Control> removed = std::move(*found);
    m_children.erase(found);
    removed->m_parent = nullptr;
    return removed;
}

void Control::clearInputState()
{
    m_hovered = false;
    m_pressed = false;
    m_focused = false;
    for (const auto& child : m_children)
        child->clearInputState();
}

void Control::pointerPressed(math::Float2 position, std::uint32_t clicks, InputModifiers modifiers, InputResponse& response)
{
    static_cast<void>(position);
    static_cast<void>(clicks);
    static_cast<void>(modifiers);
    static_cast<void>(response);
}

void Control::pointerDragged(math::Float2 position, InputResponse& response)
{
    static_cast<void>(position);
    static_cast<void>(response);
}

void Control::pointerReleased(bool over, InputResponse& response)
{
    static_cast<void>(over);
    static_cast<void>(response);
}

void Control::pointerMoved(math::Float2 position)
{
    static_cast<void>(position);
}

auto Control::wheelMoved(math::Float2 steps, InputModifiers modifiers) -> bool
{
    static_cast<void>(steps);
    static_cast<void>(modifiers);
    return false;
}

void Control::keyPressed(InputKey key, InputModifiers modifiers, InputResponse& response)
{
    static_cast<void>(key);
    static_cast<void>(modifiers);
    static_cast<void>(response);
}

void Control::textEntered(std::string_view text, InputResponse& response)
{
    static_cast<void>(text);
    static_cast<void>(response);
}

void Control::pasted(std::string_view text, InputResponse& response)
{
    static_cast<void>(text);
    static_cast<void>(response);
}

void Control::descendantFocused(const Control& control)
{
    static_cast<void>(control);
}

void Control::emit(InputResponse& response, ControlEventKind kind, float value) const
{
    response.events.push_back(ControlEvent{ .control = m_id, .kind = kind, .value = value });
}

void Control::emit(InputResponse& response, ControlEventKind kind, std::string text) const
{
    response.events.push_back(ControlEvent{ .control = m_id, .kind = kind, .text = std::move(text) });
}

void Control::placeChildren(float scale)
{
    const Rect& parent = m_rect;
    for (const auto& child : m_children)
    {
        if (!child->m_visible)
            continue;
        const Sides& anchors = child->m_anchors;
        const Sides& offsets = child->m_offsets;
        const float left = parent.left() + anchors.left * parent.size.x + offsets.left * scale;
        const float top = parent.top() + anchors.top * parent.size.y + offsets.top * scale;
        const float right = parent.left() + anchors.right * parent.size.x + offsets.right * scale;
        const float bottom = parent.top() + anchors.bottom * parent.size.y + offsets.bottom * scale;
        const math::Float2 minimum = child->m_minimumSize * scale;
        setChildRect(*child, Rect{
                                 .position = { left, top },
                                 .size = { std::max(right - left, minimum.x), std::max(bottom - top, minimum.y) },
                             });
    }
}

void Control::fitChild(Control& child, const Rect& slot, float scale)
{
    const math::Float2 minimum = child.m_minimumSize * scale;
    const auto [x, width] = fitAxis(child.m_horizontal.align, slot.left(), slot.size.x, minimum.x);
    const auto [y, height] = fitAxis(child.m_vertical.align, slot.top(), slot.size.y, minimum.y);
    child.m_rect = Rect{ .position = { x, y }, .size = { width, height } };
}

auto Control::updateMinimumSizes() -> bool
{
    bool changed = false;
    for (const auto& child : m_children)
    {
        if (child->m_visible && child->updateMinimumSizes())
            changed = true;
    }
    const math::Float2 minimum = math::max(m_customMinimumSize, contentMinimumSize());
    if (minimum != m_minimumSize)
        changed = true;
    m_minimumSize = minimum;
    return changed;
}

void Control::layoutChildren(float scale)
{
    placeChildren(scale);
    for (const auto& child : m_children)
    {
        if (child->m_visible)
            child->layoutChildren(scale);
    }
}
}
