module aegis.editor:edits;
import std;
import aegis.editor.core;
import aegis.engine;
import aegis.math;
import aegis.reflect;
import aegis.ui;
import aegis.world;

// The changes the menus, the shortcuts and the panels make to the world the panels show, each as one undo entry, and
// the edit history's steps.
namespace aegis::editor
{
/// @brief Resolves the asset references of a component or field just written, through 'assets' (kept by reference): the
///        PrepareField of the edits (EditorContext::setAssetHooks), the play copy and the scenes the editor instantiates.
[[nodiscard]] auto resolveAssets(AssetLibrary& assets) -> PrepareField;

/// @brief Why the sockets of 'document' can't be edited in the editor (SkeletonDocument::readOnlyReason): the engine
///        content's, or its model's sidecar on disk not in the form assets::writeSidecar gives (the library keeps such a
///        sidecar as it is, so a write would drop its comments, unknown keys and hand edits). Empty if they can.
[[nodiscard]] auto skeletonReadOnlyReason(FrameContext& frame, const SkeletonDocument& document) -> std::string;

/// @brief Writes the entry the edit history would undo (or redo) to the world and steps the history once it applied;
///        false if there is nothing to do or the entry no longer applies. Then the world is rolled back, a warning names
///        the entry, and the history drops it with everything before (after) it (UndoStack::dropUndoSide, dropRedoSide).
auto undoEdit(EditorContext& editor) -> bool;
auto redoEdit(EditorContext& editor) -> bool;

// The edits of the selected entities (Selection), for the menus and shortcuts. Without a world or a selection each
// returns success and changes nothing. A failure is returned, for the caller to log.

/// @brief Duplicates the selected roots (selectedRoots, through duplicateEntities) as one undo entry and selects the
///        copies.
/// @return Why the copy failed (nothing changed then)
auto duplicateSelected(EditorContext& editor) -> std::expected<void, Error>;

/// @brief Destroys the selected roots (selectedRoots) and their descendants as one undo entry (destroyEntities) and
///        clears the selection, also after a failure.
/// @return The first root's failure; that root is skipped and the others are still destroyed
auto destroySelected(EditorContext& editor) -> std::expected<void, Error>;

/// @brief The selected roots (selectedRoots) as subtrees text for the clipboard (copySubtrees, serialize::writeSubtrees);
///        an empty text for an empty selection.
/// @return Why the copy failed
[[nodiscard]] auto copySelected(EditorContext& editor) -> std::expected<std::string, Error>;

/// @brief copySelected, then destroySelected, as one undo entry ("Cut 3 entities"); an empty text, and nothing
///        destroyed, for an empty selection.
/// @return Why the copy failed (nothing destroyed then), or destroySelected's failure
[[nodiscard]] auto cutSelected(EditorContext& editor) -> std::expected<std::string, Error>;

/// @brief Whether 'text' holds subtrees to paste (serialize::parseSubtrees, at least one).
[[nodiscard]] auto holdsSubtrees(const reflect::TypeRegistry& types, std::string_view text) -> bool;

/// @brief Pastes the subtrees 'text' holds (pasteSubtrees) as siblings after the active entity, or as root entities
///        without one, as one undo entry, resolving their asset references, and selects the copies. A text without
///        subtrees changes nothing.
/// @return NotEditable, naming the active entity, beside one that is not EntityAccess::Plain (as Duplicate refuses it),
///         or why the paste failed; nothing changed then
auto pasteText(EditorContext& editor, std::string_view text) -> std::expected<void, Error>;

/// @brief Whether a selected root holds a scene instance that can be unpacked (canUnpack).
[[nodiscard]] auto canUnpackSelected(const EditorContext& editor) -> bool;

/// @brief Unpacks the scene instances the selected roots hold (those that canUnpack, through unpackInstances) as one
///        undo entry.
/// @return The first holder's failure; that holder is skipped and the others are still unpacked
auto unpackSelected(EditorContext& editor) -> std::expected<void, Error>;

/// @brief The canvas (UiCanvas) of 'registry' that shows the UI document 'asset': 'preferred' when it shows it (the
///        selected entity), else the first by sort order, then entity, as they draw; null for none.
[[nodiscard]] auto uiCanvasShowing(world::Registry& registry, std::uint64_t asset, world::Entity preferred) -> world::Entity;

/// @brief The offsets that keep a control of the UI document 'document' where it is on screen as a child of another:
///        offsetsKeepingRect with the rectangles of the edit world's canvas that shows the document (uiCanvasShowing,
///        preferring the selected entity), as its last layout left them. None, so a move keeps the control's offsets,
///        without such a canvas or when it was not laid out (a hidden one outside UI mode) or lacks one of the controls.
[[nodiscard]] auto keepRectOnCanvas(EditorContext& editor, std::uint64_t document) -> KeepRect;

/// @brief Where the controls of 'tree' (a canvas's) and their parents are, as its last layout left them: none for a
///        tree that was not laid out (a hidden canvas outside UI mode, or one not drawn yet), and none for the root, a control the tree
///        lacks (not published yet) or one layout skips (it or an ancestor is invisible).
[[nodiscard]] auto shownRects(const ui::ControlTree* tree) -> FindShownRect;

/// @brief shownRects of the edit world's canvas that shows the UI document 'document' (uiCanvasShowing, preferring the
///        selected entity); none without such a canvas.
[[nodiscard]] auto shownRectsOnCanvas(EditorContext& editor, std::uint64_t document) -> FindShownRect;

/// @brief The selected controls the control actions (Delete, Duplicate) act on: selectedRootsBelowRoot of the selected
///        controls' document (the root can't be deleted or duplicated); none if the document is not open.
[[nodiscard]] auto editableSelectedControls(const EditorContext& editor) -> std::vector<ui::ControlId>;

/// @brief Deletes the selected controls (editableSelectedControls) as one undo entry and prunes the control selection;
///        false if there are none or every delete failed (logged).
auto deleteSelectedControls(EditorContext& editor) -> bool;

/// @brief Duplicates the selected controls (editableSelectedControls) as one undo entry and selects the copies; false if
///        there are none or a copy failed (logged).
auto duplicateSelectedControls(EditorContext& editor) -> bool;

/// @brief Instantiates the scene or model 'asset' under 'parent' (a root for a null one), at 'location' if given,
///        undoably, and selects it; false if it failed (logged).
auto instantiateAsset(EditorContext& editor, FrameContext& frame, std::uint64_t asset, world::Entity parent, std::optional<math::Float3> location = std::nullopt) -> bool;
}
