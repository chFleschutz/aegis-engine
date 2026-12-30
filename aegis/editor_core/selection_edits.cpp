module aegis.editor.core;
import std;
import aegis.reflect;
import aegis.serialize;
import aegis.world;

namespace aegis::editor
{
namespace
{
auto nameOf(world::Registry& registry, world::Entity entity) -> const char*
{
    return registry.has<Name>(entity) ? registry.get<Name>(entity).name.c_str() : "Entity";
}
}

auto duplicateSelected(EditorContext& editor) -> std::expected<void, Error>
{
    if (!editor.world())
        return {};
    auto& registry = editor.world()->registry();
    const auto roots = selectedRoots(registry, editor.selection());
    if (roots.empty())
        return {};
    auto copies = duplicateEntities(editor.edits(), editor.undoStack(), roots);
    if (!copies)
        return std::unexpected{ std::move(copies.error()) };
    std::vector<StableId> ids;
    for (const auto copy : *copies)
        ids.push_back(registry.get<StableId>(copy));
    editor.selection().assign(ids);
    return {};
}

auto destroySelected(EditorContext& editor) -> std::expected<void, Error>
{
    if (!editor.world())
        return {};
    const auto roots = selectedRoots(editor.world()->registry(), editor.selection());
    if (roots.empty())
        return {};
    auto destroyed = destroyEntities(editor.edits(), editor.undoStack(), roots);
    editor.selection().clear(); // Also after a failure: the roots that could be destroyed are gone
    return destroyed;
}

auto copySelected(EditorContext& editor) -> std::expected<std::string, Error>
{
    if (!editor.world())
        return std::string{};
    const auto roots = selectedRoots(editor.world()->registry(), editor.selection());
    if (roots.empty())
        return std::string{};
    auto subtrees = copySubtrees(editor.edits(), roots);
    if (!subtrees)
        return std::unexpected{ std::move(subtrees.error()) };
    return serialize::writeSubtrees(*subtrees);
}

auto cutSelected(EditorContext& editor) -> std::expected<std::string, Error>
{
    auto text = copySelected(editor);
    if (!text || text->empty())
        return text;
    auto& registry = editor.world()->registry();
    const auto roots = selectedRoots(registry, editor.selection());
    const std::string title = roots.size() == 1 ? std::format("Cut '{}'", nameOf(registry, roots.front())) : std::format("Cut {} entities", roots.size());
    const UndoGroup group{ editor.undoStack(), title };
    if (auto destroyed = destroySelected(editor); !destroyed)
        return std::unexpected{ std::move(destroyed.error()) };
    return text;
}

auto holdsSubtrees(const reflect::TypeRegistry& types, std::string_view text) -> bool
{
    const auto subtrees = serialize::parseSubtrees(text, types);
    return subtrees && !subtrees->empty();
}

auto pasteText(EditorContext& editor, std::string_view text) -> std::expected<void, Error>
{
    if (!editor.world())
        return {};
    const auto edits = editor.edits();
    const auto subtrees = serialize::parseSubtrees(text, edits.types);
    if (!subtrees || subtrees->empty())
        return {};

    // After the active entity among its siblings; root entities have no order, so pasted ones come last
    auto& registry = editor.world()->registry();
    world::Entity parent;
    std::size_t index = 0;
    if (const auto active = editor.selectedEntity())
    {
        if (entityAccess(registry, active) != EntityAccess::Plain)
            return makeError(ErrorCode::NotEditable, std::format("cannot paste beside '{}': it is part of a scene instance", nameOf(registry, active)));
        parent = registry.parent(active);
        if (parent)
        {
            for (const auto child : registry.children(parent))
            {
                if (child == active)
                    break;
                ++index;
            }
            ++index;
        }
    }

    auto copies = pasteSubtrees(edits, editor.undoStack(), parent, index, *subtrees);
    if (!copies)
        return std::unexpected{ std::move(copies.error()) };
    std::vector<StableId> ids;
    for (const auto copy : *copies)
        ids.push_back(registry.get<StableId>(copy));
    editor.selection().assign(ids);
    return {};
}

auto canUnpackSelected(const EditorContext& editor) -> bool
{
    if (!editor.world())
        return false;
    auto& registry = editor.world()->registry();
    return std::ranges::any_of(selectedRoots(registry, editor.selection()), [&registry](world::Entity root) { return canUnpack(registry, root); });
}

auto unpackSelected(EditorContext& editor) -> std::expected<void, Error>
{
    if (!editor.world())
        return {};
    auto& registry = editor.world()->registry();
    std::vector<world::Entity> holders;
    for (const auto root : selectedRoots(registry, editor.selection()))
    {
        if (canUnpack(registry, root))
            holders.push_back(root);
    }
    if (holders.empty())
        return {};
    return unpackInstances(editor.edits(), editor.undoStack(), holders);
}
}
