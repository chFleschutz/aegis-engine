module aegis.editor;
import std;
import aegis.asset_library;
import aegis.assets;
import aegis.core;
import aegis.game;
import aegis.math;
import aegis.reflect;
import aegis.serialize;
import aegis.ui;
import aegis.world;
import :edits;

namespace aegis::editor
{
namespace
{
// What a message about 'entity' is about: its StableId.
auto subjectOf(const world::Registry& registry, world::Entity entity) -> log::Subject
{
    return registry.has<StableId>(entity) ? log::Subject::entity(registry.get<StableId>(entity).value) : log::Subject{};
}

auto nameOf(world::Registry& registry, world::Entity entity) -> const char*
{
    return registry.has<Name>(entity) ? registry.get<Name>(entity).name.c_str() : "Entity";
}

// Writes the next entry to undo (Old) or redo (New) and steps the history over it. An entry that can't apply is rolled
// back (applyEdits) and can never apply again: one warning names it, and the side of the history it was on, which
// can no longer be reached past it, is dropped.
auto step(EditSide side, EditorContext& editor, FrameContext& frame) -> bool
{
    auto& history = editor.undoStack();
    const bool undo = side == EditSide::Old;
    const auto edits = undo ? history.nextUndo() : history.nextRedo();
    if (edits.empty())
        return false;
    const auto failures = applyEdits(editWorld(editor, frame), edits, side);
    if (failures.empty())
    {
        (void)(undo ? history.undo() : history.redo());
        return true;
    }
    // Read before the drop: the entry dies with it
    const auto title = entryTitle(edits, undo ? history.nextUndoTitle() : history.nextRedoTitle(), editor.world()->registry());
    std::string reasons;
    for (const auto& failure : failures)
        reasons += std::format("{}{}: {}", reasons.empty() ? "" : "; ", failure.edit, describe(failure.error));
    log::warn("Cannot {} {}, so it and everything {} it leave the history: {}", undo ? "undo" : "redo", title, undo ? "before" : "after", reasons);
    if (undo)
        history.dropUndoSide();
    else
        history.dropRedoSide();
    return false;
}
}

auto resolveAssets(FrameContext& frame) -> PrepareField
{
    return [&frame](const reflect::TypeInfo& type, void* object) { frame.assets.resolve(type, object, frame.types); };
}

auto editWorld(EditorContext& editor, FrameContext& frame) -> EditWorld
{
    return EditWorld{
        .types = frame.types,
        .registry = editor.world()->registry(),
        .prepare = resolveAssets(frame),
        .materials = &editor.materials(),
        .applyMaterial = [&frame](const MaterialDocument& document) -> std::expected<void, Error> {
            if (auto applied = frame.assets.applyMaterialFile(assets::AssetId{ document.asset() }, document.file()); !applied)
                return makeAssetError(describe(applied.error()), std::format("cannot show the edit of '{}'", document.fileName()));
            return {};
        },
        .uiDocuments = &editor.uiDocuments(),
        .skeletons = &editor.skeletons(),
        .applySockets = [&frame](const SkeletonDocument& document) -> std::expected<void, Error> {
            if (auto set = frame.assets.setSkeletonSockets(assets::AssetId{ document.asset() }, document.sockets()); !set)
                return makeAssetError(describe(set.error()), std::format("cannot show the sockets of '{}'", document.fileName()));
            return {};
        },
        .scene = editor.scene().value_or(0),
    };
}

auto skeletonReadOnlyReason(FrameContext& frame, const SkeletonDocument& document) -> std::string
{
    const auto& database = frame.assets.store();
    const auto* entry = database.find(assets::AssetId{ document.model() });
    const auto* project = frame.assets.projectStore();
    if (!entry || !project)
        return std::format("'{}' is no longer in the project", document.path());
    if (project->readOnly(*entry))
        return "Engine content is read-only";
    const auto sidecar = frame.assets.modelSidecar(assets::AssetId{ document.model() });
    if (!sidecar)
        return std::format("Its sidecar cannot be read: {}", describe(sidecar.error()));
    if (!sidecar->keepReason.empty())
        return std::format("'{}' is kept as it is, as {}: edit its sockets there by hand", document.sidecarName(), sidecar->keepReason);
    return {};
}

auto undoEdit(EditorContext& editor, FrameContext& frame) -> bool
{
    return step(EditSide::Old, editor, frame);
}

auto redoEdit(EditorContext& editor, FrameContext& frame) -> bool
{
    return step(EditSide::New, editor, frame);
}

auto duplicateSelected(EditorContext& editor, FrameContext& frame) -> bool
{
    if (!editor.world())
        return false;
    auto& registry = editor.world()->registry();
    const auto roots = selectedRoots(registry, editor.selection());
    if (roots.empty())
        return false;
    auto copies = duplicateEntities(editWorld(editor, frame), editor.undoStack(), roots);
    if (!copies)
    {
        if (roots.size() == 1)
        {
            const log::SubjectScope subject{ subjectOf(registry, roots.front()) };
            log::warn("Cannot duplicate '{}': {}", nameOf(registry, roots.front()), describe(copies.error()));
        }
        else
            log::warn("Cannot duplicate the selection: {}", describe(copies.error()));
        return false;
    }
    std::vector<StableId> ids;
    for (const auto copy : *copies)
        ids.push_back(registry.get<StableId>(copy));
    editor.selection().assign(ids);
    return true;
}

auto destroySelected(EditorContext& editor, FrameContext& frame) -> bool
{
    if (!editor.world())
        return false;
    auto& registry = editor.world()->registry();
    const auto roots = selectedRoots(registry, editor.selection());
    if (roots.empty())
        return false;
    auto& history = editor.undoStack();
    std::optional<UndoGroup> group;
    if (roots.size() > 1)
        group.emplace(history, std::format("Delete {} entities", roots.size()));

    bool destroyed = false;
    for (const auto root : roots)
    {
        const std::string name = nameOf(registry, root);
        const log::SubjectScope subject{ subjectOf(registry, root) };
        if (auto result = destroyEntity(editWorld(editor, frame), history, root))
            destroyed = true;
        else
            log::warn("Cannot destroy '{}': {}", name, describe(result.error()));
    }
    editor.selection().clear();
    return destroyed;
}

auto copySelected(EditorContext& editor, FrameContext& frame) -> std::optional<std::string>
{
    if (!editor.world())
        return std::nullopt;
    auto& registry = editor.world()->registry();
    const auto roots = selectedRoots(registry, editor.selection());
    if (roots.empty())
        return std::nullopt;
    auto subtrees = copySubtrees(editWorld(editor, frame), roots);
    if (!subtrees)
    {
        log::warn("Cannot copy the selection: {}", describe(subtrees.error()));
        return std::nullopt;
    }
    return serialize::writeSubtrees(*subtrees);
}

auto cutSelected(EditorContext& editor, FrameContext& frame) -> std::optional<std::string>
{
    auto text = copySelected(editor, frame);
    if (!text)
        return std::nullopt;
    auto& registry = editor.world()->registry();
    const auto roots = selectedRoots(registry, editor.selection());
    const std::string title = roots.size() == 1 ? std::format("Cut '{}'", nameOf(registry, roots.front())) : std::format("Cut {} entities", roots.size());
    const UndoGroup group{ editor.undoStack(), title };
    destroySelected(editor, frame);
    return text;
}

auto holdsSubtrees(const reflect::TypeRegistry& types, std::string_view text) -> bool
{
    const auto subtrees = serialize::parseSubtrees(text, types);
    return subtrees && !subtrees->empty();
}

auto pasteText(EditorContext& editor, FrameContext& frame, std::string_view text) -> bool
{
    if (!editor.world())
        return false;
    const auto subtrees = serialize::parseSubtrees(text, frame.types);
    if (!subtrees || subtrees->empty())
        return false;

    // After the active entity among its siblings; root entities have no order, so pasted ones come last
    auto& registry = editor.world()->registry();
    world::Entity parent;
    std::size_t index = 0;
    if (const auto active = editor.selectedEntity())
    {
        if (entityAccess(registry, active) != EntityAccess::Plain)
        {
            log::warn("Cannot paste beside '{}': it is part of a scene instance", nameOf(registry, active));
            return false;
        }
        if (registry.has<Parent>(active) && registry.get<Parent>(active).entity)
        {
            parent = registry.get<Parent>(active).entity;
            for (auto child = registry.get<Children>(parent).first; child && child != active; child = registry.get<Siblings>(child).next)
                ++index;
            ++index;
        }
    }

    auto copies = pasteSubtrees(editWorld(editor, frame), editor.undoStack(), parent, index, *subtrees);
    if (!copies)
    {
        log::warn("Cannot paste the entities: {}", describe(copies.error()));
        return false;
    }
    std::vector<StableId> ids;
    for (const auto copy : *copies)
        ids.push_back(registry.get<StableId>(copy));
    editor.selection().assign(ids);
    return true;
}

auto canUnpackSelected(const EditorContext& editor) -> bool
{
    if (!editor.world())
        return false;
    auto& registry = editor.world()->registry();
    return std::ranges::any_of(selectedRoots(registry, editor.selection()), [&registry](world::Entity root) { return canUnpack(registry, root); });
}

auto unpackSelected(EditorContext& editor, FrameContext& frame) -> bool
{
    if (!editor.world())
        return false;
    auto& registry = editor.world()->registry();
    std::vector<world::Entity> holders;
    for (const auto root : selectedRoots(registry, editor.selection()))
    {
        if (canUnpack(registry, root))
            holders.push_back(root);
    }
    if (holders.empty())
        return false;
    auto& history = editor.undoStack();
    std::optional<UndoGroup> group;
    if (holders.size() > 1)
        group.emplace(history, std::format("Unpack {} instances", holders.size()));

    bool unpacked = false;
    for (const auto holder : holders)
    {
        const log::SubjectScope subject{ subjectOf(registry, holder) };
        if (auto result = unpackInstance(editWorld(editor, frame), history, holder))
            unpacked = true;
        else
            log::warn("Cannot unpack '{}': {}", nameOf(registry, holder), describe(result.error()));
    }
    return unpacked;
}

auto uiCanvasShowing(world::Registry& registry, std::uint64_t asset, world::Entity preferred) -> world::Entity
{
    const auto shows = [asset](const UiCanvas& canvas) { return canvas.document.id().value == asset; };
    if (registry.valid(preferred) && registry.has<UiCanvas>(preferred) && shows(registry.get<UiCanvas>(preferred)))
        return preferred;
    // The first as the canvases draw: by sort order, then entity
    std::optional<std::pair<std::int32_t, std::underlying_type_t<entt::entity>>> first;
    world::Entity found;
    for (auto&& [entity, canvas] : registry.view<UiCanvas>().each())
    {
        const std::pair key{ canvas.sortOrder, std::to_underlying(entity) };
        if (shows(canvas) && (!first || key < *first))
        {
            first = key;
            found = world::Entity{ entity };
        }
    }
    return found;
}

namespace
{
// The tree of the edit world's canvas that shows the UI document 'document', if a view laid it out
auto laidOutCanvasTree(EditorContext& editor, std::uint64_t document) -> const ui::ControlTree*
{
    auto* world = editor.editWorld();
    if (!world)
        return nullptr;
    auto& registry = world->registry();
    // The selected entity, found in the edit world: the play world shares its StableIds
    const auto active = editor.selection().active();
    const auto canvasEntity = uiCanvasShowing(registry, document, active ? registry.find(*active) : world::Entity{});
    if (!canvasEntity)
        return nullptr;
    const auto* tree = registry.get<UiCanvas>(canvasEntity).tree();
    if (!tree || tree->root().rect().size.x <= 0.0f || tree->root().rect().size.y <= 0.0f)
        return nullptr; // Not laid out: a hidden canvas, or one not drawn yet
    return tree;
}
}

auto shownRects(const ui::ControlTree* tree) -> FindShownRect
{
    if (!tree || tree->root().rect().size.x <= 0.0f || tree->root().rect().size.y <= 0.0f)
        return {};
    return [tree](ui::ControlId id) -> std::optional<ShownRect> {
        const auto* control = tree->find(id);
        if (!control || !control->parent() || !shownByLayout(*control))
            return std::nullopt;
        return ShownRect{ .rect = control->rect(), .parentRect = control->parent()->rect(), .scale = tree->scale() };
    };
}

auto shownRectsOnCanvas(EditorContext& editor, std::uint64_t document) -> FindShownRect
{
    return shownRects(laidOutCanvasTree(editor, document));
}

auto keepRectOnCanvas(EditorContext& editor, std::uint64_t document) -> KeepRect
{
    const auto* tree = laidOutCanvasTree(editor, document);
    if (!tree)
        return {};
    return [tree](const ui::Control& control, const ui::Control& newParent) -> std::optional<ui::Sides> {
        const auto* shown = tree->find(control.id());
        const auto* parent = tree->find(newParent.id());
        if (!shown || !parent)
            return std::nullopt; // Not published to the canvas yet
        for (const auto* above = shown; above; above = above->parent())
        {
            if (!above->visible())
                return std::nullopt; // Layout skips it: its rectangle is an old one, or none
        }
        return offsetsKeepingRect(control.anchors(), shown->rect(), parent->rect(), tree->scale());
    };
}

auto editableSelectedControls(const EditorContext& editor) -> std::vector<ui::ControlId>
{
    const auto& selection = editor.controlSelection();
    const auto* document = editor.uiDocuments().find(selection.document());
    if (!document)
        return {};
    return selectedRootsBelowRoot(document->tree(), selection);
}

auto deleteSelectedControls(EditorContext& editor, FrameContext& frame) -> bool
{
    const auto roots = editableSelectedControls(editor);
    if (roots.empty())
        return false;
    auto& selection = editor.controlSelection();
    auto* document = editor.uiDocuments().find(selection.document());
    const auto deleted = deleteControls(editWorld(editor, frame), editor.undoStack(), document->asset(), roots);
    if (!deleted)
        log::warn("Cannot delete the controls in '{}': {}", document->fileName(), describe(deleted.error()));
    selection.prune(document->tree());
    return deleted.has_value();
}

auto duplicateSelectedControls(EditorContext& editor, FrameContext& frame) -> bool
{
    const auto roots = editableSelectedControls(editor);
    if (roots.empty())
        return false;
    auto& selection = editor.controlSelection();
    auto* document = editor.uiDocuments().find(selection.document());
    const auto copies = duplicateControls(editWorld(editor, frame), editor.undoStack(), document->asset(), roots);
    if (!copies)
    {
        log::warn("Cannot duplicate the controls in '{}': {}", document->fileName(), describe(copies.error()));
        return false;
    }
    selection.assign(document->asset(), *copies);
    return true;
}

auto instantiateAsset(EditorContext& editor, FrameContext& frame, std::uint64_t asset, world::Entity parent, std::optional<math::Float3> location) -> bool
{
    auto& registry = editor.world()->registry();
    const auto edits = editWorld(editor, frame);
    const log::SubjectScope subject{ log::Subject::asset(asset) };
    const auto create = [&](world::Entity at) -> std::expected<world::Entity, Error> {
        auto holder = frame.assets.instantiateScene(*editor.world(), frame.types, assets::AssetId{ asset }, at);
        const auto* transformType = frame.types.find<Transform>();
        if (holder && location && transformType)
        {
            const FieldValues values{ { .field = "location", .value = reflect::Value{ *location } } };
            if (auto written = writeComponent(*transformType, registry, *holder, &registry.get<Transform>(*holder), values, edits.prepare); !written)
            {
                const log::SubjectScope placed{ subjectOf(registry, *holder) };
                log::warn("Cannot place the instance: {}", reflect::describe(written.error()));
            }
        }
        if (!holder)
            return makeAssetError(describe(holder.error()), "cannot instantiate the scene");
        return *holder;
    };
    auto holder = instantiateEntity(edits, editor.undoStack(), parent, create);
    if (!holder)
    {
        log::warn("Cannot instantiate {}: {}", assets::AssetId{ asset }, describe(holder.error()));
        return false;
    }
    editor.select(*holder);
    return true;
}
}
