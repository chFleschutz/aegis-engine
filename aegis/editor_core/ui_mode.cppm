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
}
