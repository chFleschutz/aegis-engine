module aegis.editor.core;
import std;
import aegis.assets.data;
import aegis.math;
import aegis.reflect;
import aegis.rhi.types;
import aegis.scripting;
import aegis.serialize;
import aegis.ui;
import aegis.world;

namespace aegis::editor
{
namespace
{
using Result = std::expected<void, Error>;

// 'role' names the entity in the message: "entity", "parent".
auto checkEditable(world::Registry& registry, world::Entity entity, std::string_view role = "entity") -> Result
{
    if (!registry.valid(entity))
        return makeError(ErrorCode::NotEditable, std::format("the {} is null or destroyed", role));
    if (registry.has<serialize::InstanceMember>(entity))
        return makeError(ErrorCode::NotEditable, std::format("the {} is part of a scene instance", role));
    return {};
}

// The holder of an Overridable entity and the entity's local ID in the holder's scene.
struct OverrideTarget
{
    world::Entity holder;
    std::uint64_t localId{ 0 };
};

// The target of the field edits of 'entity': none for a Plain entity, an error for a Locked one.
auto overrideTarget(world::Registry& registry, world::Entity entity) -> std::expected<std::optional<OverrideTarget>, Error>
{
    if (!registry.valid(entity))
        return makeError(ErrorCode::NotEditable, "the entity is null or destroyed");
    if (!registry.has<serialize::InstanceMember>(entity))
        return std::nullopt;
    const auto& member = registry.get<serialize::InstanceMember>(entity);
    const auto holder = registry.find(StableId{ member.holder });
    if (!holder || !registry.has<serialize::SceneInstance>(holder))
        return makeError(ErrorCode::NotEditable, "the entity is part of a scene instance whose holder is gone");
    if (registry.has<serialize::InstanceMember>(holder))
        return makeError(ErrorCode::NotEditable, "the entity is part of a scene instance nested in another; edit the outer instance's scene");
    return OverrideTarget{ .holder = holder, .localId = member.localId };
}

// The override edit of the fields 'newValues' of the entity's component 'type', from 'oldValues', recording all of them as
// overridden; only the fields whose value changes or that have no override yet are kept, and no read-only one.
auto overrideEdit(world::Registry& registry, world::Entity entity, const OverrideTarget& target, const reflect::TypeInfo& type,
    const FieldValues& oldValues, const FieldValues& newValues) -> OverrideEdit
{
    const auto& instance = registry.get<serialize::SceneInstance>(target.holder);
    OverrideEdit edit{ .holder = registry.get<StableId>(target.holder), .localId = target.localId, .entity = registry.get<StableId>(entity), .type = type.name };
    for (const auto& value : newValues)
    {
        const auto old = std::ranges::find(oldValues, value.field, &FieldValue::field);
        const auto* field = type.findField(value.field);
        if (old == oldValues.end() || !field || field->meta.readOnly)
            continue;
        const bool overridden = instance.findOverride(target.localId, type.name, value.field) != nullptr;
        if (sameValue(old->value, value.value) && overridden)
            continue;
        edit.oldValues.push_back(*old);
        edit.newValues.push_back(value);
        if (overridden)
            edit.oldOverridden.push_back(value.field);
        edit.newOverridden.push_back(value.field);
    }
    return edit;
}

auto idOf(world::Registry& registry, world::Entity entity) -> std::optional<StableId>
{
    return entity ? std::optional{ registry.get<StableId>(entity) } : std::nullopt;
}

// The entity's index among its parent's children; 0 for a root.
auto indexOf(world::Registry& registry, world::Entity entity) -> std::size_t
{
    const auto parent = registry.parent(entity);
    if (!parent)
        return 0;
    std::size_t index = 0;
    for (const auto child : registry.children(parent))
    {
        if (child == entity)
            break;
        ++index;
    }
    return index;
}

auto snapshot(const EditWorld& world, world::Entity root) -> std::expected<serialize::Scene, Error>
{
    auto scene = serialize::saveScene(world.registry, world.types, root, world.registry.get<StableId>(root).value);
    if (!scene)
        return makeError(scene.error(), "cannot capture the entities");
    return std::move(*scene);
}

// An error when the subtree of 'root', just created in the edited scene, holds that scene through its instances: saved, the
// scene would hold itself and no longer open. A world with no scene file checks nothing.
auto checkNoInstanceCycle(const EditWorld& world, world::Entity root) -> Result
{
    if (world.scene != 0 && serialize::holdsScene(world.registry, world.scene, root))
        return makeError(ErrorCode::InstanceCycle, std::format("the instance holds the scene {:016x} it would be part of", world.scene));
    return {};
}

// An error unless the editor may add 'type' to an entity: a component with storage that is no holder's link.
auto checkAddable(const reflect::TypeInfo& type) -> Result
{
    if (type.category != reflect::TypeCategory::Component || !type.attachment<world::ComponentStorage>())
        return makeError(ErrorCode::WrongCategory, std::format("'{}' is not a component with storage", type.name));
    if (isInstanceLink(type))
        return makeError(ErrorCode::InstanceLink, std::format("'{}' comes with a scene instance; place the scene instead", type.name));
    return {};
}

// Applies 'edit' and records it once it applied.
auto perform(const EditWorld& world, UndoStack& history, Edit edit, bool continuous = false) -> Result
{
    if (auto applied = applyEdit(world, edit, EditSide::New); !applied)
        return applied;
    history.record(std::move(edit), continuous);
    return {};
}

// The field values of a default instance of 'type'.
auto defaultValues(const reflect::TypeInfo& type) -> std::expected<FieldValues, Error>
{
    auto instance = type.create();
    if (!instance)
        return makeError(instance.error(), std::format("cannot create a default '{}'", type.name));
    return fieldValues(type, instance->get());
}

// The entity's component 'type', or with 'scriptIndex' its script of that number and type; null if it has none.
auto findObject(const EditWorld& world, world::Entity entity, const reflect::TypeInfo& type, std::optional<std::size_t> scriptIndex) -> void*
{
    if (!scriptIndex)
    {
        const auto* storage = type.attachment<world::ComponentStorage>();
        return storage ? storage->find(world.registry, entity) : nullptr;
    }
    if (!world.registry.has<scripting::Scripts>(entity))
        return nullptr;
    const auto& entries = world.registry.get<scripting::Scripts>(entity).entries;
    return *scriptIndex < entries.size() && entries[*scriptIndex].name == type.name ? entries[*scriptIndex].object : nullptr;
}

// Whether another field of 'type' is active only for some values of 'field' (a Collider's shape, which decides about its
// radius): an edit of it goes through changeFields, whose undo writes back every field (of an instance member, every
// field active before the edit), so undo brings back the values the fields had with the old one.
auto controlsFields(const reflect::TypeInfo& type, const reflect::FieldInfo& field) -> bool
{
    return std::ranges::any_of(type.fields, [&](const reflect::FieldInfo& other) { return other.activeWhen && other.activeWhen->field == field.name; });
}

// Widens the old side of 'edit', which changes a field that decides about others, to every field active before it (in
// 'oldValues', the object's values before the edit) and the edit's own: the deciding field's setter resets the rest, so
// undo writes them back after it, in the type's order, with the overrides they had. An inactive field keeps its stored
// override, and a read-only or state field is not the editor's to write.
auto widenOldSide(world::Registry& registry, const OverrideTarget& target, const reflect::TypeInfo& type, const void* object,
    const FieldValues& oldValues, OverrideEdit& edit) -> void
{
    const auto& instance = registry.get<serialize::SceneInstance>(target.holder);
    FieldValues values;
    std::vector<std::string> overridden;
    for (const reflect::FieldInfo& field : type.fields)
    {
        const auto own = std::ranges::find(edit.oldValues, field.name, &FieldValue::field);
        const auto before = std::ranges::find(oldValues, field.name, &FieldValue::field);
        if (own != edit.oldValues.end())
            values.push_back(*own);
        else if (before != oldValues.end() && type.isActive(object, field) && !field.meta.readOnly && !field.state)
            values.push_back(*before);
        else
            continue;
        if (instance.findOverride(target.localId, type.name, field.name))
            overridden.push_back(field.name);
    }
    edit.oldValues = std::move(values);
    edit.oldOverridden = std::move(overridden);
}

// Writes 'changes' (fields of the entity's component or script) as one edit that undo reverts whole.
auto changeFields(const EditWorld& world, UndoStack& history, world::Entity entity, const reflect::TypeInfo& type, std::optional<std::size_t> scriptIndex, FieldValues changes) -> Result
{
    const auto target = overrideTarget(world.registry, entity);
    if (!target)
        return std::unexpected{ target.error() };
    if (*target && scriptIndex)
        return makeError(ErrorCode::NotEditable, "the scripts of a scene instance's entity cannot be overridden");
    const void* object = findObject(world, entity, type, scriptIndex);
    if (!object)
        return makeError(ErrorCode::MissingComponent, std::format("the entity has no '{}'", type.name));

    auto oldValues = fieldValues(type, object);
    auto newValues = oldValues;
    for (auto& changed : changes)
    {
        const auto field = std::ranges::find(newValues, changed.field, &FieldValue::field);
        if (field != newValues.end())
            field->value = std::move(changed.value);
    }
    if (*target)
    {
        // Only the fields that change become overrides
        FieldValues changed;
        for (const auto& value : newValues)
        {
            const auto old = std::ranges::find(oldValues, value.field, &FieldValue::field);
            if (old != oldValues.end() && !sameValue(old->value, value.value))
                changed.push_back(value);
        }
        auto edit = overrideEdit(world.registry, entity, **target, type, oldValues, changed);
        if (edit.newValues.empty())
            return {};
        const bool controls = std::ranges::any_of(edit.newValues, [&type](const FieldValue& value) {
            const auto* field = type.findField(value.field);
            return field && controlsFields(type, *field);
        });
        if (controls)
            widenOldSide(world.registry, **target, type, object, oldValues, edit);
        return perform(world, history, std::move(edit));
    }
    return perform(world, history, ComponentEdit{ .entity = world.registry.get<StableId>(entity), .type = type.name, .scriptIndex = scriptIndex, .oldValues = std::move(oldValues), .newValues = std::move(newValues) });
}
}

auto createEntity(const EditWorld& world, UndoStack& history, std::string name, world::Entity parent, std::span<const reflect::TypeInfo* const> components)
    -> std::expected<world::Entity, Error>
{
    auto& registry = world.registry;
    if (parent)
    {
        if (auto editable = checkEditable(registry, parent, "parent"); !editable)
            return std::unexpected{ std::move(editable.error()) };
    }
    for (const auto* type : components)
    {
        if (auto allowed = checkAddable(*type); !allowed)
            return std::unexpected{ std::move(allowed.error()) };
    }

    const auto entity = registry.create(name);
    for (const auto* type : components)
    {
        if (auto added = addComponent(*type, registry, entity); !added)
        {
            registry.destroyKeepingChildren(entity);
            return makeError(added.error(), std::format("cannot add '{}'", type->name));
        }
    }
    if (parent)
        std::ignore = registry.addChild(parent, entity); // Both are valid, and a new entity has no children
    auto scene = snapshot(world, entity);
    if (!scene)
    {
        registry.destroyKeepingChildren(entity);
        return std::unexpected{ scene.error() };
    }
    history.record(SubtreeEdit{ .subtree = std::move(*scene), .root = registry.get<StableId>(entity), .parent = idOf(registry, parent), .index = indexOf(registry, entity) });
    return entity;
}

auto instantiateEntity(const EditWorld& world, UndoStack& history, world::Entity parent, const CreateInstance& create)
    -> std::expected<world::Entity, Error>
{
    auto& registry = world.registry;
    if (parent)
    {
        if (auto editable = checkEditable(registry, parent, "parent"); !editable)
            return std::unexpected{ std::move(editable.error()) };
    }

    const auto holder = create(parent);
    if (!holder)
        return std::unexpected{ holder.error() };
    if (auto acyclic = checkNoInstanceCycle(world, *holder); !acyclic)
    {
        registry.destroy(*holder);
        return std::unexpected{ std::move(acyclic.error()) };
    }
    auto scene = snapshot(world, *holder);
    if (!scene)
    {
        registry.destroy(*holder);
        return std::unexpected{ scene.error() };
    }
    history.record(SubtreeEdit{ .subtree = std::move(*scene), .root = registry.get<StableId>(*holder), .parent = idOf(registry, parent), .index = indexOf(registry, *holder) });
    return *holder;
}

auto destroyEntity(const EditWorld& world, UndoStack& history, world::Entity entity) -> std::expected<void, Error>
{
    auto& registry = world.registry;
    if (auto editable = checkEditable(registry, entity); !editable)
        return editable;
    auto scene = snapshot(world, entity);
    if (!scene)
        return std::unexpected{ scene.error() };
    return perform(world, history,
        SubtreeEdit{ .subtree = std::move(*scene), .root = registry.get<StableId>(entity), .parent = idOf(registry, registry.parent(entity)), .index = indexOf(registry, entity), .destroy = true });
}

auto duplicateEntities(const EditWorld& world, UndoStack& history, std::span<const world::Entity> roots) -> std::expected<std::vector<world::Entity>, Error>
{
    auto& registry = world.registry;
    std::vector<serialize::Scene> scenes;
    for (const auto root : roots)
    {
        if (auto editable = checkEditable(registry, root); !editable)
            return std::unexpected{ std::move(editable.error()) };
        auto scene = snapshot(world, root);
        if (!scene)
            return std::unexpected{ std::move(scene.error()) };
        scenes.push_back(std::move(*scene));
    }
    // One set of new IDs, so references between the subtrees name the copies
    const auto renamed = serialize::renameSubtrees(scenes, registry, serialize::EntityIds::New);

    // Every copy is created before any is recorded, so a failure leaves nothing behind
    std::vector<world::Entity> copies;
    std::vector<std::pair<world::Entity, std::size_t>> places; // Each copy's parent and index as it was created
    const auto rollback = [&registry, &copies] {
        for (const auto copy : copies)
            registry.destroy(copy);
    };
    for (std::size_t i = 0; i < roots.size(); ++i)
    {
        const auto parent = registry.parent(roots[i]);
        const auto index = indexOf(registry, roots[i]) + 1;
        auto copy = serialize::instantiate(registry, world.types, renamed[i], parent, index, serialize::EntityIds::Keep, world.prepare);
        if (!copy)
        {
            rollback();
            return makeError(copy.error(), "cannot copy the entities");
        }
        copies.push_back(*copy);
        places.emplace_back(parent, index);
    }

    // Recorded with the copies' IDs, so redo restores the same ones
    std::vector<SubtreeEdit> edits;
    for (std::size_t i = 0; i < copies.size(); ++i)
    {
        auto scene = snapshot(world, copies[i]);
        if (!scene)
        {
            rollback();
            return std::unexpected{ std::move(scene.error()) };
        }
        edits.push_back(SubtreeEdit{ .subtree = std::move(*scene), .root = registry.get<StableId>(copies[i]), .parent = idOf(registry, places[i].first), .index = places[i].second });
    }
    const auto nameOf = [&registry](world::Entity entity) { return registry.has<Name>(entity) ? registry.get<Name>(entity).name : std::string{ "Entity" }; };
    const std::string title = copies.size() == 1 ? std::format("Duplicate '{}'", nameOf(roots.front())) : std::format("Duplicate {} entities", copies.size());
    const UndoGroup group{ history, title };
    for (auto& edit : edits)
        history.record(std::move(edit));
    return copies;
}

auto copySubtrees(const EditWorld& world, std::span<const world::Entity> roots) -> std::expected<std::vector<serialize::Scene>, Error>
{
    auto& registry = world.registry;
    const auto* transformType = world.types.find<Transform>();
    if (!transformType)
        return makeError(ErrorCode::UnknownType, "Transform is not registered");

    std::vector<serialize::Scene> subtrees;
    for (const auto root : roots)
    {
        if (auto editable = checkEditable(registry, root); !editable)
            return std::unexpected{ std::move(editable.error()) };
        auto scene = serialize::saveScene(registry, world.types, root, 0);
        if (!scene)
            return makeError(scene.error(), "cannot capture the entities");

        // The root's Transform, written as its world transform
        const Transform global = world::toLocal(GlobalTransform{}, world::globalFromTransforms(registry, root).matrix);
        const std::uint64_t rootId = registry.get<StableId>(root).value;
        auto& entity = *std::ranges::find(scene->entities, rootId, &serialize::SceneEntity::id);
        const auto component = std::ranges::find(entity.components, transformType, &serialize::SceneComponent::type);
        if (component != entity.components.end())
        {
            for (const auto& value : fieldValues(*transformType, &global))
            {
                const auto* field = transformType->findField(value.field);
                auto node = reflect::toNode(field->kind, value.value, field->enumEntries);
                if (!node)
                    return makeError(node.error(), std::format("cannot write the world transform's '{}'", value.field));
                component->fields.set(value.field, std::move(*node));
            }
        }
        subtrees.push_back(std::move(*scene));
    }
    return subtrees;
}

auto pasteSubtrees(const EditWorld& world, UndoStack& history, world::Entity parent, std::size_t index, std::span<const serialize::Scene> subtrees)
    -> std::expected<std::vector<world::Entity>, Error>
{
    auto& registry = world.registry;
    if (parent)
    {
        if (auto editable = checkEditable(registry, parent, "parent"); !editable)
            return std::unexpected{ std::move(editable.error()) };
    }
    const auto* transformType = world.types.find<Transform>();
    if (!transformType)
        return makeError(ErrorCode::UnknownType, "Transform is not registered");

    // One set of IDs, so references between the subtrees name the copies; a cut entity pasted back keeps its own
    const auto renamed = serialize::renameSubtrees(subtrees, registry, serialize::EntityIds::NewIfUsed);

    // Every copy is created before any is recorded, so a failure leaves nothing behind
    const auto parentGlobal = parent ? world::globalFromTransforms(registry, parent) : GlobalTransform{};
    std::vector<world::Entity> copies;
    const auto rollback = [&registry, &copies] {
        for (const auto copy : copies)
            registry.destroy(copy);
    };
    for (std::size_t i = 0; i < renamed.size(); ++i)
    {
        auto copy = serialize::instantiate(registry, world.types, renamed[i], parent, index + i, serialize::EntityIds::Keep, world.prepare);
        if (!copy)
        {
            rollback();
            return makeError(copy.error(), "cannot paste the entities");
        }
        copies.push_back(*copy);
        // The clipboard carries subtrees between scenes, so a copy may hold an instance of the one edited here
        if (auto acyclic = checkNoInstanceCycle(world, *copy); !acyclic)
        {
            rollback();
            return std::unexpected{ std::move(acyclic.error()) };
        }

        // The subtree holds the root's world transform
        auto& transform = registry.get<Transform>(*copy);
        const Transform local = world::toLocal(parentGlobal, transform.matrix());
        if (auto written = writeComponent(*transformType, registry, *copy, &transform, fieldValues(*transformType, &local), world.prepare); !written)
        {
            rollback();
            return makeError(written.error(), "cannot place the pasted entities");
        }
    }

    // Recorded with the copies' IDs, so redo restores the same ones
    std::vector<SubtreeEdit> edits;
    for (std::size_t i = 0; i < copies.size(); ++i)
    {
        auto scene = snapshot(world, copies[i]);
        if (!scene)
        {
            rollback();
            return std::unexpected{ std::move(scene.error()) };
        }
        edits.push_back(SubtreeEdit{ .subtree = std::move(*scene), .root = registry.get<StableId>(copies[i]), .parent = idOf(registry, parent), .index = index + i });
    }
    const auto nameOf = [&registry](world::Entity entity) { return registry.has<Name>(entity) ? registry.get<Name>(entity).name : std::string{ "Entity" }; };
    const std::string title = copies.size() == 1 ? std::format("Paste '{}'", nameOf(copies.front())) : std::format("Paste {} entities", copies.size());
    const UndoGroup group{ history, title };
    for (auto& edit : edits)
        history.record(std::move(edit));
    return copies;
}

namespace
{
// The control 'control' of the open UI document 'document'.
auto findEditedControl(const EditWorld& world, std::uint64_t document, ui::ControlId control) -> std::expected<std::pair<EditedUiDocument*, ui::Control*>, Error>
{
    auto* edited = world.uiDocuments ? world.uiDocuments->find(document) : nullptr;
    if (!edited)
        return makeError(ErrorCode::MissingDocument, std::format("the UI document {:016x} is not open in the editor", document));
    auto* found = edited->tree().find(control);
    if (!found)
        return makeError(ErrorCode::MissingControl, std::format("'{}' has no control {:016x}", edited->fileName(), control.value));
    return std::pair{ edited, found };
}

// The registered field 'field' of the control's own type (that of the control object, as ControlFieldEdit writes it).
auto controlField(const reflect::TypeRegistry& types, const ui::Control& control, std::string_view field)
    -> std::expected<std::pair<const reflect::TypeInfo*, const reflect::FieldInfo*>, Error>
{
    const auto* type = types.find(std::type_index{ typeid(control) });
    if (!type || type->category != reflect::TypeCategory::Control)
        return makeError(ErrorCode::UnknownType, std::format("the control '{}' is of a type that is not registered as a control", control.name()));
    const auto* info = type->findField(field);
    if (!info)
        return makeError(ErrorCode::UnknownField, std::format("'{}' has no field '{}'", type->name, field));
    return std::pair{ type, info };
}

// Edits the field of one control, as editControlFields does; 'changed' names the elements of 'value' to write.
auto editControlField(const EditWorld& world, UndoStack& history, std::uint64_t document, ui::ControlId control, std::string_view field,
    const reflect::Value& value, VectorElements changed, bool continuous) -> Result
{
    const auto found = findEditedControl(world, document, control);
    if (!found)
        return std::unexpected{ found.error() };
    const auto [edited, object] = *found;
    const auto typed = controlField(world.types, *object, field);
    if (!typed)
        return std::unexpected{ typed.error() };
    const auto [type, info] = *typed;
    auto oldValue = info->getter(dynamic_cast<const void*>(object)); // The accessors take the most derived object
    auto newValue = replaceElements(oldValue, value, changed);
    return perform(world, history,
        ControlFieldEdit{
            .document = document,
            .file = std::string{ edited->fileName() },
            .control = control,
            .name = object->name(),
            .type = type->name,
            .field = info->name,
            .oldValue = std::move(oldValue),
            .newValue = std::move(newValue),
        },
        continuous);
}
}

auto editControlFields(const EditWorld& world, UndoStack& history, std::uint64_t document, std::span<const ui::ControlId> controls,
    std::string_view field, const reflect::Value& value, VectorElements elements, bool continuous) -> std::expected<void, Error>
{
    if (controls.empty())
        return {};
    // A color is picked as a whole (its mixed state shows no channels), so it is written whole
    const auto first = findEditedControl(world, document, controls.front());
    if (!first)
        return std::unexpected{ first.error() };
    const auto typed = controlField(world.types, *first->second, field);
    if (!typed)
        return std::unexpected{ typed.error() };
    const auto* info = typed->second;
    const bool whole = controls.size() == 1 || info->meta.widget == reflect::FieldWidget::Color;
    const VectorElements changed = whole ? VectorElements::All : elements;

    std::optional<UndoGroup> group;
    if (controls.size() > 1)
        group.emplace(history, std::format("Edit {} on {} controls", field, controls.size()), continuous);
    Result result;
    for (const auto control : controls)
    {
        if (auto done = editControlField(world, history, document, control, field, value, changed, continuous); !done && result)
            result = std::move(done);
    }
    return result;
}

auto renameControl(const EditWorld& world, UndoStack& history, std::uint64_t document, ui::ControlId control, std::string name, bool continuous)
    -> std::expected<void, Error>
{
    const auto found = findEditedControl(world, document, control);
    if (!found)
        return std::unexpected{ found.error() };
    const auto [edited, object] = *found;
    if (auto checked = checkControlName(*object, name); !checked)
        return checked;
    return perform(world, history,
        ControlRenameEdit{ .document = document, .file = std::string{ edited->fileName() }, .control = control, .oldName = object->name(), .newName = std::move(name) },
        continuous);
}

auto editControlTheme(const EditWorld& world, UndoStack& history, std::uint64_t document, ui::ControlId control, ui::ThemeStates overrides,
    bool continuous) -> std::expected<void, Error>
{
    const auto found = findEditedControl(world, document, control);
    if (!found)
        return std::unexpected{ found.error() };
    const auto [edited, object] = *found;
    return perform(world, history,
        ControlThemeEdit{
            .document = document,
            .file = std::string{ edited->fileName() },
            .control = control,
            .name = object->name(),
            .oldOverrides = object->themeOverrides(),
            .newOverrides = std::move(overrides),
        },
        continuous);
}

namespace
{
// The open UI document 'document'.
auto findEditedDocument(const EditWorld& world, std::uint64_t document) -> std::expected<EditedUiDocument*, Error>
{
    auto* edited = world.uiDocuments ? world.uiDocuments->find(document) : nullptr;
    if (!edited)
        return makeError(ErrorCode::MissingDocument, std::format("the UI document {:016x} is not open in the editor", document));
    return edited;
}

// The control's place among its parent's children.
auto siblingIndex(const ui::Control& control) -> std::size_t
{
    const auto& siblings = control.parent()->children();
    return static_cast<std::size_t>(std::ranges::find(siblings, &control, [](const auto& child) { return child.get(); }) - siblings.begin());
}
}

auto addControl(const EditWorld& world, UndoStack& history, std::uint64_t document, std::string_view typeName, ui::ControlId parent)
    -> std::expected<ui::ControlId, Error>
{
    const auto found = findEditedControl(world, document, parent);
    if (!found)
        return std::unexpected{ found.error() };
    const auto [edited, parentControl] = *found;
    auto edit = newControlEdit(world.types, *edited, typeName, parent, parentControl->children().size());
    if (!edit)
        return std::unexpected{ edit.error() };
    const ui::ControlId added{ edit->subtree.id };
    if (auto done = perform(world, history, std::move(*edit)); !done)
        return std::unexpected{ done.error() };
    return added;
}

auto deleteControls(const EditWorld& world, UndoStack& history, std::uint64_t document, std::span<const ui::ControlId> controls)
    -> std::expected<void, Error>
{
    const auto edited = findEditedDocument(world, document);
    if (!edited)
        return std::unexpected{ edited.error() };
    std::optional<UndoGroup> group;
    if (controls.size() > 1)
        group.emplace(history, std::format("Delete {} controls", controls.size()));
    Result result;
    for (const auto control : controls)
    {
        auto edit = deleteControlEdit(world.types, **edited, control);
        auto done = edit ? perform(world, history, std::move(*edit)) : Result{ std::unexpected{ edit.error() } };
        if (!done && result)
            result = std::move(done);
    }
    return result;
}

auto duplicateControls(const EditWorld& world, UndoStack& history, std::uint64_t document, std::span<const ui::ControlId> controls)
    -> std::expected<std::vector<ui::ControlId>, Error>
{
    const auto edited = findEditedDocument(world, document);
    if (!edited)
        return std::unexpected{ edited.error() };
    std::optional<UndoGroup> group;
    if (controls.size() > 1)
        group.emplace(history, std::format("Duplicate {} controls", controls.size()));
    // Each copy is made from the tree with the copies before it, so their names and places count past them
    std::vector<ui::ControlId> copies;
    for (const auto control : controls)
    {
        auto edit = duplicateControlEdit(world.types, **edited, control);
        if (!edit)
            return std::unexpected{ edit.error() };
        const ui::ControlId copy{ edit->subtree.id };
        if (auto done = perform(world, history, std::move(*edit)); !done)
            return std::unexpected{ done.error() };
        copies.push_back(copy);
    }
    return copies;
}

auto moveControls(const EditWorld& world, UndoStack& history, std::uint64_t document, std::span<const ui::ControlId> controls, ui::ControlId target,
    ControlDrop zone, const KeepRect& keepRect) -> std::expected<void, Error>
{
    const auto edited = findEditedDocument(world, document);
    if (!edited)
        return std::unexpected{ edited.error() };
    auto& tree = (*edited)->tree();
    const auto parentId = checkControlDrop(tree, controls, target, zone);
    if (!parentId)
        return std::unexpected{ parentId.error() };

    std::optional<UndoGroup> group;
    if (controls.size() > 1)
        group.emplace(history, std::format("Move {} controls", controls.size()));
    // Before or after the target the first one goes there, and each next one after the one before it; into the target
    // each goes last, which is after the one before it too
    std::optional<ui::ControlId> previous;
    for (const auto id : controls)
    {
        const auto* control = tree.find(id);
        const auto* parent = tree.find(*parentId);
        const auto* beside = previous ? tree.find(*previous) : zone == ControlDrop::Into ? nullptr
                                                                                         : tree.find(target);
        const bool sibling = control->parent() == parent;
        std::size_t index = parent->children().size();
        if (beside)
            index = siblingIndex(*beside) + (previous || zone == ControlDrop::After ? 1 : 0);
        if (sibling && siblingIndex(*control) < index)
            --index; // Counted without the control itself
        previous = id;
        if (sibling && siblingIndex(*control) == index)
            continue; // Already there

        auto offsets = control->offsets();
        if (!sibling && keepRect)
        {
            if (const auto kept = keepRect(*control, *parent))
                offsets = *kept;
        }
        auto edit = moveControlEdit(**edited, id, *parentId, index, offsets);
        if (!edit)
            return std::unexpected{ edit.error() };
        if (auto done = perform(world, history, std::move(*edit)); !done)
            return done;
    }
    return {};
}

auto renameEntity(const EditWorld& world, UndoStack& history, world::Entity entity, std::string name, bool continuous)
    -> std::expected<void, Error>
{
    auto& registry = world.registry;
    if (auto editable = checkEditable(registry, entity); !editable)
        return editable;
    auto oldName = registry.has<Name>(entity) ? registry.get<Name>(entity).name : std::string{};
    return perform(world, history, RenameEdit{ .entity = registry.get<StableId>(entity), .oldName = std::move(oldName), .newName = std::move(name) }, continuous);
}

auto moveEntity(const EditWorld& world, UndoStack& history, world::Entity entity, world::Entity parent, std::size_t index)
    -> std::expected<void, Error>
{
    auto& registry = world.registry;
    if (auto editable = checkEditable(registry, entity); !editable)
        return editable;
    if (parent)
    {
        if (auto editable = checkEditable(registry, parent, "parent"); !editable)
            return editable;
        if (registry.isInSubtree(parent, entity))
            return makeError(world::HierarchyError::Cycle, "cannot move the entity into its own subtree");
    }

    const auto oldParent = registry.parent(entity);
    const HierarchyPlace oldPlace{ .parent = idOf(registry, oldParent), .index = indexOf(registry, entity), .transform = registry.get<Transform>(entity) };
    HierarchyPlace newPlace{ .parent = idOf(registry, parent), .index = parent ? index : 0, .transform = oldPlace.transform };
    if (parent != oldParent) // A reorder keeps the local Transform as it is
    {
        const auto parentGlobal = parent ? world::globalFromTransforms(registry, parent) : GlobalTransform{};
        newPlace.transform = world::toLocal(parentGlobal, world::globalFromTransforms(registry, entity).matrix);
    }
    return perform(world, history, MoveEdit{ .entity = registry.get<StableId>(entity), .oldPlace = oldPlace, .newPlace = newPlace });
}

auto moveEntityBeside(const EditWorld& world, UndoStack& history, world::Entity entity, world::Entity sibling, bool after)
    -> std::expected<void, Error>
{
    auto& registry = world.registry;
    if (!registry.valid(sibling))
        return makeError(ErrorCode::MissingEntity, "the target entity is null or destroyed");
    if (sibling == entity)
        return {};
    const auto parent = registry.parent(sibling);
    auto index = indexOf(registry, sibling) + (after ? 1 : 0);
    // moveEntity counts the index without the entity itself
    if (parent && registry.valid(entity) && registry.parent(entity) == parent && indexOf(registry, entity) < index)
        --index;
    return moveEntity(world, history, entity, parent, index);
}

auto addComponent(const EditWorld& world, UndoStack& history, world::Entity entity, const reflect::TypeInfo& type)
    -> std::expected<void, Error>
{
    if (auto editable = checkEditable(world.registry, entity); !editable)
        return editable;
    if (auto allowed = checkAddable(type); !allowed)
        return allowed;
    auto values = defaultValues(type);
    if (!values)
        return std::unexpected{ values.error() };
    return perform(world, history, AddComponentEdit{ .entity = world.registry.get<StableId>(entity), .type = type.name, .values = std::move(*values) });
}

auto removeComponent(const EditWorld& world, UndoStack& history, world::Entity entity, const reflect::TypeInfo& type)
    -> std::expected<void, Error>
{
    if (auto editable = checkEditable(world.registry, entity); !editable)
        return editable;
    const auto* storage = type.attachment<world::ComponentStorage>();
    const void* object = storage ? storage->find(world.registry, entity) : nullptr;
    if (!object)
        return makeError(ErrorCode::MissingComponent, std::format("the entity has no '{}'", type.name));
    if (type.meta.required)
        return makeError(ErrorCode::RequiredComponent, std::format("'{}' is required", type.name));
    if (isInstanceLink(type)) // Its members would stay marked, so no save would hold them
        return makeError(ErrorCode::InstanceLink, std::format("'{}' links the entity to its instance; unpack or delete it instead", type.name));
    return perform(world, history, AddComponentEdit{ .entity = world.registry.get<StableId>(entity), .type = type.name, .values = fieldValues(type, object), .remove = true });
}

auto attachScript(const EditWorld& world, UndoStack& history, world::Entity entity, const reflect::TypeInfo& type)
    -> std::expected<void, Error>
{
    auto& registry = world.registry;
    if (auto editable = checkEditable(registry, entity); !editable)
        return editable;
    if (type.category != reflect::TypeCategory::Script)
        return makeError(ErrorCode::WrongCategory, std::format("'{}' is not a script", type.name));
    auto values = defaultValues(type);
    if (!values)
        return std::unexpected{ values.error() };
    const auto needed = world.types.neededComponents(type);
    if (!needed)
        return makeError(needed.error(), std::format("cannot attach '{}'", type.name));

    // The components come first, so the script finds them
    const auto id = registry.get<StableId>(entity);
    std::vector<Edit> edits;
    for (const auto* component : *needed)
    {
        if (findObject(world, entity, *component, std::nullopt))
            continue;
        if (auto allowed = checkAddable(*component); !allowed)
            return allowed;
        // A second one would be dropped when the scene loads
        const auto* storage = component->attachment<world::ComponentStorage>();
        if (storage->singleton && storage->first(registry))
            return makeError(ErrorCode::DuplicateComponent, std::format("'{}' needs '{}', which another entity has and a world holds only one of", type.name, component->name));
        auto componentValues = defaultValues(*component);
        if (!componentValues)
            return std::unexpected{ componentValues.error() };
        edits.push_back(AddComponentEdit{ .entity = id, .type = component->name, .values = std::move(*componentValues) });
    }
    const auto index = registry.has<scripting::Scripts>(entity) ? registry.get<scripting::Scripts>(entity).entries.size() : 0;
    edits.push_back(AttachScriptEdit{ .entity = id, .type = type.name, .index = index, .values = std::move(*values) });

    if (auto failures = applyEdits(world, edits, EditSide::New); !failures.empty())
        return std::unexpected{ std::move(failures.front().error) };
    std::optional<UndoGroup> group;
    if (edits.size() > 1)
        group.emplace(history, editTitle(edits.back(), registry));
    for (auto& edit : edits)
        history.record(std::move(edit));
    return {};
}

auto detachScript(const EditWorld& world, UndoStack& history, world::Entity entity, std::size_t index)
    -> std::expected<void, Error>
{
    auto& registry = world.registry;
    if (auto editable = checkEditable(registry, entity); !editable)
        return editable;
    if (!registry.has<scripting::Scripts>(entity) || index >= registry.get<scripting::Scripts>(entity).entries.size())
        return makeError(ErrorCode::MissingComponent, std::format("the entity has no script number {}", index));
    const auto& entry = registry.get<scripting::Scripts>(entity).entries[index];
    const auto* type = world.types.find(entry.name);
    if (!type || !entry.object)
        return makeError(ErrorCode::UnknownType, std::format("the script '{}' is not registered", entry.name));
    return perform(world, history, AttachScriptEdit{ .entity = registry.get<StableId>(entity), .type = type->name, .index = index, .values = fieldValues(*type, entry.object), .detach = true });
}

auto resetFields(const EditWorld& world, UndoStack& history, world::Entity entity, const reflect::TypeInfo& type, std::optional<std::size_t> scriptIndex)
    -> std::expected<void, Error>
{
    auto defaults = defaultValues(type);
    if (!defaults)
        return std::unexpected{ defaults.error() };
    // As Paste does: a read-only field (a SceneInstance's scene) is not the editor's to write
    std::erase_if(*defaults, [&type](const FieldValue& value) {
        const auto* field = type.findField(value.field);
        return field && field->meta.readOnly;
    });
    return changeFields(world, history, entity, type, scriptIndex, std::move(*defaults));
}

auto pasteFields(const EditWorld& world, UndoStack& history, world::Entity entity, const reflect::TypeInfo& type, std::optional<std::size_t> scriptIndex, std::string_view text)
    -> std::expected<void, Error>
{
    auto pasted = componentFromText(type, text);
    if (!pasted)
        return std::unexpected{ pasted.error() };
    return changeFields(world, history, entity, type, scriptIndex, std::move(*pasted));
}

auto editMaterial(const EditWorld& world, UndoStack& history, std::uint64_t material, std::string_view parameter,
    std::optional<reflect::Node> value, bool continuous) -> std::expected<void, Error>
{
    const auto* document = world.materials ? world.materials->find(material) : nullptr;
    if (!document)
        return makeError(ErrorCode::MissingMaterial, std::format("the material {:016x} is not open in the editor", material));
    const auto* current = document->parameter(parameter);
    return perform(world, history,
        MaterialEdit{
            .material = material,
            .templateId = document->file().templateId,
            .file = std::string{ document->fileName() },
            .parameter = std::string{ parameter },
            .oldValue = current ? std::optional{ *current } : std::nullopt,
            .newValue = std::move(value),
        },
        continuous);
}

auto changeImportSetting(const EditWorld& world, UndoStack& history, std::uint64_t file, std::string_view part, ImportSetting setting,
    std::optional<bool> value) -> std::expected<void, Error>
{
    const auto* document = world.importSettings ? world.importSettings->find(file) : nullptr;
    if (!document)
        return makeError(ErrorCode::MissingSettings, std::format("the import settings of {:016x} are not open in the editor", file));
    if (document->removed())
        return makeError(ErrorCode::MissingSettings, std::format("'{}' is gone", document->fileName()));
    if (!document->editable())
        return makeError(ErrorCode::NotEditable, std::format("the import settings of '{}' are read-only: {}", document->fileName(), document->readOnlyReason()));
    return perform(world, history,
        ImportSettingsEdit{
            .asset = file,
            .file = std::string{ document->fileName() },
            .part = std::string{ part },
            .setting = setting,
            .oldValue = document->value(part, setting),
            .newValue = value,
        });
}

auto editMaterialModes(const EditWorld& world, UndoStack& history, std::uint64_t material, assets::AlphaMode alphaMode,
    rhi::CullMode cullMode) -> std::expected<void, Error>
{
    const auto* document = world.materials ? world.materials->find(material) : nullptr;
    if (!document)
        return makeError(ErrorCode::MissingMaterial, std::format("the material {:016x} is not open in the editor", material));
    return perform(world, history,
        MaterialModeEdit{
            .material = material,
            .templateId = document->file().templateId,
            .file = std::string{ document->fileName() },
            .oldAlphaMode = document->file().alphaMode,
            .newAlphaMode = alphaMode,
            .oldCullMode = document->file().cullMode,
            .newCullMode = cullMode,
        },
        false);
}

namespace
{
// The open, editable skeleton 'skeleton' a socket edit changes.
auto editableSkeleton(const EditWorld& world, std::uint64_t skeleton) -> std::expected<const SkeletonDocument*, Error>
{
    const auto* document = world.skeletons ? world.skeletons->find(skeleton) : nullptr;
    if (!document)
        return makeError(ErrorCode::MissingSkeleton, std::format("the skeleton {:016x} is not open in the editor", skeleton));
    if (document->removed())
        return makeError(ErrorCode::MissingSkeleton, std::format("'{}' no longer has the skeleton {}", document->fileName(), document->key()));
    if (!document->editable())
        return makeError(ErrorCode::NotEditable, std::format("the sockets of '{}' are read-only: {}", document->fileName(), document->readOnlyReason()));
    return document;
}

// The index of the socket 'socket' in 'document'.
auto socketIndex(const SkeletonDocument& document, std::string_view socket) -> std::expected<std::size_t, Error>
{
    const auto& sockets = document.sockets();
    const auto found = std::ranges::find(sockets, socket, &assets::Socket::name);
    if (found == sockets.end())
        return makeError(ErrorCode::MissingSocket, std::format("{} of '{}' has no socket called '{}'", document.key(), document.fileName(), socket));
    return static_cast<std::size_t>(found - sockets.begin());
}

// Changes the socket 'socket' of the skeleton 'skeleton' with 'change' (given the socket, by reference) as one SocketEdit.
auto changeSocket(const EditWorld& world, UndoStack& history, std::uint64_t skeleton, std::string_view socket, SocketChange kind,
    const std::function<std::expected<void, Error>(std::vector<assets::Socket>& sockets, std::size_t index)>& change, bool continuous)
    -> std::expected<void, Error>
{
    const auto document = editableSkeleton(world, skeleton);
    if (!document)
        return std::unexpected{ document.error() };
    const auto index = socketIndex(**document, socket);
    if (!index)
        return std::unexpected{ index.error() };
    auto sockets = (*document)->sockets();
    if (auto changed = change(sockets, *index); !changed)
        return changed;
    return perform(world, history,
        SocketEdit{
            .skeleton = skeleton,
            .file = std::string{ (*document)->fileName() },
            .change = kind,
            .socket = std::string{ socket },
            .oldSockets = (*document)->sockets(),
            .newSockets = std::move(sockets),
        },
        continuous);
}
}

auto addSocket(const EditWorld& world, UndoStack& history, std::uint64_t skeleton, std::string_view joint) -> std::expected<std::string, Error>
{
    const auto document = editableSkeleton(world, skeleton);
    if (!document)
        return std::unexpected{ document.error() };
    auto sockets = (*document)->sockets();
    auto name = newSocketName(sockets);
    sockets.push_back({ .name = name, .joint = std::string{ joint } });
    auto added = perform(world, history,
        SocketEdit{
            .skeleton = skeleton,
            .file = std::string{ (*document)->fileName() },
            .change = SocketChange::Add,
            .socket = name,
            .oldSockets = (*document)->sockets(),
            .newSockets = std::move(sockets),
        });
    if (!added)
        return std::unexpected{ added.error() };
    return name;
}

auto removeSocket(const EditWorld& world, UndoStack& history, std::uint64_t skeleton, std::string_view socket) -> std::expected<void, Error>
{
    return changeSocket(
        world, history, skeleton, socket, SocketChange::Remove,
        [](std::vector<assets::Socket>& sockets, std::size_t index) -> std::expected<void, Error> {
            sockets.erase(sockets.begin() + static_cast<std::ptrdiff_t>(index));
            return {};
        },
        false);
}

auto renameSocket(const EditWorld& world, UndoStack& history, std::uint64_t skeleton, std::string_view socket, std::string_view newName)
    -> std::expected<void, Error>
{
    return changeSocket(
        world, history, skeleton, socket, SocketChange::Rename,
        [newName](std::vector<assets::Socket>& sockets, std::size_t index) -> std::expected<void, Error> {
            if (auto checked = checkSocketName(sockets, newName, index); !checked)
                return checked;
            sockets[index].name = std::string{ newName };
            return {};
        },
        false);
}

auto setSocketJoint(const EditWorld& world, UndoStack& history, std::uint64_t skeleton, std::string_view socket, std::string_view joint)
    -> std::expected<void, Error>
{
    return changeSocket(
        world, history, skeleton, socket, SocketChange::Joint,
        [joint](std::vector<assets::Socket>& sockets, std::size_t index) -> std::expected<void, Error> {
            sockets[index].joint = std::string{ joint };
            return {};
        },
        false);
}

auto setSocketOffset(const EditWorld& world, UndoStack& history, std::uint64_t skeleton, std::string_view socket, const math::Float3& translation,
    const math::Quat& rotation, const math::Float3& scale, bool continuous) -> std::expected<void, Error>
{
    return changeSocket(
        world, history, skeleton, socket, SocketChange::Offset,
        [&](std::vector<assets::Socket>& sockets, std::size_t index) -> std::expected<void, Error> {
            sockets[index].translation = translation;
            sockets[index].rotation = rotation;
            sockets[index].scale = scale;
            return {};
        },
        continuous);
}

auto editField(const EditWorld& world, UndoStack& history, world::Entity entity, const reflect::TypeInfo& type, std::optional<std::size_t> scriptIndex, std::string_view field, const reflect::Value& value, bool continuous)
    -> std::expected<void, Error>
{
    const auto target = overrideTarget(world.registry, entity);
    if (!target)
        return std::unexpected{ target.error() };
    if (*target && scriptIndex)
        return makeError(ErrorCode::NotEditable, "the scripts of a scene instance's entity cannot be overridden");
    const void* object = findObject(world, entity, type, scriptIndex);
    if (!object)
        return makeError(ErrorCode::MissingComponent, std::format("the entity has no '{}'", type.name));
    const auto* info = type.findField(field);
    if (!info)
        return makeError(ErrorCode::UnknownField, std::format("'{}' has no field '{}'", type.name, field));
    if (*target && (info->meta.readOnly || isInstanceLink(type)))
        return makeError(ErrorCode::NotEditable, std::format("{}.{} of a scene instance's entity cannot be overridden", type.name, info->name));
    if (controlsFields(type, *info))
        return changeFields(world, history, entity, type, scriptIndex, FieldValues{ { .field = info->name, .value = value } });
    if (*target)
    {
        const FieldValues oldValues{ { .field = info->name, .value = info->getter(object) } };
        const FieldValues newValues{ { .field = info->name, .value = value } };
        return perform(world, history, overrideEdit(world.registry, entity, **target, type, oldValues, newValues), continuous);
    }
    return perform(world, history,
        FieldEdit{ .entity = world.registry.get<StableId>(entity), .type = type.name, .field = info->name, .scriptIndex = scriptIndex, .oldValue = info->getter(object), .newValue = value },
        continuous);
}

namespace
{
// Runs 'apply' on each of 'entities' as one undo entry titled 'title' (continuous for a drag); one entity records its
// own entry. An entity it fails for is skipped; the first failure is returned.
template<class Apply>
auto applyToEach(UndoStack& history, std::span<const world::Entity> entities, std::string title, bool continuous, Apply&& apply) -> Result
{
    if (entities.size() == 1)
        return apply(entities.front());
    const UndoGroup group{ history, std::move(title), continuous };
    Result result;
    for (const auto entity : entities)
    {
        if (auto done = apply(entity); !done && result)
            result = std::move(done);
    }
    return result;
}
}

auto editField(const EditWorld& world, UndoStack& history, std::span<const world::Entity> entities, const reflect::TypeInfo& type,
    std::optional<std::size_t> scriptIndex, std::string_view field, const reflect::Value& value, VectorElements elements, bool continuous)
    -> std::expected<void, Error>
{
    // One entity is given 'value' as it is
    if (entities.size() == 1)
        return editField(world, history, entities.front(), type, scriptIndex, field, value, continuous);
    // A vector's elements the edit leaves alone keep each entity's value. A color is picked as a whole (its mixed state
    // shows no channels), so it is written whole
    const auto* info = type.findField(field);
    const bool whole = !info || info->meta.widget == reflect::FieldWidget::Color;
    const VectorElements changed = whole ? VectorElements::All : elements;
    return applyToEach(history, entities, std::format("Edit {}.{} on {} entities", type.name, field, entities.size()), continuous,
        [&](world::Entity entity) {
            const void* object = info ? findObject(world, entity, type, scriptIndex) : nullptr;
            const auto entityValue = object ? replaceElements(info->getter(object), value, changed) : value;
            return editField(world, history, entity, type, scriptIndex, field, entityValue, continuous);
        });
}

auto resetFields(const EditWorld& world, UndoStack& history, std::span<const world::Entity> entities, const reflect::TypeInfo& type,
    std::optional<std::size_t> scriptIndex) -> std::expected<void, Error>
{
    return applyToEach(history, entities, std::format("Reset {} on {} entities", type.name, entities.size()), false,
        [&](world::Entity entity) { return resetFields(world, history, entity, type, scriptIndex); });
}

auto pasteFields(const EditWorld& world, UndoStack& history, std::span<const world::Entity> entities, const reflect::TypeInfo& type,
    std::optional<std::size_t> scriptIndex, std::string_view text) -> std::expected<void, Error>
{
    if (auto pasted = componentFromText(type, text); !pasted)
        return std::unexpected{ pasted.error() };
    return applyToEach(history, entities, std::format("Paste {} on {} entities", type.name, entities.size()), false,
        [&](world::Entity entity) { return pasteFields(world, history, entity, type, scriptIndex, text); });
}

auto addComponent(const EditWorld& world, UndoStack& history, std::span<const world::Entity> entities, const reflect::TypeInfo& type)
    -> std::expected<void, Error>
{
    const auto* storage = type.attachment<world::ComponentStorage>();
    if (type.category != reflect::TypeCategory::Component || !storage)
        return makeError(ErrorCode::WrongCategory, std::format("'{}' is not a component with storage", type.name));
    std::vector<world::Entity> lacking;
    for (const auto entity : entities)
    {
        if (!world.registry.valid(entity) || !storage->find(world.registry, entity))
            lacking.push_back(entity);
    }
    return applyToEach(history, lacking, std::format("Add {} to {} entities", type.name, lacking.size()), false,
        [&](world::Entity entity) { return addComponent(world, history, entity, type); });
}

auto removeComponent(const EditWorld& world, UndoStack& history, std::span<const world::Entity> entities, const reflect::TypeInfo& type)
    -> std::expected<void, Error>
{
    return applyToEach(history, entities, std::format("Remove {} from {} entities", type.name, entities.size()), false,
        [&](world::Entity entity) { return removeComponent(world, history, entity, type); });
}

auto destroyEntities(const EditWorld& world, UndoStack& history, std::span<const world::Entity> roots) -> std::expected<void, Error>
{
    return applyToEach(history, roots, std::format("Delete {} entities", roots.size()), false,
        [&](world::Entity root) { return destroyEntity(world, history, root); });
}

auto entityAccess(world::Registry& registry, world::Entity entity) -> EntityAccess
{
    const auto target = overrideTarget(registry, entity);
    if (!target)
        return EntityAccess::Locked;
    return *target ? EntityAccess::Overridable : EntityAccess::Plain;
}

auto commonAccess(world::Registry& registry, std::span<const world::Entity> entities) -> EntityAccess
{
    auto access = EntityAccess::Plain;
    for (const auto entity : entities)
        access = std::max(access, entityAccess(registry, entity)); // Ordered from the most to the least the editor may do
    return access;
}

auto overriddenFields(world::Registry& registry, world::Entity entity, std::string_view type) -> std::vector<std::string>
{
    std::vector<std::string> fields;
    const auto target = overrideTarget(registry, entity);
    if (!target || !*target)
        return fields;
    for (const auto& entry : registry.get<serialize::SceneInstance>((*target)->holder).overrides)
    {
        if (entry.entity == (*target)->localId && entry.component == type)
            fields.push_back(entry.field);
    }
    return fields;
}

auto isInstanceLink(const reflect::TypeInfo& type) -> bool
{
    return type.type == typeid(serialize::SceneInstance);
}

auto canUnpack(world::Registry& registry, world::Entity entity) -> bool
{
    return registry.valid(entity) && registry.has<serialize::SceneInstance>(entity) && !registry.has<serialize::InstanceMember>(entity) &&
           !registry.has<serialize::PendingInstance>(entity);
}

auto revertOverrides(const EditWorld& world, UndoStack& history, world::Entity entity, const reflect::TypeInfo& type) -> std::expected<void, Error>
{
    auto& registry = world.registry;
    const auto target = overrideTarget(registry, entity);
    if (!target)
        return std::unexpected{ target.error() };
    if (!*target)
        return makeError(ErrorCode::NotEditable, "the entity is not part of a scene instance");
    const void* object = findObject(world, entity, type, std::nullopt);
    if (!object)
        return makeError(ErrorCode::MissingComponent, std::format("the entity has no '{}'", type.name));
    const auto fields = overriddenFields(registry, entity, type.name);
    if (fields.empty())
        return {};
    const auto& scene = registry.get<serialize::SceneInstance>((*target)->holder).scene;
    if (!scene)
        return makeError(ErrorCode::MissingComponent, std::format("the scene {:016x} of the instance is not loaded", scene.id().value));

    OverrideEdit edit{ .holder = registry.get<StableId>((*target)->holder), .localId = (*target)->localId, .entity = registry.get<StableId>(entity), .type = type.name, .oldOverridden = fields };
    for (const auto& name : fields)
    {
        const auto* field = type.findField(name);
        if (!field)
            return makeError(ErrorCode::UnknownField, std::format("'{}' has no field '{}'", type.name, name));
        auto value = serialize::sceneValue(*scene, edit.holder.value, (*target)->localId, type, *field, world.prepare);
        if (!value)
            return makeError(value.error(), std::format("cannot read the scene's {}.{}", type.name, name));
        edit.oldValues.push_back({ .field = field->name, .value = field->getter(object) });
        edit.newValues.push_back({ .field = field->name, .value = std::move(*value) });
    }
    return perform(world, history, std::move(edit));
}

auto unpackInstance(const EditWorld& world, UndoStack& history, world::Entity holder) -> std::expected<void, Error>
{
    auto& registry = world.registry;
    if (!registry.valid(holder))
        return makeError(ErrorCode::NotEditable, "the entity is null or destroyed");
    if (!registry.has<serialize::SceneInstance>(holder))
        return makeError(ErrorCode::MissingComponent, "the entity holds no scene instance");
    if (registry.has<serialize::InstanceMember>(holder))
        return makeError(ErrorCode::NotEditable, "the instance is part of another scene instance; unpack that one first");
    if (registry.has<serialize::PendingInstance>(holder))
        return makeError(ErrorCode::NotEditable, "the instance's scene is still loading; it has no entities to unpack yet");

    const auto holderId = registry.get<StableId>(holder);
    UnpackEdit edit{ .holder = holderId, .instance = registry.get<serialize::SceneInstance>(holder) };
    for (const auto handle : registry.view<serialize::InstanceMember>())
    {
        const world::Entity member{ handle };
        const auto& link = registry.get<serialize::InstanceMember>(member);
        if (link.holder == holderId.value)
            edit.members.push_back({ .entity = registry.get<StableId>(member), .member = link });
    }
    std::ranges::sort(edit.members, {}, [](const UnpackedMember& member) { return member.entity.value; });
    return perform(world, history, std::move(edit));
}

auto unpackInstances(const EditWorld& world, UndoStack& history, std::span<const world::Entity> holders) -> std::expected<void, Error>
{
    return applyToEach(history, holders, std::format("Unpack {} instances", holders.size()), false,
        [&](world::Entity holder) { return unpackInstance(world, history, holder); });
}

auto draggedTransform(DragKind kind, const Transform& start, const GlobalTransform& parentGlobal, const math::Float4x4& world) -> Transform
{
    // The decomposition gives a mirrored axis back as a negative x scale and another rotation, which would not go with the
    // part kept from the start: it gets the matrix without the start's mirrors, which the gizmo never changes
    const math::Float3 mirror{ std::copysign(1.0f, start.scale.x), std::copysign(1.0f, start.scale.y), std::copysign(1.0f, start.scale.z) };
    Transform dragged = world::toLocal(parentGlobal, world * Transform{ .scale = mirror }.matrix());
    dragged.scale *= mirror;
    if (kind != DragKind::Rotate)
        dragged.rotation = start.rotation;
    if (kind != DragKind::Scale)
        dragged.scale = start.scale;
    return dragged;
}

TransformDrag::TransformDrag(const EditWorld& world, std::span<const world::Entity> entities, std::string verb) :
    m_verb{ std::move(verb) }
{
    for (const auto entity : entities)
    {
        if (world.registry.valid(entity) && world.registry.has<Transform>(entity) && entityAccess(world.registry, entity) != EntityAccess::Locked)
            m_starts.push_back({ .entity = world.registry.get<StableId>(entity), .transform = world.registry.get<Transform>(entity) });
    }
}

auto TransformDrag::start(StableId entity) const -> std::optional<Transform>
{
    const auto found = std::ranges::find(m_starts, entity, &Start::entity);
    return found != m_starts.end() ? std::optional{ found->transform } : std::nullopt;
}

auto TransformDrag::update(const EditWorld& world, world::Entity entity, const Transform& transform) -> std::expected<void, Error>
{
    auto& registry = world.registry;
    if (!registry.valid(entity) || !registry.has<Transform>(entity))
        return makeError(ErrorCode::MissingComponent, "the entity is gone or has no Transform");
    if (!std::ranges::contains(m_starts, registry.get<StableId>(entity), &Start::entity))
        return makeError(ErrorCode::MissingEntity, "the entity is not part of the drag");
    const auto* type = world.types.find<Transform>();
    if (!type)
        return makeError(ErrorCode::UnknownType, "Transform is not registered");
    if (auto written = writeComponent(*type, registry, entity, &registry.get<Transform>(entity), fieldValues(*type, &transform), world.prepare); !written)
        return makeError(written.error(), "cannot write the Transform");
    return {};
}

void TransformDrag::end(const EditWorld& world, UndoStack& history) const
{
    const auto* type = world.types.find<Transform>();
    if (!type)
        return;
    std::optional<UndoGroup> group;
    if (m_starts.size() > 1)
        group.emplace(history, std::format("{} {} entities", m_verb, m_starts.size()));
    for (const auto& start : m_starts)
    {
        const auto entity = world.registry.find(start.entity);
        if (!entity || !world.registry.has<Transform>(entity))
            continue;
        const auto target = overrideTarget(world.registry, entity);
        if (!target)
            continue;
        const auto oldValues = fieldValues(*type, &start.transform);
        if (*target)
        {
            // Written by the drag already: applying it records the overrides
            const auto newValues = fieldValues(*type, &world.registry.get<Transform>(entity));
            FieldValues changed;
            for (const auto& value : newValues)
            {
                const auto old = std::ranges::find(oldValues, value.field, &FieldValue::field);
                if (old != oldValues.end() && !sameValue(old->value, value.value))
                    changed.push_back(value);
            }
            if (changed.empty())
                continue;
            auto edit = overrideEdit(world.registry, entity, **target, *type, oldValues, changed);
            if (auto applied = applyEdit(world, edit, EditSide::New); !applied)
                continue;
            history.record(std::move(edit));
            continue;
        }
        history.record(ComponentEdit{ .entity = start.entity, .type = type->name, .oldValues = oldValues, .newValues = fieldValues(*type, &world.registry.get<Transform>(entity)) });
    }
}
}
