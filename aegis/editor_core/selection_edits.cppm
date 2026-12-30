export module aegis.editor.core:selection_edits;
import std;
import aegis.reflect;
import :commands;
import :context;
import :error;
import :hierarchy;

// The edits of the selected entities (Selection), for the menus and shortcuts. Without a world each changes nothing and
// returns success (canUnpackSelected: false). Those that act on the selection do the same when it is empty; pasteText
// needs none and then pastes root entities. A failure is returned, for the caller to log.
export namespace aegis::editor
{
/// @brief Duplicates the selected roots (selectedRoots, through duplicateEntities) as one undo entry and selects the
///        copies.
/// @return Why the copy failed (nothing changed then)
auto duplicateSelected(EditorContext& editor) -> std::expected<void, Error>;

/// @brief Destroys the selected roots (selectedRoots) and their descendants as one undo entry (destroyEntities) and
///        clears the selection, also after a failure.
/// @return The first failure; a root that fails is skipped and the others are still destroyed
auto destroySelected(EditorContext& editor) -> std::expected<void, Error>;

/// @brief The selected roots (selectedRoots) as subtrees text for the clipboard (copySubtrees, serialize::writeSubtrees);
///        an empty text for an empty selection.
/// @return Why the copy failed
[[nodiscard]] auto copySelected(EditorContext& editor) -> std::expected<std::string, Error>;

/// @brief copySelected, then destroySelected, as one undo entry ("Cut 3 entities"); an empty text, and nothing
///        destroyed, for an empty selection.
/// @return Why the copy failed (nothing destroyed then), or destroySelected's failure (the text is lost then, and the
///         roots that were destroyed are the one undo entry)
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
/// @return The first failure; a holder that fails is skipped and the others are still unpacked
auto unpackSelected(EditorContext& editor) -> std::expected<void, Error>;
}
