module;

#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include "aegis/editor/theme.h"

module aegis.editor;
import std;
import aegis.core;
import aegis.math;
import aegis.serialize;
import aegis.world;
import :edits;
import :panels;
import :theme;
import :widgets;

namespace aegis::editor
{
namespace
{
// A row's padding above and below its label, the gap between rows and the rounding of a row's highlight, in pixels at
// 100%; the share of the panel's height the list scrolls past its last row.
constexpr float rowPadding{ 3.0f };
constexpr float rowGap{ 1.0f };
constexpr float rowRounding{ 2.0f };
constexpr float scrollPastShare{ 0.5f };

// The ImGui ID of an entity's row: its StableId, so an entity slot reused by another entity doesn't
// reopen the old tree state.
auto rowId(StableId id) -> const void*
{
    return reinterpret_cast<const void*>(static_cast<std::uintptr_t>(id.value));
}

auto rowId(world::Registry& registry, world::Entity entity) -> const void*
{
    return rowId(registry.get<StableId>(entity));
}

auto nameOf(world::Registry& registry, world::Entity entity) -> const char*
{
    return registry.has<Name>(entity) ? registry.get<Name>(entity).name.c_str() : "Entity";
}

// Whether the rows hold nothing but what a new scene starts with (the scene's camera and lights, a sky), or nothing at all.
auto holdsOnlyDefaults(world::World& scene, std::span<const HierarchyRow> rows) -> bool
{
    auto& registry = scene.registry();
    return std::ranges::all_of(rows, [&](const HierarchyRow& row) {
        const auto entity = row.entity;
        const bool isDefault = entity == scene.mainCamera() || entity == scene.ambientLight() || entity == scene.directionalLight() || registry.has<Sky>(entity);
        return isDefault && !row.hasChildren;
    });
}

// A drop to apply once the hierarchy is drawn: moving the entity while walking the tree would break the walk.
struct Drop
{
    StableId entity;
    std::optional<StableId> target; // None: the empty space below the rows, which makes the entity a root
    DropZone zone{ DropZone::Into };
    std::uint64_t asset{ 0 }; // A scene or model from the content browser, instantiated into the target, instead of 'entity'
};

auto hasParent(world::Registry& registry, world::Entity entity) -> bool
{
    return static_cast<bool>(registry.parent(entity));
}

// What a drag of the row of 'dragged' moves: a selected row takes the other selected roots along, in their order; one
// that is not selected moves alone.
auto draggedEntities(EditorContext& editor, world::Registry& registry, world::Entity dragged) -> std::vector<world::Entity>
{
    return editor.isSelected(dragged) ? selectedRoots(registry, editor.selection()) : std::vector{ dragged };
}

// A scene or model dragged from the content browser, dropped this frame.
auto acceptInstance() -> std::uint64_t
{
    const auto dropped = acceptAssetPayload([](const AssetPayload& payload) { return canInstantiate(payload); });
    return dropped ? dropped->id : 0;
}

void applyDrop(const Drop& drop, EditorContext& editor, FrameContext& frame)
{
    auto& registry = editor.world()->registry();
    const auto target = drop.target ? registry.find(*drop.target) : world::Entity{};
    if (drop.target && !target)
        return;
    if (drop.asset)
    {
        instantiateAsset(editor, frame, drop.asset, target);
        return;
    }
    const auto dragged = registry.find(drop.entity);
    if (!dragged)
        return;
    auto entities = draggedEntities(editor, registry, dragged);
    // Roots have no order: beside a root the entities that have a parent become roots, and the roots stay where they are
    const bool makeRoots = target && drop.zone != DropZone::Into && !hasParent(registry, target);
    if (makeRoots)
        std::erase_if(entities, [&registry](world::Entity entity) { return !hasParent(registry, entity); });
    const auto parent = makeRoots ? world::Entity{} : target;
    const auto edits = editor.edits();
    auto& history = editor.undoStack();
    std::optional<UndoGroup> group;
    if (entities.size() > 1)
        group.emplace(history, std::format("Move {} entities", entities.size()));

    // Before or after the target the first one goes there, and each next one after the one before it
    world::Entity previous;
    for (const auto entity : entities)
    {
        std::expected<void, Error> moved;
        if (drop.zone == DropZone::Into || !parent)
        {
            if (entity == parent)
                continue; // The row dropped into, also selected
            moved = moveEntity(edits, history, entity, parent, std::numeric_limits<std::size_t>::max());
        }
        else if (previous)
            moved = moveEntityBeside(edits, history, entity, previous, true);
        else
            moved = moveEntityBeside(edits, history, entity, target, drop.zone == DropZone::After);
        if (moved)
            previous = entity;
        else
            log::warn("Cannot move '{}': {}", nameOf(registry, entity), describe(moved.error()));
    }
}

// The hierarchy: a filter and a Create button above the tree. Edits apply directly: the panel runs at the frame's safe
// point. A context menu opens after the rows are drawn, so the action it runs cannot change the world under the rows.
class ScenePanel final : public Panel
{
public:
    explicit ScenePanel(ActionRegistry& actions) :
        m_actions{ actions }
    {
        setOpen(true);
    }

    [[nodiscard]] auto name() const -> std::string_view override { return panels::scene; }
    [[nodiscard]] auto icon() const -> const char* override { return theme::icons::hierarchy; }
    [[nodiscard]] auto placement() const -> Placement override { return Placement::Column; }
    [[nodiscard]] auto title() const -> std::string_view override { return "Hierarchy"; }

    void draw(EditorContext& editor, FrameContext& frame) override { drawHierarchy(editor, frame); }

private:
    void drawHierarchy(EditorContext& editor, FrameContext& frame)
    {
        drawToolbar(editor, frame);

        auto& registry = editor.world()->registry();
        std::optional<Drop> drop;
        std::optional<StableId> menuRow; // The row right-clicked this frame

        const bool filtered = !m_filter.empty();
        followSelection(editor, registry, filtered);
        const auto& rows = cachedRows(registry);
        m_rowClicked = false;
        const auto scrollTo = m_scrollTo ? rowIndex(rows, *m_scrollTo) : std::nullopt;
        m_scrollTo.reset();

        // Only the rows in view are drawn. The rows are flat, each indented by its depth rather than nested in its parent's
        // tree node, so any of them can be skipped
        // Each row padded above and below, so its highlight fills it, a thin gap apart; a row is a whole number of pixels tall
        const float scale = theme::scale();
        const float fontSize = ImGui::GetFontSize();
        const float rowHeight = std::round(fontSize + 2.0f * rowPadding * scale);
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{ ImGui::GetStyle().ItemSpacing.x, std::round(rowGap * scale) });
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2{ ImGui::GetStyle().FramePadding.x, (rowHeight - fontSize) * 0.5f });
        ImGuiListClipper clipper;
        clipper.Begin(static_cast<int>(rows.size()));
        if (scrollTo)
            clipper.IncludeItemByIndex(static_cast<int>(*scrollTo));
        while (clipper.Step())
        {
            for (int index = clipper.DisplayStart; index < clipper.DisplayEnd; ++index)
            {
                const auto& row = rows[static_cast<std::size_t>(index)];
                const float indent = static_cast<float>(row.depth) * ImGui::GetStyle().IndentSpacing;
                if (row.depth > 0)
                    ImGui::Indent(indent);
                if (row.hasChildren)
                    ImGui::SetNextItemOpen(row.open);
                const ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_NoTreePushOnOpen | (row.hasChildren ? 0 : ImGuiTreeNodeFlags_Leaf);
                const bool open = drawEntityTreeNode(editor, registry, rows, row.entity, flags, drop, menuRow);
                if (scrollTo == static_cast<std::size_t>(index))
                    ImGui::ScrollToItem(ImGuiScrollFlags_KeepVisibleCenterY);
                if (row.depth > 0)
                    ImGui::Unindent(indent);

                // Opened or closed by a click: the rows follow from the next frame
                if (row.hasChildren && open != row.open)
                    setNodeOpen(row.id, open, filtered);
            }
        }
        ImGui::PopStyleVar(2);
        if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
            m_selectOnRelease.reset(); // Released over no row, or the row is gone
        if (filtered && rows.empty())
            drawCenteredHint("No matching entities");
        else if (!filtered && holdsOnlyDefaults(*editor.world(), rows))
            drawCenteredHint("Right-click to create an entity, or drop a model here");

        // The space below the rows takes drops that make the entity a root and opens the Create menu on a right click.
        // It is never less than half the panel, so the list scrolls past its last row and there is always room to click.
        const ImVec2 below = ImGui::GetContentRegionAvail();
        ImGui::Dummy(ImVec2{ below.x, std::max(below.y, scrollPastShare * ImGui::GetWindowHeight()) });
        if (ImGui::BeginDragDropTarget())
        {
            if (const auto dropped = acceptEntityPayload())
                drop = Drop{ .entity = *dropped };
            else if (const auto asset = acceptInstance())
                drop = Drop{ .asset = asset };
            ImGui::EndDragDropTarget();
        }
        if (drop)
            applyDrop(*drop, editor, frame);

        if (menuRow)
        {
            m_menuRow = menuRow;
            ImGui::OpenPopup("RowMenu");
        }
        drawRowMenu(editor, frame);
        drawWindowMenu(editor, frame);

        // A click on the empty space clears the selection. A row clicked with Ctrl or Shift held doesn't become the active
        // item (ImGui's tree nodes take no click with a modifier), so the window still counts as hovered then
        if (!m_rowClicked && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && ImGui::IsWindowHovered())
            editor.selection().clear();
        m_followed = editor.selection().active(); // What the rows did to the selection needs no following
    }

    // The rows to draw, rebuilt only when the hierarchy (Registry::hierarchyVersion, which also tells another world), the
    // open nodes or the filter changed. While filtering, the nodes keep a tree state of their own: closing one there
    // doesn't close it in the full tree.
    auto cachedRows(world::Registry& registry) -> const std::vector<HierarchyRow>&
    {
        const auto version = registry.hierarchyVersion();
        if (!m_rowsDirty && m_rowsVersion == version && m_rowsFilter == m_filter)
            return m_rows;
        if (m_filter.empty())
            m_rows = hierarchyRows(registry, [this](StableId id) { return m_openNodes.contains(id.value); });
        else
            m_rows = closeRows(hierarchyRows(registry, {}, m_filter), [this](StableId id) { return !m_closedWhileFiltered.contains(id.value); });
        m_rowsVersion = version;
        m_rowsFilter = m_filter;
        m_rowsDirty = false;
        return m_rows;
    }

    // The full tree remembers the open nodes, the filtered rows the closed ones.
    void setNodeOpen(StableId id, bool open, bool filtered)
    {
        auto& nodes = filtered ? m_closedWhileFiltered : m_openNodes;
        if (open != filtered)
            nodes.insert(id.value);
        else
            nodes.erase(id.value);
        m_rowsDirty = true;
    }

    // A selection made elsewhere (a pick in the viewport, a shortcut, an undo) opens the nodes above its active entity and
    // scrolls to its row. While filtering, a row that the filter hides stays hidden.
    void followSelection(EditorContext& editor, world::Registry& registry, bool filtered)
    {
        const auto active = editor.selection().active();
        if (active == m_followed)
            return;
        m_followed = active;
        const auto entity = active ? registry.find(*active) : world::Entity{};
        if (!entity)
            return;
        for (const auto ancestor : ancestorIds(registry, entity))
        {
            if (filtered)
                m_rowsDirty |= m_closedWhileFiltered.erase(ancestor.value) > 0;
            else
                m_rowsDirty |= m_openNodes.insert(ancestor.value).second;
        }
        m_scrollTo = active;
    }

    // The filter and the button that opens the Create menu.
    void drawToolbar(EditorContext& editor, FrameContext& frame)
    {
        const float button = ImGui::GetFrameHeight();
        ImGui::SetNextItemWidth(-(button + ImGui::GetStyle().ItemSpacing.x));
        searchField("##filter", "Filter", m_filter);
        ImGui::SameLine();
        if (theme::iconButton(theme::icons::create, "create"))
            ImGui::OpenPopup("CreateMenu");
        ImGui::SetItemTooltip("Create an entity");
        if (ImGui::BeginPopup("CreateMenu"))
        {
            drawCreateMenu(editor, frame);
            ImGui::EndPopup();
        }
    }

    // The menu of the row that was right-clicked (drawEntityMenu): the click selected it, so the actions act on it and on
    // the other selected rows.
    void drawRowMenu(EditorContext& editor, FrameContext& frame)
    {
        if (!ImGui::BeginPopup("RowMenu"))
            return;
        auto& registry = editor.world()->registry();
        const auto row = m_menuRow ? registry.find(*m_menuRow) : world::Entity{};
        if (!row)
        {
            ImGui::CloseCurrentPopup(); // It is gone (an undo, a scene change)
            ImGui::EndPopup();
            return;
        }

        drawEntityMenu(m_actions, editor, frame, row);
        ImGui::EndPopup();
    }

    // The menu of the empty space and of the window's edge, not of the rows (their own opens there): the Create menu's
    // items, which create a root entity.
    void drawWindowMenu(EditorContext& editor, FrameContext& frame)
    {
        if (!ImGui::BeginPopupContextWindow("WindowMenu", ImGuiPopupFlags_MouseButtonRight | ImGuiPopupFlags_NoOpenOverItems))
            return;
        ImGui::SeparatorText("Create");
        drawCreateMenu(editor, frame);
        ImGui::EndPopup();
    }

    // The kind's icon and the name on the row just drawn, which has no label of its own. The members of a scene instance
    // are muted; those of an instance nested in another are locked too: the Inspector shows them read-only.
    static void drawRowLabel(world::Registry& registry, world::Entity entity, bool selected)
    {
        const auto kind = entityKind(registry, entity);
        const bool member = registry.has<serialize::InstanceMember>(entity);
        const ImU32 mutedColor = theme::packed(theme::mutedText(selected));
        const ImU32 iconColor = member ? mutedColor : entityIconColor(kind);
        const ImU32 textColor = member ? mutedColor : ImGui::GetColorU32(ImGuiCol_Text);

        const ImVec2 min = ImGui::GetItemRectMin();
        // Centered on the row: a tree node has no vertical padding of its own
        ImVec2 position{ min.x + ImGui::GetTreeNodeToLabelSpacing(), min.y + (ImGui::GetItemRectSize().y - ImGui::GetTextLineHeight()) * 0.5f };
        const float spacing = ImGui::GetStyle().ItemInnerSpacing.x;
        const char* icon = entityIcon(kind);
        const char* name = nameOf(registry, entity);
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        drawList->AddText(position, iconColor, icon);
        position.x += ImGui::CalcTextSize(icon).x + spacing;
        if (!member || entityAccess(registry, entity) != EntityAccess::Locked)
        {
            drawList->AddText(position, textColor, name);
            return;
        }
        // The lock follows the name, or stays at the row's end and cuts a long name short: it must stay in view
        const float lockX = std::min(position.x + ImGui::CalcTextSize(name).x + spacing, ImGui::GetItemRectMax().x - ImGui::CalcTextSize(theme::icons::locked).x);
        const ImVec4 clip{ position.x, min.y, lockX - spacing, ImGui::GetItemRectMax().y };
        drawList->AddText(ImGui::GetFont(), ImGui::GetFontSize(), position, textColor, name, nullptr, 0.0f, &clip);
        drawList->AddText(ImVec2{ lockX, position.y }, mutedColor, theme::icons::locked);
    }

    // A row of the tree: it can be dragged onto another row and takes drops (see Drop). A click selects it (see select), a double
    // click on its label frames the selection in the viewport (the arrow opens it), a right click asks for its menu ('menuRow').
    auto drawEntityTreeNode(EditorContext& editor, world::Registry& registry, std::span<const HierarchyRow> rows, world::Entity entity, ImGuiTreeNodeFlags flags,
        std::optional<Drop>& drop, std::optional<StableId>& menuRow) -> bool
    {
        flags |= ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_FramePadding;
        const bool selected = editor.isSelected(entity);
        flags |= selected ? ImGuiTreeNodeFlags_Selected : 0;

        // The label is drawn by hand: the kind's icon comes first, in its own color. So is the highlight, with rounded
        // corners (ImGui's is square): ImGui's is clear, and this one goes under the arrow and the label on a channel below
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        drawList->ChannelsSplit(2);
        drawList->ChannelsSetCurrent(1);
        const ImVec4 clear{ 0.0f, 0.0f, 0.0f, 0.0f };
        ImGui::PushStyleColor(ImGuiCol_Header, clear);
        ImGui::PushStyleColor(ImGuiCol_HeaderHovered, clear);
        ImGui::PushStyleColor(ImGuiCol_HeaderActive, clear);
        const bool isOpen = ImGui::TreeNodeEx(rowId(registry, entity), flags, "");
        theme::nameItem(nameOf(registry, entity));
        ImGui::PopStyleColor(3);
        drawRowLabel(registry, entity, selected);
        const bool hovered = ImGui::IsItemHovered();
        if (selected || hovered)
        {
            drawList->ChannelsSetCurrent(0);
            const ImGuiCol highlight = selected ? ImGuiCol_Header : ImGui::IsItemActive() ? ImGuiCol_HeaderActive
                                                                                          : ImGuiCol_HeaderHovered;
            drawList->AddRectFilled(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), ImGui::GetColorU32(highlight), std::round(rowRounding * theme::scale()));
        }
        drawList->ChannelsMerge();

        select(editor.selection(), rows, registry.get<StableId>(entity));
        const bool onLabel = ImGui::GetMousePos().x >= ImGui::GetItemRectMin().x + ImGui::GetTreeNodeToLabelSpacing();
        if (onLabel && ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
            editor.requestFocus();
        if (ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right))
            menuRow = registry.get<StableId>(entity);

        dragAndDrop(editor, registry, entity, drop);

        return isOpen;
    }

    // The clicks on the row just drawn, the row of 'id': a click selects it alone, Ctrl+click adds or removes it,
    // Shift+click selects the rows from the active one to it. A click selects only when the button is released without a
    // drag: a drag of one of several selected rows moves them all, and a drag of another row onto the Inspector's entity
    // slot leaves the entity it shows selected. A right click on a selected row keeps the selection (its menu acts on all
    // of it) and makes the row the active one.
    void select(Selection& selection, std::span<const HierarchyRow> rows, StableId id)
    {
        const ImGuiIO& io = ImGui::GetIO();
        if (ImGui::IsItemClicked(ImGuiMouseButton_Left))
        {
            m_rowClicked = true;
            if (io.KeyCtrl)
                selection.toggle(id);
            else if (io.KeyShift)
                selection.assign(rangeSelection(rows, selection.active().value_or(id), id));
            else if (!selection.contains(id) || selection.ids().size() > 1)
                m_selectOnRelease = id;
        }
        if (m_selectOnRelease == id && ImGui::IsMouseReleased(ImGuiMouseButton_Left))
        {
            if (ImGui::IsItemHovered() && !ImGui::IsMouseDragPastThreshold(ImGuiMouseButton_Left))
                selection.select(id);
            m_selectOnRelease.reset();
        }
        if (ImGui::IsItemClicked(ImGuiMouseButton_Right))
        {
            if (selection.contains(id))
                selection.add(id);
            else
                selection.select(id);
        }
    }

    // The row just drawn as a drag source and a drop target: the top and bottom quarters of the row place the
    // dragged entity before or after it, the middle makes it the row's last child (rowDropZone). Roots have no order, so
    // the quarters of a root row take only a drag that moves a child, which becomes a root. A selected row drags the
    // other selected roots along (draggedEntities). A scene or model dropped from the content browser is instantiated as
    // its last child.
    static void dragAndDrop(EditorContext& editor, world::Registry& registry, world::Entity entity, std::optional<Drop>& drop)
    {
        const auto id = registry.get<StableId>(entity);
        if (ImGui::BeginDragDropSource())
        {
            ImGui::SetDragDropPayload(entityPayloadType, &id, sizeof(id));
            const auto count = editor.isSelected(entity) ? selectedRoots(registry, editor.selection()).size() : 1;
            if (count > 1)
                ImGui::Text("%s and %zu more", nameOf(registry, entity), count - 1);
            else
                ImGui::TextUnformatted(nameOf(registry, entity));
            ImGui::EndDragDropSource();
        }

        if (!ImGui::BeginDragDropTarget())
            return;
        const ImVec2 min = ImGui::GetItemRectMin();
        const ImVec2 max = ImGui::GetItemRectMax();
        const float y = (ImGui::GetMousePos().y - min.y) / std::max(max.y - min.y, 1.0f);
        const bool root = !hasParent(registry, entity);
        if (const auto zone = entityDropZone(editor, registry, y, root))
        {
            const bool makesRoot = *zone != DropZone::Into && root;
            // The tooltip that says so replaces the dragged row's name, which would hide it when that row comes later
            const ImGuiDragDropFlags flags = ImGuiDragDropFlags_AcceptBeforeDelivery | (*zone == DropZone::Into ? 0 : ImGuiDragDropFlags_AcceptNoDrawDefaultRect) |
                                             (makesRoot ? ImGuiDragDropFlags_AcceptNoPreviewTooltip : 0);
            if (const auto* payload = ImGui::AcceptDragDropPayload(entityPayloadType, flags))
            {
                if (makesRoot)
                    ImGui::SetTooltip("Make a root entity"); // Roots have no order: no line promises a place among them
                else if (*zone != DropZone::Into)
                {
                    const float lineY = *zone == DropZone::Before ? min.y : max.y;
                    ImGui::GetWindowDrawList()->AddLine(ImVec2{ min.x, lineY }, ImVec2{ max.x, lineY }, ImGui::GetColorU32(ImGuiCol_DragDropTarget), 2.0f * theme::scale());
                }
                if (payload->IsDelivery())
                    drop = Drop{ .entity = *static_cast<const StableId*>(payload->Data), .target = id, .zone = *zone };
            }
        }
        else if (const auto asset = acceptInstance()) // Instantiated as the row's last child, wherever it is dropped
            drop = Drop{ .target = id, .asset = asset };
        ImGui::EndDragDropTarget();
    }

    // The zone of a row (a root one or not) that the entity drag in progress is over, 'share' of the way down the row
    // (see rowDropZone), or none: no entity is dragged, or the row takes no drop there.
    static auto entityDropZone(EditorContext& editor, world::Registry& registry, float share, bool rootRow) -> std::optional<DropZone>
    {
        const auto* payload = ImGui::GetDragDropPayload();
        if (!payload || !payload->IsDataType(entityPayloadType))
            return std::nullopt;
        const auto dragged = registry.find(*static_cast<const StableId*>(payload->Data));
        if (!dragged)
            return std::nullopt;
        const bool movesChild = rootRow && std::ranges::any_of(draggedEntities(editor, registry, dragged), [&registry](world::Entity entity) { return hasParent(registry, entity); });
        return rowDropZone(share, rootRow, movesChild);
    }

    ActionRegistry& m_actions;
    std::string m_filter;
    std::vector<HierarchyRow> m_rows;                        // The rows drawn, see cachedRows
    std::uint64_t m_rowsVersion{ 0 };                        // The hierarchy version m_rows were built at
    std::string m_rowsFilter;                                // And the filter
    bool m_rowsDirty{ true };                                // A node opened or closed since
    std::unordered_set<std::uint64_t> m_openNodes;           // By StableId; the others are closed
    std::unordered_set<std::uint64_t> m_closedWhileFiltered; // By StableId: closed in the filtered rows, which open the others
    std::optional<StableId> m_followed;                      // The active entity the rows last showed, see followSelection
    std::optional<StableId> m_scrollTo;                      // The row to scroll to this frame
    std::optional<StableId> m_menuRow;                       // The row the open context menu is for
    std::optional<StableId> m_selectOnRelease;               // The row pressed: selected alone if released without a drag
    bool m_rowClicked{ false };                              // A row took this frame's left click
};
}

auto makeScenePanel(ActionRegistry& actions) -> std::unique_ptr<Panel>
{
    return std::make_unique<ScenePanel>(actions);
}
}
