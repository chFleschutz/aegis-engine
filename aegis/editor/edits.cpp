module aegis.editor;
import std;
import aegis.asset_library;
import aegis.assets;
import aegis.core;
import aegis.game;
import aegis.math;
import aegis.reflect;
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

// Writes the next entry to undo (Old) or redo (New) and steps the history over it. An entry that can't apply is rolled
// back (applyEdits) and can never apply again: one warning names it, and the side of the history it was on, which
// can no longer be reached past it, is dropped.
auto step(EditSide side, EditorContext& editor) -> bool
{
    auto& history = editor.undoStack();
    const bool undo = side == EditSide::Old;
    const auto edits = undo ? history.nextUndo() : history.nextRedo();
    if (edits.empty())
        return false;
    const auto failures = applyEdits(editor.edits(), edits, side);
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

auto resolveAssets(AssetLibrary& assets) -> PrepareField
{
    return [&assets](const reflect::TypeInfo& type, void* object) { assets.resolve(type, object); };
}

auto sidecarReadOnlyReason(FrameContext& frame, std::uint64_t file, std::string_view path) -> std::string
{
    const auto& database = frame.assets.store();
    const auto* entry = database.find(assets::AssetId{ file });
    const auto* project = frame.assets.projectStore();
    if (!entry || !project)
        return std::format("'{}' is no longer in the project", path);
    if (project->readOnly(*entry))
        return "Engine content is read-only";
    const auto sidecar = frame.assets.fileSidecar(assets::AssetId{ file });
    if (!sidecar)
        return std::format("Its sidecar cannot be read: {}", describe(sidecar.error()));
    if (!sidecar->keepReason.empty())
        return std::format("'{}.meta' is kept as it is, as {}: edit it by hand", path.substr(path.rfind('/') + 1), sidecar->keepReason); // npos + 1 is 0
    return {};
}

auto undoEdit(EditorContext& editor) -> bool
{
    return step(EditSide::Old, editor);
}

auto redoEdit(EditorContext& editor) -> bool
{
    return step(EditSide::New, editor);
}

auto laidOut(const ui::ControlTree* tree) -> bool
{
    return tree && tree->root().rect().size.x > 0.0f && tree->root().rect().size.y > 0.0f;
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
auto editWorldTree(EditorContext& editor, std::uint64_t document) -> const ui::ControlTree*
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
    return laidOut(tree) ? tree : nullptr; // Not laid out: a hidden canvas, or one not drawn yet
}

// The laid-out tree that says where the controls of the UI document 'document' are: the edit world's canvas's, else the
// one its window draws. While playing only the window's: the edit world doesn't update, so its canvas has the layout from
// before Play
auto laidOutCanvasTree(EditorContext& editor, std::uint64_t document) -> const ui::ControlTree*
{
    if (!editor.playing())
    {
        if (const auto* tree = editWorldTree(editor, document))
            return tree;
    }
    const auto* tree = editor.windowCanvas(document);
    return laidOut(tree) ? tree : nullptr;
}
}

auto shownRects(const ui::ControlTree* tree) -> FindShownRect
{
    if (!laidOut(tree))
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

auto deleteSelectedControls(EditorContext& editor) -> bool
{
    const auto roots = editableSelectedControls(editor);
    if (roots.empty())
        return false;
    auto& selection = editor.controlSelection();
    auto* document = editor.uiDocuments().find(selection.document());
    const auto deleted = deleteControls(editor.edits(), editor.undoStack(), document->asset(), roots);
    if (!deleted)
        log::warn("Cannot delete the controls in '{}': {}", document->fileName(), describe(deleted.error()));
    selection.prune(document->tree());
    return deleted.has_value();
}

auto duplicateSelectedControls(EditorContext& editor) -> bool
{
    const auto roots = editableSelectedControls(editor);
    if (roots.empty())
        return false;
    auto& selection = editor.controlSelection();
    auto* document = editor.uiDocuments().find(selection.document());
    const auto copies = duplicateControls(editor.edits(), editor.undoStack(), document->asset(), roots);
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
    const auto edits = editor.edits();
    const log::SubjectScope subject{ log::Subject::asset(asset) };
    const auto create = [&](world::Entity at) -> std::expected<world::Entity, Error> {
        auto holder = frame.assets.instantiateScene(*editor.world(), assets::AssetId{ asset }, at);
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
