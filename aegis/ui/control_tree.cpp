module aegis.ui;
import std;
import aegis.math;

namespace aegis::ui
{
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

auto scaleFactor(const ScaleSettings& settings, math::Float2 targetSize, float contentScale) -> float
{
    switch (settings.mode)
    {
    case ScaleMode::ReferenceResolution:
    {
        const math::Float2 reference = settings.referenceSize;
        if (reference.x <= 0.0f || reference.y <= 0.0f || targetSize.x <= 0.0f || targetSize.y <= 0.0f)
            return 1.0f;
        const float match = std::clamp(settings.match, 0.0f, 1.0f);
        const float width = std::log2(targetSize.x / reference.x);
        const float height = std::log2(targetSize.y / reference.y);
        return std::exp2(std::lerp(width, height, match));
    }
    case ScaleMode::Dpi:
        return contentScale > 0.0f ? contentScale : 1.0f;
    }
    return 1.0f;
}

void ControlTree::layout(math::Float2 targetSize, float contentScale)
{
    if (targetSize.x <= 0.0f || targetSize.y <= 0.0f)
        return;
    m_scale = scaleFactor(m_settings, targetSize, contentScale);
    if (!m_root.visible())
        return;
    m_root.updateMinimumSizes();
    m_root.m_rect = Rect{ .position = {}, .size = targetSize };
    m_root.layoutChildren(m_scale);
}

auto ControlTree::contains(const Control& control) const -> bool
{
    return isWithin(control, m_root);
}

auto ControlTree::moveControl(Control& control, Control& newParent, std::optional<std::size_t> index) -> std::expected<void, Error>
{
    if (!contains(control))
        return makeError(ErrorCode::NotInTree, std::format("control '{}' is not in this tree", control.name()));
    if (!contains(newParent))
        return makeError(ErrorCode::NotInTree, std::format("the new parent '{}' is not in this tree", newParent.name()));
    if (&control == &m_root)
        return makeError(ErrorCode::InvalidMove, "the root control has no parent to move from");
    if (isWithin(newParent, control))
        return makeError(ErrorCode::InvalidMove, std::format("control '{}' cannot move into itself or its subtree", control.name()));

    std::unique_ptr<Control> moved = control.parent()->removeChild(control);
    newParent.insertChild(index.value_or(newParent.children().size()), std::move(moved));
    return {};
}
}
