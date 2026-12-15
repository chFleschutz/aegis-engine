module aegis.editor.core;
import std;
import aegis.core;
import aegis.math;
import aegis.reflect;
import aegis.ui;

namespace aegis::editor
{
namespace
{
// As ui::ControlTree::handleInput hit-tests: the left and top edges inside, the right and bottom ones outside
auto contains(const ui::Rect& rect, math::Float2 point) -> bool
{
    return point.x >= rect.left() && point.x < rect.right() && point.y >= rect.top() && point.y < rect.bottom();
}

auto intersect(const ui::Rect& a, const ui::Rect& b) -> ui::Rect
{
    const math::Float2 start{ std::max(a.left(), b.left()), std::max(a.top(), b.top()) };
    const math::Float2 end{ std::min(a.right(), b.right()), std::min(a.bottom(), b.bottom()) };
    return ui::Rect{ .position = start, .size = math::max(end - start, math::Float2{}) };
}

// Walks the visible tree in draw order; the last control under the point is the topmost
void pickIn(const ui::Control& control, math::Float2 point, const std::optional<ui::Rect>& clip, std::optional<ui::ControlId>& picked)
{
    if (!control.visible())
        return;
    if (contains(control.rect(), point) && (!clip || contains(*clip, point)))
        picked = control.id();
    std::optional<ui::Rect> childClip = clip;
    if (control.clipChildren())
        childClip = clip ? intersect(*clip, control.rect()) : control.rect();
    for (const auto& child : control.children())
        pickIn(*child, point, childClip, picked);
}

// The offset fields of ui::Control, by edge (registered by ui::registerControls)
constexpr std::array offsetFields{
    std::pair{ "offsetLeft", &ui::Sides::left },
    std::pair{ "offsetTop", &ui::Sides::top },
    std::pair{ "offsetRight", &ui::Sides::right },
    std::pair{ "offsetBottom", &ui::Sides::bottom },
};

// One axis of draggedOffsets: the edges 'low' (left or top) and 'high', moved by 'travel' UI units
void dragAxis(float& low, float& high, bool moveLow, bool moveHigh, float travel, std::optional<float> snap)
{
    const auto snapped = [snap](float value) { return snap ? snapTo(value, *snap) : value; };
    if (moveLow && moveHigh)
    {
        const float moved = snapped(low + travel);
        high += moved - low;
        low = moved;
        return;
    }
    if (moveLow)
        low = snapped(low + travel);
    if (moveHigh)
        high = snapped(high + travel);
}
}

auto pickControl(const ui::ControlTree& tree, math::Float2 point) -> std::optional<ui::ControlId>
{
    std::optional<ui::ControlId> picked;
    pickIn(tree.root(), point, std::nullopt, picked);
    return picked;
}

auto shownByLayout(const ui::Control& control) -> bool
{
    for (const auto* current = &control; current; current = current->parent())
    {
        if (!current->visible())
            return false;
    }
    return true;
}

auto canDragControl(const ui::Control& control) -> bool
{
    return control.parent() && !control.parent()->placesChildren();
}

auto draggedControls(const ui::ControlTree& tree, const ControlSelection& selection) -> std::vector<ui::ControlId>
{
    auto controls = selectedRootsBelowRoot(tree, selection);
    std::erase_if(controls, [&tree](ui::ControlId id) {
        const auto* control = tree.find(id);
        return !control || !canDragControl(*control);
    });
    return controls;
}

auto handlePosition(const ui::Rect& rect, ControlEdges handle) -> math::Float2
{
    const auto along = [](float low, float high, bool atLow, bool atHigh) { return atLow ? low : (atHigh ? high : (low + high) * 0.5f); };
    return {
        along(rect.left(), rect.right(), core::hasFlag(handle, ControlEdges::Left), core::hasFlag(handle, ControlEdges::Right)),
        along(rect.top(), rect.bottom(), core::hasFlag(handle, ControlEdges::Top), core::hasFlag(handle, ControlEdges::Bottom)),
    };
}

auto handleAt(const ui::Rect& rect, math::Float2 point, float radius) -> ControlEdges
{
    ControlEdges found{ ControlEdges::None };
    float nearest = radius;
    for (const auto handle : resizeHandles)
    {
        const float distance = math::length(handlePosition(rect, handle) - point);
        if (distance <= nearest)
        {
            nearest = distance;
            found = handle;
        }
    }
    return found;
}

auto snapTo(float value, float step) -> float
{
    if (step <= 0.0f)
        return value;
    return std::round(value / step) * step;
}

auto draggedOffsets(const ui::Sides& start, ControlEdges edges, math::Float2 travel, float scale, std::optional<float> snap) -> ui::Sides
{
    const float unit = scale > 0.0f ? scale : 1.0f;
    ui::Sides offsets = start;
    dragAxis(offsets.left, offsets.right, core::hasFlag(edges, ControlEdges::Left), core::hasFlag(edges, ControlEdges::Right), travel.x / unit, snap);
    dragAxis(offsets.top, offsets.bottom, core::hasFlag(edges, ControlEdges::Top), core::hasFlag(edges, ControlEdges::Bottom), travel.y / unit, snap);
    return offsets;
}

auto controlDragTitle(bool resize, std::size_t count, std::string_view name) -> std::string
{
    const auto* verb = resize ? "Resize" : "Move";
    if (count == 1)
        return std::format("{} '{}'", verb, name);
    return std::format("{} {} controls", verb, count);
}

auto setControlOffsets(const EditWorld& world, UndoStack& history, std::uint64_t document, std::span<const ControlOffsets> offsets, std::string title,
    bool continuous) -> std::expected<void, Error>
{
    auto* edited = world.uiDocuments ? world.uiDocuments->find(document) : nullptr;
    if (!edited)
        return makeError(ErrorCode::MissingDocument, std::format("the UI document {:016x} is not open in the editor", document));
    const UndoGroup group{ history, std::move(title), continuous };
    for (const auto& [id, wanted] : offsets)
    {
        const auto* control = edited->tree().find(id);
        if (!control)
            return makeError(ErrorCode::MissingControl, std::format("'{}' has no control {:016x}", edited->fileName(), id.value));
        const ui::Sides current = control->offsets();
        for (const auto& [field, edge] : offsetFields)
        {
            if (current.*edge == wanted.*edge)
                continue;
            if (auto done = editControlFields(world, history, document, std::array{ id }, field, reflect::Value{ wanted.*edge }, continuous); !done)
                return done;
        }
    }
    return {};
}
}
