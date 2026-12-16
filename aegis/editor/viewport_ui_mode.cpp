module;

#include <imgui.h>
#include <imgui_internal.h>

#include "aegis/editor/theme.h"

module aegis.editor;
import std;
import aegis.assets.data;
import aegis.core;
import aegis.math;
import aegis.ui;
import aegis.world;
import :edits;
import :theme;
import :widgets;

// The viewport's UI mode: picking, outlining, moving and resizing the controls of one UI document on its canvas.
namespace aegis::editor
{
namespace
{
// The outlines in pixels at 100%: the hovered control's, the selected ones' and the active one's, each over a dark
// outline so it reads on any scene; the handles' side, and how near a press has to be to take one.
constexpr float hoverOutlineWidth{ 1.0f };
constexpr float hoverOutlineAlpha{ 0.6f };
constexpr float selectedOutlineWidth{ 1.5f };
constexpr float selectedOutlineAlpha{ 0.75f };
constexpr float activeOutlineWidth{ 2.0f };
constexpr float outlineShadowAlpha{ 0.6f };
constexpr float handleSize{ 7.0f };
constexpr float handleReach{ 6.0f };
// The legs of an anchor's triangle, and the outline of the control a dropped control goes under
constexpr float anchorMarkerSize{ 9.0f };
constexpr float dropOutlineWidth{ 2.0f };

// 'box' (on screen) outlined 'width' pixels at 100% in 'color', over a dark outline so it reads on any scene
void drawOutline(ImDrawList* drawList, const ui::Rect& box, ImVec4 color, float width)
{
    const float scale = theme::scale();
    ImVec4 shadow = theme::bgDeep;
    shadow.w = outlineShadowAlpha;
    const ImVec2 min{ box.left(), box.top() };
    const ImVec2 max{ box.right(), box.bottom() };
    drawList->AddRect(min, max, theme::packed(shadow), 0.0f, 0, (width + 2.0f) * scale);
    drawList->AddRect(min, max, theme::packed(color), 0.0f, 0, width * scale);
}

// The four anchors of a control as small triangles on its parent's rectangle 'parent' (on screen): each with its right
// angle at the anchor, its legs pointing away from the control along the edges of the corner the anchor holds
void drawAnchorMarkers(ImDrawList* drawList, const ui::Rect& parent, const ui::Sides& anchors)
{
    const float scale = theme::scale();
    const float size = anchorMarkerSize * scale;
    const float left = parent.left() + anchors.left * parent.size.x;
    const float right = parent.left() + anchors.right * parent.size.x;
    const float top = parent.top() + anchors.top * parent.size.y;
    const float bottom = parent.top() + anchors.bottom * parent.size.y;
    const std::array corners{
        std::array{ left, top, -1.0f, -1.0f },
        std::array{ right, top, 1.0f, -1.0f },
        std::array{ left, bottom, -1.0f, 1.0f },
        std::array{ right, bottom, 1.0f, 1.0f },
    };
    for (const auto& [x, y, dx, dy] : corners)
    {
        const ImVec2 corner{ x, y };
        ImVec2 alongX{ x + dx * size, y };
        ImVec2 alongY{ x, y + dy * size };
        if (dx * dy < 0.0f)
            std::swap(alongX, alongY); // Clockwise on screen, as ImGui fills
        drawList->AddTriangleFilled(corner, alongX, alongY, theme::packed(theme::accent));
        drawList->AddTriangle(corner, alongX, alongY, theme::packed(theme::bgDeep), scale);
    }
}

// 'rect', in the pixels of the view of 'viewSize' the image at 'image' shows stretched over it, on screen
auto onImage(const ui::Rect& rect, const Viewport::Rect& image, math::Float2 viewSize) -> ui::Rect
{
    const math::Float2 scale{ image.width / viewSize.x, image.height / viewSize.y };
    return ui::Rect{
        .position = { image.x + rect.position.x * scale.x, image.y + rect.position.y * scale.y },
        .size = { rect.size.x * scale.x, rect.size.y * scale.y },
    };
}

// The rectangle 'id' has on screen, if the last layout gave it one: none for a control that is not in 'tree' or that
// layout skips (an invisible one, or one below an invisible ancestor)
auto controlOnImage(const ui::ControlTree& tree, ui::ControlId id, const Viewport::Rect& image, math::Float2 viewSize) -> std::optional<ui::Rect>
{
    const auto* control = tree.find(id);
    if (!control || !shownByLayout(*control))
        return std::nullopt;
    return onImage(control->rect(), image, viewSize);
}

// The cursor a resize handle shows
auto handleCursor(ControlEdges handle) -> ImGuiMouseCursor
{
    using enum ControlEdges;
    if (handle == (Left | Top) || handle == (Right | Bottom))
        return ImGuiMouseCursor_ResizeNWSE;
    if (handle == (Right | Top) || handle == (Left | Bottom))
        return ImGuiMouseCursor_ResizeNESW;
    if (handle == Left || handle == Right)
        return ImGuiMouseCursor_ResizeEW;
    return ImGuiMouseCursor_ResizeNS;
}

// Whether a canvas's tree has rectangles to outline: the canvas system made it and a view laid it out
auto laidOut(const ui::ControlTree* tree) -> bool
{
    return tree && tree->root().rect().size.x > 0.0f && tree->root().rect().size.y > 0.0f;
}
}

auto Viewport::enterUiMode(EditorContext& editor, std::uint64_t document) -> bool
{
    auto* world = editor.editWorld();
    if (editor.playing() || !world || document == 0)
        return false;
    auto& registry = world->registry();
    const auto canvas = uiCanvasShowing(registry, document, editor.selectedEntity());
    if (!canvas || !registry.has<StableId>(canvas))
        return false;
    if (m_uiMode && m_uiMode->document != document)
        endControlDrag(editor);
    m_uiMode = UiMode{ .document = document, .canvas = registry.get<StableId>(canvas) };
    m_showCanvases = true;
    m_hoveredControl.reset();
    m_hoveredId.reset();
    m_hoverCurrent = false;
    // The inspector shows the selection changed last: the document's selected controls (none of another document's)
    auto& selection = editor.controlSelection();
    std::vector<ui::ControlId> controls;
    if (selection.document() == document)
        controls.assign(selection.controls().begin(), selection.controls().end());
    selection.assign(document, controls);
    return true;
}

void Viewport::leaveUiMode(EditorContext& editor)
{
    endControlDrag(editor);
    m_uiMode.reset();
    m_hoveredControl.reset();
    m_hoverCurrent = false;
}

auto Viewport::uiModeCanvas(const EditorContext& editor) const -> world::Entity
{
    auto* world = editor.editWorld();
    if (!m_uiMode || editor.playing() || !world)
        return {};
    const auto& registry = world->registry();
    const auto entity = registry.find(m_uiMode->canvas);
    return entity && registry.has<UiCanvas>(entity) ? entity : world::Entity{};
}

auto Viewport::uiCanvas(EditorContext& editor) -> UiCanvas*
{
    if (!m_uiMode)
        return nullptr;
    auto* world = editor.editWorld();
    if (!editor.playing() && world)
    {
        auto& registry = world->registry();
        const auto entity = registry.find(m_uiMode->canvas);
        if (entity && registry.has<UiCanvas>(entity))
        {
            auto& canvas = registry.get<UiCanvas>(entity);
            if (canvas.document.id().value == m_uiMode->document)
                return &canvas;
        }
    }
    // Play started, or the canvas's entity or UiCanvas went away or shows another document
    leaveUiMode(editor);
    return nullptr;
}

void Viewport::endControlDrag(EditorContext& editor)
{
    if (m_controlDrag && m_controlDrag->started)
        editor.undoStack().seal(); // The next drag is an undo entry of its own
    m_controlDrag.reset();
}

void Viewport::drawUiModeButton(EditorContext& editor)
{
    if (m_uiMode)
    {
        if (theme::iconButton(theme::icons::uiMode, "uiMode", true))
            leaveUiMode(editor);
        ImGui::SetItemTooltip("UI mode: a click picks the UI document's controls, dragging moves or resizes them. Click or press Esc to leave it.");
        return;
    }
    // The UI Document panel's document, on the canvas that shows it
    const auto document = editor.shownUiDocument();
    const auto* edited = editor.uiDocuments().find(document);
    auto* world = editor.editWorld();
    const bool canvas = edited && world && !editor.playing() && uiCanvasShowing(world->registry(), document, editor.selectedEntity());
    ImGui::BeginDisabled(!canvas);
    if (theme::iconButton(theme::icons::uiMode, "uiMode"))
        enterUiMode(editor, document);
    ImGui::EndDisabled();
    if (canvas)
        ImGui::SetItemTooltip("UI mode: edit the controls of '%s' on its canvas", std::string{ edited->fileName() }.c_str());
    else if (edited)
        ImGui::SetItemTooltip("UI mode: no canvas of the scene shows '%s'; edit it in the UI Document panel and the Inspector", std::string{ edited->fileName() }.c_str());
    else
        ImGui::SetItemTooltip("UI mode: open a UI document (double-click a .ui file in Content) to edit its controls here");
}

void Viewport::drawUiModeLabel(EditorContext& editor)
{
    const auto* edited = editor.uiDocuments().find(m_uiMode->document);
    const std::string name{ edited ? edited->fileName() : std::string_view{ "UI document" } };
    const auto* canvas = uiCanvas(editor);
    const auto* tree = canvas ? canvas->tree() : nullptr;
    std::string label;
    std::string tooltip;
    bool warn = false;
    if (!tree)
    {
        const bool failed = canvas && canvas->document.state() == assets::AssetState::Failed;
        label = std::format("{}: {}", name, failed ? "failed to load" : "loading");
        tooltip = failed ? "The canvas has no controls to show: its document failed to load (see the Console)"
                         : "The canvas has no controls yet: its document is still loading";
        warn = true;
    }
    else if (!laidOut(tree))
    {
        label = std::format("{}: not laid out", name);
        tooltip = "The canvas is not laid out (not drawn yet), so its controls have no outlines; edit them in the UI Document panel and the Inspector";
        warn = true;
    }
    else
    {
        label = std::format("{}  {:.2f}x", name, tree->scale());
        tooltip = std::format("Editing '{}' on its canvas, at {:.2f} pixels per UI unit", name, tree->scale());
    }

    // An item, so a click on it doesn't pick through it
    const ImGuiStyle& style = ImGui::GetStyle();
    const ImVec2 textSize = ImGui::CalcTextSize(label.c_str());
    const ImVec2 size{ textSize.x + style.FramePadding.x * 2.0f, ImGui::GetFrameHeight() };
    const ImVec2 min = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton("##uiModeLabel", size);
    ImGui::SetItemTooltip("%s", tooltip.c_str());
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    drawList->AddRectFilled(min, ImVec2{ min.x + size.x, min.y + size.y }, theme::packed(theme::iconBackdrop), style.FrameRounding);
    drawList->AddText(ImVec2{ min.x + style.FramePadding.x, min.y + (size.y - textSize.y) * 0.5f }, theme::packed(warn ? theme::warning : theme::text), label.c_str());
}

void Viewport::drawControlOutlines(const EditorContext& editor, const ui::ControlTree& tree, const Rect& rect, math::Float2 viewSize) const
{
    const float scale = theme::scale();
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    drawList->PushClipRect(ImVec2{ rect.x, rect.y }, ImVec2{ rect.x + rect.width, rect.y + rect.height }, true);
    const auto outline = [&](const ui::Rect& box, float alpha, float width) {
        ImVec4 color = theme::accent;
        color.w *= alpha;
        drawOutline(drawList, box, color, width);
    };

    // The hovered control's below the selection's, the active one's on top
    const auto& selection = editor.controlSelection();
    const bool selected = selection.document() == m_uiMode->document;
    if (m_hoveredControl && !(selected && selection.contains(m_uiMode->document, *m_hoveredControl)))
    {
        if (const auto box = controlOnImage(tree, *m_hoveredControl, rect, viewSize))
            outline(*box, hoverOutlineAlpha, hoverOutlineWidth);
    }
    const auto active = selected ? selection.active() : std::nullopt;
    if (selected)
    {
        for (const auto id : selection.controls())
        {
            if (id == active)
                continue;
            if (const auto box = controlOnImage(tree, id, rect, viewSize))
                outline(*box, selectedOutlineAlpha, selectedOutlineWidth);
        }
    }
    const auto activeBox = active ? controlOnImage(tree, *active, rect, viewSize) : std::nullopt;
    if (activeBox)
    {
        outline(*activeBox, 1.0f, activeOutlineWidth);
        // Its anchors and handles, unless its parent places it (a container) or it is the root
        if (const auto* control = tree.find(*active); control && canDragControl(*control))
        {
            if (const auto parentBox = controlOnImage(tree, control->parent()->id(), rect, viewSize))
                drawAnchorMarkers(drawList, *parentBox, control->anchors());
            const float half = handleSize * scale * 0.5f;
            for (const auto handle : resizeHandles)
            {
                const auto center = handlePosition(*activeBox, handle);
                const ImVec2 min{ center.x - half, center.y - half };
                const ImVec2 max{ center.x + half, center.y + half };
                drawList->AddRectFilled(min, max, theme::packed(theme::accent));
                drawList->AddRect(min, max, theme::packed(theme::bgDeep), 0.0f, 0, scale);
            }
        }
    }
    drawList->PopClipRect();
}

void Viewport::editControls(EditorContext& editor, FrameContext& frame, const ui::ControlTree& tree, const Rect& rect, math::Float2 viewSize)
{
    const ImGuiIO& io = ImGui::GetIO();
    const math::Float2 cursor{ io.MousePos.x, io.MousePos.y };
    const auto document = m_uiMode->document;
    auto* edited = editor.uiDocuments().find(document);
    auto& selection = editor.controlSelection();
    if (!edited)
    {
        m_hoveredControl.reset();
        endControlDrag(editor);
        return;
    }

    // A drag goes on while the button is held, wherever the cursor is, from the offsets at the press
    if (m_controlDrag)
    {
        auto& drag = *m_controlDrag;
        m_hoveredControl.reset();
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
        {
            if (!drag.started && drag.selectOnClick)
                selection.select(document, *drag.selectOnClick); // A click on one of several selected controls
            endControlDrag(editor);
            return;
        }
        const math::Float2 travel = cursor - drag.pressed;
        if (!drag.started && math::length(travel) < io.MouseDragThreshold)
            return;
        drag.started = true;
        if (drag.start.empty())
            return; // Nothing it can move: the root, or controls a container places
        ImGui::SetMouseCursor(drag.edges == ControlEdges::All ? ImGuiMouseCursor_ResizeAll : handleCursor(drag.edges));
        // The travel in the view's pixels (the image may be stretched while a new size settles), then in UI units
        const math::Float2 travelInView{ travel.x * viewSize.x / rect.width, travel.y * viewSize.y / rect.height };
        const auto snap = snapping() ? std::optional{ controlSnapStep } : std::nullopt;
        std::vector<ControlOffsets> offsets;
        offsets.reserve(drag.start.size());
        for (const auto& start : drag.start)
            offsets.push_back({ .control = start.control, .offsets = draggedOffsets(start.offsets, drag.edges, travelInView, tree.scale(), snap) });
        if (auto moved = setControlOffsets(editWorld(editor, frame), editor.undoStack(), document, offsets, drag.title, true); !moved)
        {
            log::warn("Cannot move the controls: {}", describe(moved.error()));
            endControlDrag(editor);
        }
        return;
    }

    // As for entities: on the image, not on an item drawn over it, and Alt (orbit) up
    const auto point = cursorInView(cursor, { rect.x, rect.y }, { rect.width, rect.height }, viewSize);
    const bool canPick = point && m_hovered && !io.KeyAlt && !ImGui::IsAnyItemHovered() && !cameraDragged();
    m_hoveredControl = canPick && !ImGui::IsAnyMouseDown() ? pickControl(tree, *point) : std::nullopt;
    if (!canPick)
        return;

    // The active control's handles come before what is under them
    const auto active = selection.document() == document ? selection.active() : std::nullopt;
    ControlEdges handle{ ControlEdges::None };
    const ui::Control* activeControl = active ? edited->tree().find(*active) : nullptr;
    if (activeControl && canDragControl(*activeControl))
    {
        if (const auto box = controlOnImage(tree, *active, rect, viewSize))
            handle = handleAt(*box, cursor, handleReach * theme::scale());
    }
    if (handle != ControlEdges::None)
        ImGui::SetMouseCursor(handleCursor(handle));
    if (!ImGui::IsMouseClicked(ImGuiMouseButton_Left))
        return;
    if (handle != ControlEdges::None)
    {
        m_controlDrag = ControlDrag{
            .edges = handle,
            .pressed = cursor,
            .start = { ControlOffsets{ .control = *active, .offsets = activeControl->offsets() } },
            .title = controlDragTitle(true, 1, activeControl->name()),
        };
        return;
    }

    // A click selects the control under it: Ctrl toggles it, Shift adds it; on nothing (outside the root) it clears
    const auto picked = pickControl(tree, *point);
    if (!picked || !edited->tree().find(*picked))
    {
        if (!io.KeyCtrl && !io.KeyShift)
            selection.clear();
        return;
    }
    if (io.KeyCtrl)
    {
        selection.toggle(document, *picked);
        return;
    }
    const bool wasSelected = selection.contains(document, *picked);
    if (io.KeyShift || wasSelected)
        selection.add(document, *picked);
    else
        selection.select(document, *picked);

    // Pressing a selected control's body drags every selected root that no container places
    ControlDrag drag{ .edges = ControlEdges::All, .pressed = cursor };
    if (wasSelected && !io.KeyShift && selection.controls().size() > 1)
        drag.selectOnClick = *picked;
    const auto controls = draggedControls(edited->tree(), selection);
    for (const auto id : controls)
        drag.start.push_back({ .control = id, .offsets = edited->tree().find(id)->offsets() });
    drag.title = controlDragTitle(false, controls.size(), controls.size() == 1 ? edited->tree().find(controls.front())->name() : std::string{});
    m_controlDrag = std::move(drag);
}

void Viewport::drawAnchorsButton(EditorContext& editor, FrameContext& frame)
{
    if (!m_uiMode)
        return;
    const auto document = m_uiMode->document;
    const auto* canvas = uiCanvas(editor); // Leaves UI mode when the canvas is gone
    if (!m_uiMode)
        return;
    const auto* edited = editor.uiDocuments().find(document);
    const auto& selection = editor.controlSelection();
    const auto controls = edited && selection.document() == document ? draggedControls(edited->tree(), selection) : std::vector<ui::ControlId>{};
    ImGui::BeginDisabled(controls.empty());
    if (theme::iconButton(theme::icons::anchors, "anchors"))
        ImGui::OpenPopup("##anchors");
    ImGui::EndDisabled();
    if (controls.empty())
        ImGui::SetItemTooltip("Anchors: select a control its parent places by its anchors (not the root, nor a container's child)");
    else
        ImGui::SetItemTooltip("%s", laidOut(canvas ? canvas->tree() : nullptr)
                                        ? "Anchors: give the selected controls an anchor preset; each stays where it is on the canvas"
                                        : "Anchors: give the selected controls an anchor preset; the canvas is not laid out, so their offsets stay");
    if (!ImGui::BeginPopup("##anchors"))
        return;
    if (controls.empty())
    {
        ImGui::CloseCurrentPopup(); // The selection changed under it
        ImGui::EndPopup();
        return;
    }
    const auto active = selection.active();
    const auto* activeControl = active ? edited->tree().find(*active) : nullptr;
    if (const auto preset = drawAnchorPresets(activeControl ? std::optional{ activeControl->anchors() } : std::nullopt))
    {
        // Each keeps the rectangle its canvas shows, as last laid out; a canvas not laid out, or one that doesn't show the
        // document's edits yet (published at the end of the frame), keeps the offsets
        const auto shown = edited->unpublished() ? FindShownRect{} : shownRects(canvas ? canvas->tree() : nullptr);
        if (auto anchored = anchorControls(editWorld(editor, frame), editor.undoStack(), document, controls, *preset, shown); !anchored)
            log::warn("Cannot anchor the controls in '{}': {}", edited->fileName(), describe(anchored.error()));
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void Viewport::acceptControlDrop(EditorContext& editor, FrameContext& frame, const Rect& rect)
{
    const ImGuiPayload* payload = ImGui::GetDragDropPayload();
    if (!payload || !payload->IsDataType(controlTypePayloadType) || payload->DataSize < 1 || frame.views.empty())
        return;
    const std::string typeName{ static_cast<const char*>(payload->Data), static_cast<std::size_t>(payload->DataSize - 1) };
    const auto document = m_uiMode->document;
    const auto* canvas = uiCanvas(editor); // Leaves UI mode when the canvas is gone
    const auto* tree = canvas ? canvas->tree() : nullptr;
    auto* edited = editor.uiDocuments().find(document);
    if (!m_uiMode || !edited || !laidOut(tree))
    {
        ImGui::SetTooltip("The canvas is not laid out: add the control in the UI Document panel");
        return;
    }
    const auto extent = frame.views.front().extent;
    const math::Float2 viewSize{ static_cast<float>(extent.x), static_cast<float>(extent.y) };
    const auto point = cursorInView({ ImGui::GetIO().MousePos.x, ImGui::GetIO().MousePos.y }, { rect.x, rect.y }, { rect.width, rect.height }, viewSize);
    if (!point)
        return;
    // The control under the cursor takes it, or the root outside it
    const auto picked = pickControl(*tree, *point);
    const auto& target = picked && tree->find(*picked) ? *tree->find(*picked) : tree->root();
    const auto* parent = edited->tree().find(target.id());
    if (!parent)
    {
        ImGui::SetTooltip("'%s' is not published to the canvas yet", target.name().c_str());
        return; // Not published yet: the canvas lags the document by a frame
    }
    ImGui::SetTooltip("Add a %s to '%s'%s", typeName.c_str(), parent->name().c_str(), parent->placesChildren() ? ", which places it" : "");
    const auto accepted = ImGui::AcceptDragDropPayload(controlTypePayloadType, ImGuiDragDropFlags_AcceptBeforeDelivery | ImGuiDragDropFlags_AcceptNoDrawDefaultRect);
    if (!accepted)
        return;
    if (const auto box = controlOnImage(*tree, target.id(), rect, viewSize))
    {
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        drawList->PushClipRect(ImVec2{ rect.x, rect.y }, ImVec2{ rect.x + rect.width, rect.y + rect.height }, true);
        drawOutline(drawList, *box, ImGui::GetStyleColorVec4(ImGuiCol_DragDropTarget), dropOutlineWidth);
        drawList->PopClipRect();
    }
    if (!accepted->IsDelivery())
        return;

    // A container places it; elsewhere its top left corner goes where it was dropped
    std::optional<ui::Sides> offsets;
    if (!parent->placesChildren())
        offsets = dropOffsets(target.rect(), *point, tree->scale(), snapping() ? std::optional{ controlSnapStep } : std::nullopt);
    const auto added = dropControl(editWorld(editor, frame), editor.undoStack(), document, typeName, target.id(), offsets);
    if (!added)
    {
        log::warn("Cannot add a {} to '{}': {}", typeName, edited->fileName(), describe(added.error()));
        return;
    }
    editor.controlSelection().select(document, *added);
    editor.requestControlRename(); // Its row in the UI Document panel takes its name
}
}
