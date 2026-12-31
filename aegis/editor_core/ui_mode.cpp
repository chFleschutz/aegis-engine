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
        childClip = clip ? intersect(*clip, control.childClip()) : control.childClip();
    for (const auto& child : control.children())
        pickIn(*child, point, childClip, picked);
}

// The anchor and offset fields of ui::Control, by edge (registered by ui::registerControls)
using SideFields = std::array<std::pair<const char*, float ui::Sides::*>, 4>;
constexpr SideFields anchorFields{ {
    { "anchorLeft", &ui::Sides::left },
    { "anchorTop", &ui::Sides::top },
    { "anchorRight", &ui::Sides::right },
    { "anchorBottom", &ui::Sides::bottom },
} };
constexpr SideFields offsetFields{ {
    { "offsetLeft", &ui::Sides::left },
    { "offsetTop", &ui::Sides::top },
    { "offsetRight", &ui::Sides::right },
    { "offsetBottom", &ui::Sides::bottom },
} };

// Records a ControlFieldEdit of each of 'fields' of the control 'id' whose value in 'wanted' differs from 'current'
auto writeSides(const EditWorld& world, UndoStack& history, std::uint64_t document, ui::ControlId id, const SideFields& fields, const ui::Sides& current,
    const ui::Sides& wanted, bool continuous) -> std::expected<void, Error>
{
    for (const auto& [field, edge] : fields)
    {
        if (current.*edge == wanted.*edge)
            continue;
        if (auto done = editControlFields(world, history, document, std::array{ id }, field, reflect::Value{ wanted.*edge }, VectorElements::All, continuous); !done)
            return done;
    }
    return {};
}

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

void clickControl(ControlSelection& selection, std::uint64_t document, std::optional<ui::ControlId> picked, bool toggle, bool add)
{
    if (!picked)
    {
        if (!toggle && !add)
            selection.clear();
    }
    else if (toggle)
        selection.toggle(document, *picked);
    else if (add)
        selection.add(document, *picked);
    else
        selection.select(document, *picked);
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
        if (auto done = writeSides(world, history, document, id, offsetFields, control->offsets(), wanted, continuous); !done)
            return done;
    }
    return {};
}

auto dropOffsets(const ui::Rect& parentRect, math::Float2 point, float scale, std::optional<float> snap) -> ui::Sides
{
    auto offsets = offsetsKeepingRect(ui::presetAnchors(ui::AnchorPreset::TopLeft), ui::Rect{ .position = point, .size = {} }, parentRect, scale);
    if (snap)
    {
        offsets.left = offsets.right = snapTo(offsets.left, *snap);
        offsets.top = offsets.bottom = snapTo(offsets.top, *snap);
    }
    return offsets;
}

auto dropControl(const EditWorld& world, UndoStack& history, std::uint64_t document, std::string_view typeName, ui::ControlId parent,
    std::optional<ui::Sides> offsets) -> std::expected<ui::ControlId, Error>
{
    auto* edited = world.uiDocuments ? world.uiDocuments->find(document) : nullptr;
    if (!edited)
        return makeError(ErrorCode::MissingDocument, std::format("the UI document {:016x} is not open in the editor", document));
    const auto* parentControl = edited->tree().find(parent);
    if (!parentControl)
        return makeError(ErrorCode::MissingControl, std::format("'{}' has no control {:016x}", edited->fileName(), parent.value));
    // The add's own title, naming the control as newControlEdit will (by its type's current name, for an alias too)
    const auto* type = world.types.find(typeName);
    const std::string_view name = type ? std::string_view{ type->name } : typeName;
    const UndoGroup group{ history, std::format("Add {} '{}'", name, uniqueChildName(*parentControl, name)) };
    const auto added = addControl(world, history, document, typeName, parent);
    if (!added || !offsets)
        return added;
    const auto* control = edited->tree().find(*added);
    if (!control)
        return makeError(ErrorCode::MissingControl, std::format("'{}' has no control {:016x}", edited->fileName(), added->value));
    const auto anchors = ui::presetAnchors(ui::AnchorPreset::TopLeft);
    if (auto anchored = writeSides(world, history, document, *added, anchorFields, control->anchors(), anchors, false); !anchored)
        return std::unexpected{ anchored.error() };
    if (auto placed = writeSides(world, history, document, *added, offsetFields, control->offsets(), *offsets, false); !placed)
        return std::unexpected{ placed.error() };
    return added;
}

auto anchorPresetName(ui::AnchorPreset preset) -> std::string_view
{
    using enum ui::AnchorPreset;
    switch (preset)
    {
    case TopLeft: return "Top Left";
    case TopRight: return "Top Right";
    case BottomLeft: return "Bottom Left";
    case BottomRight: return "Bottom Right";
    case Center: return "Center";
    case TopWide: return "Top Wide";
    case BottomWide: return "Bottom Wide";
    case LeftWide: return "Left Wide";
    case RightWide: return "Right Wide";
    case FullRect: return "Full Rect";
    }
    return "Custom";
}

auto anchorTitle(ui::AnchorPreset preset, std::size_t count, std::string_view name) -> std::string
{
    if (count == 1)
        return std::format("Anchor '{}' {}", name, anchorPresetName(preset));
    return std::format("Anchor {} controls {}", count, anchorPresetName(preset));
}

auto anchorControls(const EditWorld& world, UndoStack& history, std::uint64_t document, std::span<const ui::ControlId> controls, ui::AnchorPreset preset,
    const FindShownRect& shown) -> std::expected<void, Error>
{
    auto* edited = world.uiDocuments ? world.uiDocuments->find(document) : nullptr;
    if (!edited)
        return makeError(ErrorCode::MissingDocument, std::format("the UI document {:016x} is not open in the editor", document));
    // The controls their parents place by their anchors
    std::vector<ui::ControlId> anchored;
    for (const auto id : controls)
    {
        const auto* control = edited->tree().find(id);
        if (!control)
            return makeError(ErrorCode::MissingControl, std::format("'{}' has no control {:016x}", edited->fileName(), id.value));
        if (canDragControl(*control))
            anchored.push_back(id);
    }
    if (anchored.empty())
        return {};
    const auto anchors = ui::presetAnchors(preset);
    const UndoGroup group{ history, anchorTitle(preset, anchored.size(), edited->tree().find(anchored.front())->name()) };
    for (const auto id : anchored)
    {
        // Found again after each edit, which a control's setter may make on another object
        const auto* control = edited->tree().find(id);
        if (!control)
            return makeError(ErrorCode::MissingControl, std::format("'{}' has no control {:016x}", edited->fileName(), id.value));
        const auto rect = shown ? shown(id) : std::nullopt;
        const auto offsets = rect ? offsetsKeepingRect(anchors, rect->rect, rect->parentRect, rect->scale) : control->offsets();
        const auto oldOffsets = control->offsets();
        if (auto done = writeSides(world, history, document, id, anchorFields, control->anchors(), anchors, false); !done)
            return done;
        if (auto done = writeSides(world, history, document, id, offsetFields, oldOffsets, offsets, false); !done)
            return done;
    }
    return {};
}
}
