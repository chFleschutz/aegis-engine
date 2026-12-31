module;

#include "aegis/core/flags.h"

export module aegis.editor.core:ui_mode;
import std;
import aegis.math;
import aegis.ui;
import :edits;
import :error;
import :ui_document;
import :undo_stack;

// The viewport's UI mode (the glossary's UI mode) as data: which control a click picks, the resize handles, and what a
// drag does to the controls' offsets. The viewport draws and drives it; this part needs neither ImGui nor a canvas.
export namespace aegis::editor
{
/// @brief The edges of a control's rectangle a drag in UI mode moves: all four for a move, one or two for a resize
///        handle.
enum class ControlEdges : std::uint8_t
{
    None = 0,
    Left = 1 << 0,
    Top = 1 << 1,
    Right = 1 << 2,
    Bottom = 1 << 3,
    All = Left | Top | Right | Bottom,
};
AEGIS_FLAGS(ControlEdges)

/// @brief The eight resize handles of a control by the edges each moves, clockwise from the top left corner.
inline constexpr std::array resizeHandles{
    ControlEdges::Left | ControlEdges::Top,
    ControlEdges::Top,
    ControlEdges::Right | ControlEdges::Top,
    ControlEdges::Right,
    ControlEdges::Right | ControlEdges::Bottom,
    ControlEdges::Bottom,
    ControlEdges::Left | ControlEdges::Bottom,
    ControlEdges::Left,
};

/// @brief The step moved edges snap to, in UI units, while the viewport's snap is in effect.
inline constexpr float controlSnapStep{ 8.0f };

/// @brief The control a click at 'point' picks in 'tree' (pixels, the space of its rectangles as its last layout left
///        them): the topmost visible control under the point in draw order, the last one drawn, cut by its ancestors'
///        clipping, the root included. Mouse filters and the disabled state are ignored, so a Label or a disabled Button
///        is picked too. None outside the root, or with the root invisible.
[[nodiscard]] auto pickControl(const ui::ControlTree& tree, math::Float2 point) -> std::optional<ui::ControlId>;

/// @brief A left click on a canvas of the UI document 'document' that hit the control 'picked' (pickControl), if any:
///        selects it alone; with 'toggle' (Ctrl) adds or removes it, with 'add' (Shift) adds it as the active one. A click
///        on none clears the selection, and with a modifier changes nothing.
void clickControl(ControlSelection& selection, std::uint64_t document, std::optional<ui::ControlId> picked, bool toggle, bool add);

/// @brief Whether 'control' and all its ancestors are visible, so its rectangle is the one the last layout gave it.
[[nodiscard]] auto shownByLayout(const ui::Control& control) -> bool;

/// @brief Whether a drag in UI mode can move or resize 'control': it is not the root, and its parent doesn't place its
///        children (Control::placesChildren), which would ignore its offsets.
[[nodiscard]] auto canDragControl(const ui::Control& control) -> bool;

/// @brief The selected controls a drag of a selected control's body moves: selectedRootsBelowRoot of 'tree' that
///        canDragControl, in tree order.
[[nodiscard]] auto draggedControls(const ui::ControlTree& tree, const ControlSelection& selection) -> std::vector<ui::ControlId>;

/// @brief Where the handle that moves 'handle' (one of resizeHandles) sits on 'rect': a corner or an edge's middle.
[[nodiscard]] auto handlePosition(const ui::Rect& rect, ControlEdges handle) -> math::Float2;

/// @brief The handle of 'rect' whose position is within 'radius' of 'point' (both in one space), the nearest one if
///        several are; None for none.
[[nodiscard]] auto handleAt(const ui::Rect& rect, math::Float2 point, float radius) -> ControlEdges;

/// @brief 'value' at the nearest multiple of 'step'; 'value' itself for a step at or below zero.
[[nodiscard]] auto snapTo(float value, float step) -> float;

/// @brief The offsets of a control whose drag began at 'start' after the pointer moved 'travel' pixels, at 'scale'
///        pixels per UI unit (a scale at or below zero counts as 1). Each of 'edges' moves by the travel in UI units.
///        On an axis where both edges move (a move), the left or top edge snaps to 'snap' and the other keeps its
///        distance, so the size stays; where one moves (a resize handle), that edge snaps. None snaps without 'snap'.
[[nodiscard]] auto draggedOffsets(const ui::Sides& start, ControlEdges edges, math::Float2 travel, float scale, std::optional<float> snap) -> ui::Sides;

/// @brief The undo entry's title of a drag: "Move 'Score'" or "Move 3 controls", "Resize 'Score'" with 'resize'.
///        'name' is the only control's name; 'count' how many move.
[[nodiscard]] auto controlDragTitle(bool resize, std::size_t count, std::string_view name) -> std::string;

/// @brief A control's offsets, as a drag sets them.
struct ControlOffsets
{
    ui::ControlId control;
    ui::Sides offsets;
};

/// @brief One frame of a drag in UI mode: sets the offsets of each control of the UI document 'document' (open in
///        EditWorld::uiDocuments) through its offset fields, as ControlFieldEdits in an UndoGroup titled 'title'. With
///        'continuous' the group extends the previous one of the same title, so the whole drag is one undo entry until
///        UndoStack::seal(). Offsets a control has already record nothing.
/// @return The first failure (MissingDocument, MissingControl); the controls before it keep their offsets
auto setControlOffsets(const EditWorld& world, UndoStack& history, std::uint64_t document, std::span<const ControlOffsets> offsets, std::string title,
    bool continuous = false) -> std::expected<void, Error>;

/// @brief The offsets in UI units of a control dropped at 'point' into a parent at 'parentRect' (both in pixels, at
///        'scale' pixels per UI unit, as the last layout left them; a scale at or below zero counts as 1): with the TopLeft
///        preset's anchors, a zero-size rectangle at the point (offsetsKeepingRect), so the control's top left corner lands
///        there and its minimum size gives its extent. With 'snap' the left and top offsets snap to it, and the right and
///        bottom ones equal them.
[[nodiscard]] auto dropOffsets(const ui::Rect& parentRect, math::Float2 point, float scale, std::optional<float> snap = std::nullopt) -> ui::Sides;

/// @brief A control dropped onto the viewport in UI mode: adds a default control of the registered control type
///        'typeName' as the last child of 'parent' of the UI document 'document' (open in EditWorld::uiDocuments;
///        addControl) and, with 'offsets' (dropOffsets), gives it the TopLeft preset's anchors and those offsets, as one
///        undo entry titled as the add alone is ("Add Button 'Button'"). Under a parent that places its children
///        (Control::placesChildren), which ignores them, pass none.
/// @return The new control's ID, or what addControl refuses (nothing changed then)
auto dropControl(const EditWorld& world, UndoStack& history, std::uint64_t document, std::string_view typeName, ui::ControlId parent,
    std::optional<ui::Sides> offsets) -> std::expected<ui::ControlId, Error>;

/// @brief The anchor presets in the order the Anchors popup shows them: the four corners and the center, then the
///        four edges and the whole rectangle.
inline constexpr std::array anchorPresets{
    ui::AnchorPreset::TopLeft,
    ui::AnchorPreset::TopRight,
    ui::AnchorPreset::BottomLeft,
    ui::AnchorPreset::BottomRight,
    ui::AnchorPreset::Center,
    ui::AnchorPreset::TopWide,
    ui::AnchorPreset::BottomWide,
    ui::AnchorPreset::LeftWide,
    ui::AnchorPreset::RightWide,
    ui::AnchorPreset::FullRect,
};

/// @brief The name of 'preset' as the editor shows it: "Bottom Right", "Full Rect".
[[nodiscard]] auto anchorPresetName(ui::AnchorPreset preset) -> std::string_view;

/// @brief The undo entry's title of an anchor preset: "Anchor 'Score' Bottom Right", or "Anchor 3 controls Bottom
///        Right". 'name' is the only control's name; 'count' how many get the anchors.
[[nodiscard]] auto anchorTitle(ui::AnchorPreset preset, std::size_t count, std::string_view name) -> std::string;

/// @brief Where a control of a UI document and its parent are on a canvas that shows the document, in pixels at 'scale'
///        pixels per UI unit, as its last layout left them.
struct ShownRect
{
    ui::Rect rect;
    ui::Rect parentRect;
    float scale{ 1.0f };
};

/// @brief The ShownRect of a control of the edited document, by ID; none where no canvas lays it out.
using FindShownRect = std::function<std::optional<ShownRect>(ui::ControlId control)>;

/// @brief Gives each of 'controls' of the UI document 'document' (open in EditWorld::uiDocuments) the anchors of
///        'preset', with the offsets that keep its rectangle where 'shown' finds it (offsetsKeepingRect with the new
///        anchors) and its own offsets elsewhere, as ControlFieldEdits of the anchor and offset fields in one UndoGroup
///        titled anchorTitle. 'controls' are the selected roots that no container places (draggedControls); a control a
///        container places, or the root, is skipped. Values a control has already record nothing.
/// @return The first failure (MissingDocument, MissingControl); the controls before it keep their new anchors
auto anchorControls(const EditWorld& world, UndoStack& history, std::uint64_t document, std::span<const ui::ControlId> controls, ui::AnchorPreset preset,
    const FindShownRect& shown = {}) -> std::expected<void, Error>;
}
