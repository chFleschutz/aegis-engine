module;

#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include "aegis/editor/theme.h"

module aegis.editor;
import std;
import aegis.asset_library;
import aegis.assets;
import aegis.core;
import aegis.math;
import aegis.reflect;
import aegis.serialize;
import aegis.ui;
import aegis.world;
import :control_image;
import :edits;
import :panels;
import :preview_scene;
import :theme;
import :widgets;

namespace aegis::editor
{
namespace
{
// The drag and drop payload of a row: the control dragged, of the document whose window it is in.
constexpr const char* controlPayloadType = "AEGIS_CONTROL";

struct ControlPayload
{
    std::uint64_t document;
    std::uint64_t control;
};

// The frames an in-place rename may take to get the keyboard before it counts as dropped.
constexpr int renameGraceFrames{ 2 };

// A control of the open document as a row: its place in the tree, top to bottom.
struct ControlRow
{
    ui::Control* control;
    int depth;
};

void addRows(ui::Control& control, int depth, std::vector<ControlRow>& rows)
{
    rows.push_back({ .control = &control, .depth = depth });
    for (const auto& child : control.children())
        addRows(*child, depth + 1, rows);
}

// The controls of the rows from 'from' to 'to', in that order, so 'to' is last (the active one); 'to' alone if 'from' is
// not a row.
auto rangeOf(std::span<const ControlRow> rows, ui::ControlId from, ui::ControlId to) -> std::vector<ui::ControlId>
{
    const auto indexOf = [&rows](ui::ControlId id) {
        return std::ranges::find_if(rows, [id](const ControlRow& row) { return row.control->id() == id; }) - rows.begin();
    };
    const auto first = indexOf(from);
    const auto last = indexOf(to);
    if (first == std::ssize(rows) || last == std::ssize(rows))
        return { to };
    std::vector<ui::ControlId> range;
    const auto step = first <= last ? 1 : -1;
    for (auto index = first;; index += step)
    {
        range.push_back(rows[static_cast<std::size_t>(index)].control->id());
        if (index == last)
            break;
    }
    return range;
}

// The controls a drag of the row of 'dragged' moves: the selected roots when it is selected, else it alone.
auto draggedControls(const EditedUiDocument& document, const ControlSelection& selection, ui::ControlId dragged) -> std::vector<ui::ControlId>
{
    if (!selection.contains(document.asset(), dragged))
        return { dragged };
    return selectedRootsBelowRoot(document.tree(), selection); // The root stays where it is
}

// A drop to apply once the rows are drawn: moving controls while walking the rows would break the walk.
struct Drop
{
    std::vector<ui::ControlId> controls;
    ui::ControlId target;
    ControlDrop zone{ ControlDrop::Into };
};

// The editor of one UI document file (`.ui`): an Add button, and its controls as rows, indented by their depth, with an
// icon by their type, their name and an eye that hides or shows them. A click selects a control, Ctrl+click toggles it and
// Shift+click selects the rows from the active one to it (EditorContext::controlSelection), which the inspector then shows.
// The rows edit the document's structure, each change one undo entry: Add (the button, a row's Add Child, or the Add list's
// types dragged onto the viewport in UI mode), an in-place rename (F2, a double click), Delete and Duplicate (the actions,
// which act on the controls while the inspector shows them) and dragging rows onto others. Edits apply directly: the window
// draws at the frame's safe point, and a drop or a menu's action runs after the rows are drawn.
//
// Beside the rows, or below them in a window higher than wide, the document as a canvas draws it: in a preview scene with
// nothing but the canvas, over black, at the size picked above it. It follows the edits, and a click on it selects.
class UiDocumentEditor final : public AssetEditor
{
public:
    UiDocumentEditor(std::uint64_t asset, EditorContext& editor, FrameContext& frame, ActionRegistry& actions, PreviewViews& previews) :
        AssetEditor{ asset },
        m_editor{ editor },
        m_actions{ actions },
        m_preview{ previews, frame, { .lit = false, .cameraInput = false, .extent = canvasSizes.front() } }
    {
        auto& registry = m_preview.world().registry();
        m_canvas = registry.create("Canvas");
        registry.add<UiCanvas>(m_canvas).document = frame.assets.request<serialize::UiDocument>(assets::AssetId{ asset });
        m_editor.setWindowCanvas(asset, [this]() -> const ui::ControlTree* {
            return m_drawn ? std::as_const(m_preview.world().registry()).get<UiCanvas>(m_canvas).tree() : nullptr;
        });
    }
    ~UiDocumentEditor() override { m_editor.setWindowCanvas(asset(), {}); }
    UiDocumentEditor(const UiDocumentEditor&) = delete;
    UiDocumentEditor(UiDocumentEditor&&) = delete;
    auto operator=(const UiDocumentEditor&) -> UiDocumentEditor& = delete;
    auto operator=(UiDocumentEditor&&) -> UiDocumentEditor& = delete;

    [[nodiscard]] auto icon() const -> const char* override { return theme::icons::uiDocument; }

    [[nodiscard]] auto title(const EditorContext& editor) const -> std::string override
    {
        const auto* document = editor.uiDocuments().find(asset());
        return document ? std::string{ document->fileName() } : std::string{};
    }

    [[nodiscard]] auto dirty(const EditorContext& editor) const -> bool override
    {
        const auto* document = editor.uiDocuments().find(asset());
        return document && editor.types() && document->dirty(*editor.types());
    }

    void draw(EditorContext& editor, FrameContext& frame) override
    {
        auto* document = editor.uiDocuments().find(asset());
        if (!document)
            return;
        if (ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows))
            editor.showUiDocument(asset());
        // F2 renames the active control in its row, in the window of its document
        if (editor.controlSelection().document() == asset() && editor.takeControlRenameRequest())
        {
            if (const auto active = editor.controlSelection().active())
                startRename(*document, *active);
        }

        if (!projectDatabase(frame.assets).find(assets::AssetId{ asset() }))
        {
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextDisabled("The file is no longer in the project: its edits cannot be saved");
            ImGui::PopTextWrapPos();
        }
        const ImVec2 window = ImGui::GetWindowSize();
        drawSplit(
            window.x >= window.y,
            [&] {
                drawAddButton(*document, editor, frame);
                if (ImGui::BeginChild("##rows"))
                    drawRows(*document, editor, frame);
                ImGui::EndChild();
            },
            [&] {
                drawSizePicker();
                drawDocument(*document, editor, frame);
            });
    }

    // The name still being typed renames its control, as a click elsewhere does: a middle click on the tab closes the
    // window, and Ctrl+Tab hides it, with the field active. So does a size still being typed
    void finishEdits(EditorContext& editor, FrameContext&) override
    {
        m_drawn = false;
        if (m_freeSize)
            applyTypedSize();
        const auto* document = editor.uiDocuments().find(asset());
        const auto* control = document && m_renaming ? document->tree().find(*m_renaming) : nullptr;
        if (control && !rename(*document, *control, editor))
            log::warn("Cannot rename '{}': {}", control->name(), m_renameError);
        m_renaming.reset();
    }

    void close(FrameContext& frame) override
    {
        m_drawn = false;
        m_preview.close(frame);
    }

private:
    // Draws 'rows' and 'image' into the window's free space, side by side or, unless 'beside', one above the other, with a
    // line between them that a drag moves; each orientation keeps its own share.
    void drawSplit(bool beside, const std::function<void()>& rows, const std::function<void()>& image)
    {
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const ImVec2 area = ImGui::GetContentRegionAvail();
        const float gap = ImGui::GetStyle().ItemSpacing.x * 0.5f;
        const float line = std::max(1.0f, std::round(theme::scale()));
        const float length = std::max((beside ? area.x : area.y) - 2.0f * gap - line, 2.0f);
        const float least = std::min(4.0f * ImGui::GetFrameHeight(), length * 0.5f);
        float& share = beside ? m_besideShare : m_aboveShare;
        float first = std::clamp(std::floor(share * length), least, length - least);
        float second = length - first;

        const ImVec2 lineMin = beside ? ImVec2{ origin.x + first + gap, origin.y } : ImVec2{ origin.x, origin.y + first + gap };
        const ImVec2 lineMax = beside ? ImVec2{ lineMin.x + line, origin.y + area.y } : ImVec2{ origin.x + area.x, lineMin.y + line };
        if (ImGui::SplitterBehavior(ImRect{ lineMin, lineMax }, ImGui::GetID("##splitter"), beside ? ImGuiAxis_X : ImGuiAxis_Y, &first, &second, least, least, gap))
            share = first / length;

        ImGui::SetCursorScreenPos(origin);
        if (ImGui::BeginChild("##controls", beside ? ImVec2{ first, area.y } : ImVec2{ area.x, first }))
            rows();
        ImGui::EndChild();
        const float start = first + 2.0f * gap + line;
        ImGui::SetCursorScreenPos(beside ? ImVec2{ origin.x + start, origin.y } : ImVec2{ origin.x, origin.y + start });
        if (ImGui::BeginChild("##document", beside ? ImVec2{ second, area.y } : ImVec2{ area.x, second }, ImGuiChildFlags_NavFlattened,
                ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse))
            image();
        ImGui::EndChild();
    }

    // The size the document is drawn at: one of canvasSizes, or a free one with a field per side, applied once a field is
    // left.
    void drawSizePicker()
    {
        const auto label = [](PixelSize size) { return std::format("{} × {}", size.width, size.height); };
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8.0f);
        if (ImGui::BeginCombo("##size", m_freeSize ? "Free" : label(m_size).c_str()))
        {
            for (const auto size : canvasSizes)
            {
                if (ImGui::Selectable(label(size).c_str(), !m_freeSize && size == m_size))
                {
                    m_freeSize = false;
                    setSize(size);
                }
            }
            if (ImGui::Selectable("Free", m_freeSize))
            {
                m_freeSize = true; // From the size shown
                setSize(m_size);
            }
            ImGui::EndCombo();
        }
        ImGui::SetItemTooltip("The size in pixels the document is drawn at, as a game's window of that size shows it");
        if (!m_freeSize)
            return;
        const auto field = [this](const char* id, const char* tooltip, int& side) {
            ImGui::SameLine();
            ImGui::SetNextItemWidth(ImGui::GetFontSize() * 3.5f);
            ImGui::InputInt(id, &side, 0);
            if (ImGui::IsItemDeactivated())
                applyTypedSize();
            ImGui::SetItemTooltip("%s, %d to %d pixels", tooltip, minCanvasSide, maxCanvasSide);
        };
        field("##width", "Width", m_typedSize[0]);
        field("##height", "Height", m_typedSize[1]);
    }

    void applyTypedSize() { setSize(typedCanvasSize(m_typedSize[0], m_typedSize[1])); }

    void setSize(PixelSize size)
    {
        m_size = size;
        m_typedSize = { static_cast<int>(size.width), static_cast<int>(size.height) };
        m_preview.setExtent(size);
    }

    // The document as its canvas draws it, fitted into the free space, with the outlines of the hovered and the selected
    // controls; why there is none in its place. A click selects as in UI mode.
    void drawDocument(const EditedUiDocument& document, EditorContext& editor, FrameContext& frame)
    {
        m_drawn = false;
        const auto& canvas = m_preview.world().registry().get<UiCanvas>(m_canvas);
        const auto state = canvas.document.state();
        if (state != assets::AssetState::Ready)
        {
            drawCenteredHint(state == assets::AssetState::Failed ? std::format("The document failed to load: {}", canvas.document.slot()->message) : std::string{ "Loading the document" });
            return;
        }
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const ImVec2 area = ImGui::GetContentRegionAvail();
        const auto size = fitInside(m_size, { area.x, area.y });
        const math::Float2 corner{ origin.x + std::max(std::floor((area.x - size.x) * 0.5f), 0.0f), origin.y + std::max(std::floor((area.y - size.y) * 0.5f), 0.0f) };
        ImGui::SetCursorScreenPos(ImVec2{ corner.x, corner.y });
        m_preview.draw(frame, size);
        const auto extent = m_preview.shownExtent();
        if (!extent)
            return;
        m_drawn = true;
        const auto* tree = canvas.tree();
        if (!tree)
        {
            ImGui::SetCursorScreenPos(origin);
            drawCenteredHint("The canvas cannot show the document (see the Console)");
            return;
        }
        if (!laidOut(tree))
            return;
        markShown();

        const ControlImage image{
            .tree = tree,
            .rect = { .position = corner, .size = size },
            .viewSize = { static_cast<float>(extent->width), static_cast<float>(extent->height) },
        };
        const auto point = ImGui::IsItemHovered() ? cursorOnImage(image) : std::nullopt;
        auto picked = point ? pickControl(*tree, *point) : std::nullopt;
        if (picked && !document.tree().find(*picked))
            picked.reset(); // Deleted, and not published to the canvas yet
        const ImGuiIO& io = ImGui::GetIO();
        if (point && ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            clickControl(editor.controlSelection(), asset(), picked, io.KeyCtrl, io.KeyShift);
        drawSelectionOutlines(image, editor.controlSelection(), asset(), ImGui::IsAnyMouseDown() ? std::nullopt : picked);
    }

    // Adds a control under the active control, or under the root when none of the document is selected.
    void drawAddButton(EditedUiDocument& document, EditorContext& editor, FrameContext& frame)
    {
        if (theme::iconButton(theme::icons::create, "add"))
            ImGui::OpenPopup("##add");
        ImGui::SetItemTooltip("Add a control to the selected one, or drag one onto the viewport in UI mode to place it there");
        if (!ImGui::BeginPopup("##add"))
        {
            m_typeDragged = false;
            return;
        }
        // A type dragged out of the list (onto the viewport) closes it once dropped there; one let go over the list keeps it
        if (m_typeDragged && !ImGui::IsMouseDown(ImGuiMouseButton_Left))
        {
            m_typeDragged = false;
            if (!ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem))
                ImGui::CloseCurrentPopup();
        }
        const auto& selection = editor.controlSelection();
        const auto active = selection.document() == document.asset() ? selection.active() : std::nullopt;
        const auto parent = active && document.tree().find(*active) ? *active : document.tree().root().id();
        if (const auto* type = drawTypePicker(frame, true))
        {
            addControlTo(document, parent, *type, editor);
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    // A search field over the control types that can be created (creatableControls), a click or Enter picks one; the type
    // picked, if any. Inside a popup or a menu. With 'dragSource' each type can be dragged onto the viewport in UI mode
    // (controlTypePayloadType), which places a control of it where it is dropped.
    auto drawTypePicker(FrameContext& frame, bool dragSource = false) -> const reflect::TypeInfo*
    {
        if (ImGui::IsWindowAppearing())
        {
            m_typeFilter.clear();
            ImGui::SetKeyboardFocusHere();
        }
        ImGui::SetNextItemWidth(std::max(ImGui::GetFontSize() * 12.0f, ImGui::GetContentRegionAvail().x));
        const bool confirmed = searchField("##filter", "Search", m_typeFilter, ImGuiInputTextFlags_EnterReturnsTrue);
        const auto types = filterTypes(creatableControls(frame.types), m_typeFilter);
        if (types.empty())
            ImGui::TextDisabled("No match");
        // The first match is what Enter adds
        const reflect::TypeInfo* picked = confirmed && !types.empty() ? types.front() : nullptr;
        for (const auto* type : types)
        {
            const std::string label = std::format("{} {}", controlIcon(type->name), type->displayName());
            ImGui::PushID(type->name.c_str());
            if (ImGui::Selectable(label.c_str(), type == types.front()))
                picked = type;
            if (dragSource && ImGui::BeginDragDropSource())
            {
                setControlTypePayload({ .document = asset(), .type = type->name });
                ImGui::TextUnformatted(label.c_str());
                ImGui::EndDragDropSource();
                m_typeDragged = true;
            }
            ImGui::PopID();
        }
        return picked;
    }

    // Adds a control of 'type' as the last child of 'parent', selects it and starts its rename.
    void addControlTo(EditedUiDocument& document, ui::ControlId parent, const reflect::TypeInfo& type, EditorContext& editor)
    {
        const auto added = addControl(editor.edits(), editor.undoStack(), document.asset(), type.name, parent);
        if (!added)
        {
            log::warn("Cannot add a {} to '{}': {}", type.name, document.fileName(), describe(added.error()));
            return;
        }
        editor.controlSelection().select(document.asset(), *added);
        startRename(document, *added);
    }

    void startRename(const EditedUiDocument& document, ui::ControlId control)
    {
        const auto* found = document.tree().find(control);
        if (!found)
            return;
        m_renaming = control;
        m_renameText = found->name();
        m_renameError.clear();
        m_renameFocus = true;
        m_renameGrace = renameGraceFrames;
        m_scrollTo = control;
    }

    void drawRows(EditedUiDocument& document, EditorContext& editor, FrameContext& frame)
    {
        std::vector<ControlRow> rows;
        addRows(document.tree().root(), 0, rows);
        if (m_renaming && !document.tree().find(*m_renaming))
            m_renaming.reset(); // Gone (an undo)

        std::optional<Drop> drop;
        std::optional<ui::ControlId> menuRow; // The row right-clicked this frame
        for (const auto& row : rows)
            drawRow(document, rows, row, editor, frame, drop, menuRow);
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
            m_selectOnRelease.reset(); // Released over no row, or the row is gone

        if (drop)
        {
            const auto moved = moveControls(editor.edits(), editor.undoStack(), document.asset(), drop->controls, drop->target, drop->zone, keepRectOnCanvas(editor, document.asset()));
            if (!moved)
                log::warn("Cannot move the controls in '{}': {}", document.fileName(), describe(moved.error()));
        }
        if (menuRow)
        {
            m_menuRow = menuRow;
            ImGui::OpenPopup("RowMenu");
        }
        drawRowMenu(document, editor, frame);
    }

    void drawRow(EditedUiDocument& document, std::span<const ControlRow> rows, const ControlRow& row, EditorContext& editor, FrameContext& frame,
        std::optional<Drop>& drop, std::optional<ui::ControlId>& menuRow)
    {
        auto& selection = editor.controlSelection();
        const auto id = row.control->id();
        const auto* type = frame.types.find(std::type_index{ typeid(*row.control) });
        const std::string_view typeName = type ? std::string_view{ type->name } : std::string_view{ "Unregistered" };
        const bool hidden = !row.control->visible();

        ImGui::PushID(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(id.value)));
        const float left = ImGui::GetCursorPosX();
        const bool selected = selection.contains(document.asset(), id);
        ImGui::Selectable("##row", selected, ImGuiSelectableFlags_AllowOverlap | ImGuiSelectableFlags_AllowDoubleClick);
        const ImVec2 rowMin = ImGui::GetItemRectMin();
        const ImVec2 rowMax = ImGui::GetItemRectMax();
        if (m_scrollTo == id)
        {
            ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleCenterY);
            m_scrollTo.reset();
        }
        select(document, selection, rows, id);
        if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !ImGui::GetIO().KeyCtrl && !ImGui::GetIO().KeyShift)
            startRename(document, id);
        if (ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right))
            menuRow = id;
        if (m_renaming != id)
            ImGui::SetItemTooltip("%.*s", static_cast<int>(typeName.size()), typeName.data());
        dragAndDrop(document, selection, *row.control, drop);

        // The icon and the name over the row, indented by the depth; a hidden control dimmed
        const float eye = ImGui::GetFrameHeight();
        ImGui::SameLine(left + ImGui::GetStyle().IndentSpacing * static_cast<float>(row.depth));
        ImGui::PushStyleColor(ImGuiCol_Text, hidden ? theme::textMuted : theme::textDim);
        ImGui::TextUnformatted(controlIcon(typeName));
        ImGui::PopStyleColor();
        ImGui::SameLine();
        if (m_renaming == id)
            drawRenameField(document, *row.control, rowMax.x - eye - ImGui::GetStyle().ItemSpacing.x, editor);
        else
        {
            if (hidden)
                ImGui::PushStyleColor(ImGuiCol_Text, theme::textMuted);
            ImGui::TextUnformatted(row.control->name().c_str());
            if (hidden)
                ImGui::PopStyleColor();
        }

        // The eye at the row's end hides or shows the control
        ImGui::SameLine(rowMax.x - eye - ImGui::GetWindowPos().x + ImGui::GetScrollX());
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{ 0.0f, 0.0f, 0.0f, 0.0f });
        ImGui::PushStyleColor(ImGuiCol_Text, hidden ? theme::textMuted : theme::textDim);
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2{ 0.0f, 0.0f });
        const bool toggled = ImGui::Button(hidden ? theme::icons::hidden : theme::icons::shown, ImVec2{ eye, rowMax.y - rowMin.y });
        ImGui::PopStyleVar();
        ImGui::PopStyleColor(2);
        ImGui::SetItemTooltip(hidden ? "Hidden: click to show it" : "Click to hide it");
        if (toggled)
        {
            const std::array ids{ id };
            if (auto written = editControlFields(editor.edits(), editor.undoStack(), document.asset(), ids, "visible", reflect::Value{ hidden }, VectorElements::All); !written)
                log::warn("Cannot {} '{}': {}", hidden ? "show" : "hide", row.control->name(), describe(written.error()));
        }
        if (m_renaming == id && !m_renameError.empty())
            ImGui::TextColored(theme::error, "%s", m_renameError.c_str());
        ImGui::PopID();
    }

    // The clicks on the row just drawn, the row of 'id': a click selects it alone, Ctrl+click adds or removes it,
    // Shift+click selects the rows from the active one to it. A click selects only when the button is released without a
    // drag, so a drag of one of several selected rows moves them all. A right click on a selected row keeps the selection
    // (its menu acts on all of it) and makes the row the active one.
    void select(const EditedUiDocument& document, ControlSelection& selection, std::span<const ControlRow> rows, ui::ControlId id)
    {
        const ImGuiIO& io = ImGui::GetIO();
        const auto asset = document.asset();
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
        {
            if (io.KeyCtrl)
                selection.toggle(asset, id);
            else if (io.KeyShift)
            {
                const auto anchor = selection.document() == asset ? selection.active().value_or(id) : id;
                selection.assign(asset, rangeOf(rows, anchor, id));
            }
            else if (!selection.contains(asset, id) || selection.controls().size() > 1)
                m_selectOnRelease = id;
            else
                selection.select(asset, id); // Already the only one: the inspector shows the controls again
        }
        if (m_selectOnRelease == id && ImGui::IsMouseReleased(ImGuiMouseButton_Left))
        {
            if (ImGui::IsItemHovered() && !ImGui::IsMouseDragPastThreshold(ImGuiMouseButton_Left))
                selection.select(asset, id);
            m_selectOnRelease.reset();
        }
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right))
        {
            if (selection.contains(asset, id))
                selection.add(asset, id);
            else
                selection.select(asset, id);
        }
    }

    // The row just drawn as a drag source and a drop target: the top and bottom quarters of the row place the dragged
    // controls before or after its control, the middle makes them its last children. A selected row drags the other
    // selected roots along. A drop checkControlDrop refuses (the root, into a dragged control, a name the new siblings
    // have) shows no marker, and why in a tooltip.
    void dragAndDrop(const EditedUiDocument& document, const ControlSelection& selection, const ui::Control& control, std::optional<Drop>& drop)
    {
        const bool root = !control.parent();
        if (!root && m_renaming != control.id() && ImGui::BeginDragDropSource())
        {
            const ControlPayload payload{ .document = document.asset(), .control = control.id().value };
            ImGui::SetDragDropPayload(controlPayloadType, &payload, sizeof(payload));
            const auto count = draggedControls(document, selection, control.id()).size();
            if (count > 1)
                ImGui::Text("%s and %zu more", control.name().c_str(), count - 1);
            else
                ImGui::TextUnformatted(control.name().c_str());
            ImGui::EndDragDropSource();
        }

        const auto* peeked = ImGui::GetDragDropPayload();
        if (!peeked || !peeked->IsDataType(controlPayloadType) || !ImGui::BeginDragDropTarget())
            return;
        ControlPayload payload{};
        std::memcpy(&payload, peeked->Data, sizeof(payload));
        if (payload.document != document.asset())
        {
            ImGui::EndDragDropTarget();
            return; // Controls don't move between documents
        }
        const ImVec2 min = ImGui::GetItemRectMin();
        const ImVec2 max = ImGui::GetItemRectMax();
        const float y = (ImGui::GetMousePos().y - min.y) / std::max(max.y - min.y, 1.0f);
        const ControlDrop zone = controlDropAt(y);
        auto controls = draggedControls(document, selection, ui::ControlId{ payload.control });
        if (const auto checked = checkControlDrop(document.tree(), controls, control.id(), zone); !checked)
        {
            ImGui::SetTooltip("%s", describe(checked.error()).c_str());
            ImGui::EndDragDropTarget();
            return;
        }
        const ImGuiDragDropFlags flags = ImGuiDragDropFlags_AcceptBeforeDelivery | (zone == ControlDrop::Into ? 0 : ImGuiDragDropFlags_AcceptNoDrawDefaultRect);
        if (const auto* accepted = ImGui::AcceptDragDropPayload(controlPayloadType, flags))
        {
            if (zone != ControlDrop::Into)
            {
                const float lineY = zone == ControlDrop::Before ? min.y : max.y;
                ImGui::GetWindowDrawList()->AddLine(ImVec2{ min.x, lineY }, ImVec2{ max.x, lineY }, ImGui::GetColorU32(ImGuiCol_DragDropTarget), 2.0f * theme::scale());
            }
            if (accepted->IsDelivery())
                drop = Drop{ .controls = std::move(controls), .target = control.id(), .zone = zone };
        }
        ImGui::EndDragDropTarget();
    }

    // The name of the control being renamed, typed in its row: Enter or a click elsewhere takes it as one rename, Escape
    // leaves the name as it was. A name checkControlName refuses isn't recorded: Enter keeps the field open with the
    // reason below it, a click elsewhere logs the reason.
    void drawRenameField(EditedUiDocument& document, ui::Control& control, float right, EditorContext& editor)
    {
        const bool focus = std::exchange(m_renameFocus, false);
        if (focus)
            ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth(std::max(right - ImGui::GetCursorScreenPos().x, ImGui::GetFontSize() * 4.0f));
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2{ ImGui::GetStyle().FramePadding.x, 0.0f });
        ImGui::InputText("##rename", &m_renameText, ImGuiInputTextFlags_AutoSelectAll);
        ImGui::PopStyleVar();
        if (ImGui::IsItemActive())
            m_renameGrace = 0;
        if (!ImGui::IsItemDeactivated())
        {
            if (focus || ImGui::IsItemActive())
                return;
            // Without the keyboard: asked again while the grace lasts, since focusing the window after it drew (opened for
            // the rename) drops the request; then it never got it, or lost it without a deactivation
            if (m_renameGrace-- > 0)
                m_renameFocus = true;
            else
                m_renaming.reset();
            return;
        }
        if (ImGui::IsKeyPressed(ImGuiKey_Escape))
        {
            m_renaming.reset();
            return;
        }
        const bool entered = ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter);
        if (!rename(document, control, editor))
        {
            if (entered)
            {
                m_renameFocus = true; // Typing goes on
                m_renameGrace = renameGraceFrames;
                return;
            }
            log::warn("Cannot rename '{}': {}", control.name(), m_renameError);
        }
        m_renaming.reset();
    }

    // Gives 'control' the name typed; the same name records nothing. False for a refused one, with the reason in
    // m_renameError.
    auto rename(const EditedUiDocument& document, const ui::Control& control, EditorContext& editor) -> bool
    {
        if (m_renameText == control.name())
            return true;
        const auto renamed = renameControl(editor.edits(), editor.undoStack(), document.asset(), control.id(), m_renameText);
        if (!renamed)
            m_renameError = describe(renamed.error());
        return renamed.has_value();
    }

    // The menu of the row that was right-clicked: the click selected it, so the actions act on it and on the other
    // selected rows. Add Child adds to the row's control; the root's row has no Duplicate or Delete.
    void drawRowMenu(EditedUiDocument& document, EditorContext& editor, FrameContext& frame)
    {
        if (!ImGui::BeginPopup("RowMenu"))
            return;
        const auto* control = m_menuRow ? document.tree().find(*m_menuRow) : nullptr;
        if (!control)
        {
            ImGui::CloseCurrentPopup(); // It is gone (an undo)
            ImGui::EndPopup();
            return;
        }
        if (ImGui::BeginMenu("Add Child"))
        {
            if (const auto* type = drawTypePicker(frame))
            {
                addControlTo(document, control->id(), *type, editor);
                ImGui::CloseCurrentPopup();
            }
            ImGui::EndMenu();
        }
        ImGui::Separator();
        m_actions.menuItem("edit.rename", frame);
        if (control->parent())
        {
            m_actions.menuItem("edit.duplicate", frame);
            m_actions.menuItem("edit.delete", frame);
        }
        ImGui::EndPopup();
    }

    EditorContext& m_editor;
    ActionRegistry& m_actions;
    PreviewScene m_preview;
    world::Entity m_canvas;             // In the preview's world, with the canvas that shows the document
    bool m_drawn{ false };              // The last frame drew the canvas; hidden, its tree falls behind the document
    PixelSize m_size{ canvasSizes[0] }; // The preview's extent
    bool m_freeSize{ false };           // m_size is typed, not picked from canvasSizes
    std::array<int, 2> m_typedSize{};   // The free size's fields
    // The rows' share of the window: beside the document's image, and above it
    float m_besideShare{ 0.35f };
    float m_aboveShare{ 0.55f };
    std::string m_typeFilter;                       // The search of the open control type picker
    bool m_typeDragged{ false };                    // A type of the Add list is being dragged out of it
    std::optional<ui::ControlId> m_renaming;        // The control whose name its row edits
    std::string m_renameText;                       // The name typed so far
    std::string m_renameError;                      // Why the name last taken was refused; empty if none
    bool m_renameFocus{ false };                    // The rename field takes the keyboard at its next draw
    int m_renameGrace{ 0 };                         // The frames left for the field to take the keyboard
    std::optional<ui::ControlId> m_scrollTo;        // The row to scroll to at its next draw
    std::optional<ui::ControlId> m_menuRow;         // The row the open context menu is for
    std::optional<ui::ControlId> m_selectOnRelease; // The row pressed: selected alone if released without a drag
};
}

auto makeUiDocumentEditor(std::uint64_t asset, EditorContext& editor, FrameContext& frame, ActionRegistry& actions, PreviewViews& previews)
    -> std::unique_ptr<AssetEditor>
{
    return std::make_unique<UiDocumentEditor>(asset, editor, frame, actions, previews);
}
}
