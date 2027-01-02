module aegis.editor.core;
import std;
import aegis.assets.data;
import aegis.core;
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

auto findEntity(world::Registry& registry, StableId id) -> std::expected<world::Entity, Error>
{
    const auto entity = registry.find(id);
    if (!entity)
        return makeError(ErrorCode::MissingEntity, std::format("the entity {:016x} is gone", id.value));
    return entity;
}

auto findType(const reflect::TypeRegistry& types, std::string_view name) -> std::expected<const reflect::TypeInfo*, Error>
{
    const auto* type = types.find(name);
    if (!type)
        return makeError(ErrorCode::UnknownType, std::format("no type '{}' is registered", name));
    return type;
}

// The entity's script number 'index' as its registered type, or null if it has no such script of type 'type'.
auto findScript(world::Registry& registry, world::Entity entity, const reflect::TypeInfo& type, std::size_t index) -> void*
{
    if (!registry.has<scripting::Scripts>(entity))
        return nullptr;
    const auto& entries = registry.get<scripting::Scripts>(entity).entries;
    return index < entries.size() && entries[index].name == type.name ? entries[index].object : nullptr;
}

auto writeValues(const reflect::TypeInfo& type, void* object, const FieldValues& values) -> Result
{
    for (const auto& [name, value] : values)
    {
        const auto* field = type.findField(name);
        if (!field)
            return makeError(ErrorCode::UnknownField, std::format("'{}' has no field '{}'", type.name, name));
        if (auto written = field->setter(object, value); !written)
            return makeError(written.error(), std::format("cannot write {}.{}", type.name, name));
    }
    return {};
}

auto applyField(const EditWorld& world, const FieldEdit& edit, EditSide side) -> Result
{
    const auto type = findType(world.types, edit.type);
    if (!type)
        return std::unexpected{ type.error() };
    const auto* field = (*type)->findField(edit.field);
    if (!field)
        return makeError(ErrorCode::UnknownField, std::format("'{}' has no field '{}'", edit.type, edit.field));
    const auto entity = findEntity(world.registry, edit.entity);
    if (!entity)
        return std::unexpected{ entity.error() };

    void* object = nullptr;
    if (edit.scriptIndex)
        object = findScript(world.registry, *entity, **type, *edit.scriptIndex);
    else if (const auto* storage = (*type)->attachment<world::ComponentStorage>())
        object = storage->find(world.registry, *entity);
    if (!object)
        return makeError(ErrorCode::MissingComponent, std::format("the entity no longer has '{}'", edit.type));

    if (auto written = setField(**type, *field, world.registry, *entity, object, side == EditSide::Old ? edit.oldValue : edit.newValue, world.prepare); !written)
        return makeError(written.error(), std::format("cannot write {}.{}", edit.type, edit.field));
    return {};
}

auto applyComponent(const EditWorld& world, const ComponentEdit& edit, EditSide side) -> Result
{
    const auto type = findType(world.types, edit.type);
    if (!type)
        return std::unexpected{ type.error() };
    const auto entity = findEntity(world.registry, edit.entity);
    if (!entity)
        return std::unexpected{ entity.error() };
    const auto* storage = (*type)->attachment<world::ComponentStorage>();
    void* object = nullptr;
    if (edit.scriptIndex)
        object = findScript(world.registry, *entity, **type, *edit.scriptIndex);
    else if (storage)
        object = storage->find(world.registry, *entity);
    if (!object)
        return makeError(ErrorCode::MissingComponent, std::format("the entity no longer has '{}'", edit.type));

    if (auto written = writeComponent(**type, world.registry, *entity, object, side == EditSide::Old ? edit.oldValues : edit.newValues, world.prepare); !written)
        return makeError(written.error(), std::format("cannot write '{}'", edit.type));
    return {};
}

auto applyAddComponent(const EditWorld& world, const AddComponentEdit& edit, EditSide side) -> Result
{
    const auto type = findType(world.types, edit.type);
    if (!type)
        return std::unexpected{ type.error() };
    const auto entity = findEntity(world.registry, edit.entity);
    if (!entity)
        return std::unexpected{ entity.error() };
    const auto* storage = (*type)->attachment<world::ComponentStorage>();
    if (!storage)
        return makeError(ErrorCode::WrongCategory, std::format("'{}' is not a component with storage", edit.type));

    if ((side == EditSide::New) == edit.remove)
    {
        if (!storage->remove(world.registry, *entity))
            return makeError(ErrorCode::MissingComponent, std::format("the entity has no '{}' to remove", edit.type));
        return {};
    }

    if (storage->find(world.registry, *entity))
        return makeError(ErrorCode::DuplicateComponent, std::format("the entity already has '{}'", edit.type));
    // Built complete before it is added: observers of its construction see the final value
    auto instance = (*type)->create();
    if (!instance)
        return makeError(instance.error(), std::format("cannot create a '{}'", edit.type));
    if (auto written = writeValues(**type, instance->get(), edit.values); !written)
        return written;
    if (world.prepare)
        world.prepare(**type, instance->get());
    storage->add(world.registry, *entity, instance->get());
    return {};
}

auto applyAttachScript(const EditWorld& world, const AttachScriptEdit& edit, EditSide side) -> Result
{
    const auto type = findType(world.types, edit.type);
    if (!type)
        return std::unexpected{ type.error() };
    const auto entity = findEntity(world.registry, edit.entity);
    if (!entity)
        return std::unexpected{ entity.error() };

    if ((side == EditSide::New) == edit.detach)
    {
        if (!findScript(world.registry, *entity, **type, edit.index))
            return makeError(ErrorCode::MissingComponent, std::format("the entity has no '{}' at {} to detach", edit.type, edit.index));
        auto& entries = world.registry.get<scripting::Scripts>(*entity).entries;
        entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(edit.index));
        return {};
    }

    if (auto attached = scripting::attachScript(world.registry, world.types, *entity, edit.type); !attached)
        return makeError(attached.error(), std::format("cannot attach '{}'", edit.type));
    // Attached last; moved back to its place
    auto& entries = world.registry.get<scripting::Scripts>(*entity).entries;
    const auto index = std::min(edit.index, entries.size() - 1);
    std::ranges::rotate(entries.begin() + static_cast<std::ptrdiff_t>(index), entries.end() - 1, entries.end());
    void* object = entries[index].object;
    if (auto written = writeValues(**type, object, edit.values); !written)
    {
        entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(index));
        return written;
    }
    if (world.prepare)
        world.prepare(**type, object);
    return {};
}

auto applyRename(const EditWorld& world, const RenameEdit& edit, EditSide side) -> Result
{
    const auto entity = findEntity(world.registry, edit.entity);
    if (!entity)
        return std::unexpected{ entity.error() };
    world.registry.getOrAdd<Name>(*entity).name = side == EditSide::Old ? edit.oldName : edit.newName;
    world.registry.invalidateHierarchy(); // Written in place: entt sends no signal
    return {};
}

auto applyMove(const EditWorld& world, const MoveEdit& edit, EditSide side) -> Result
{
    const auto* transformType = world.types.find<Transform>();
    if (!transformType)
        return makeError(ErrorCode::UnknownType, "Transform is not registered");
    const auto entity = findEntity(world.registry, edit.entity);
    if (!entity)
        return std::unexpected{ entity.error() };
    const auto& place = side == EditSide::Old ? edit.oldPlace : edit.newPlace;

    auto& registry = world.registry;
    std::expected<void, world::HierarchyError> moved;
    if (place.parent)
    {
        const auto parent = findEntity(registry, *place.parent);
        if (!parent)
            return std::unexpected{ parent.error() };
        moved = registry.insertChild(*parent, *entity, place.index);
    }
    else
    {
        moved = registry.removeParent(*entity);
    }
    if (!moved)
        return makeError(moved.error(), "cannot move the entity");

    if (auto written = writeComponent(*transformType, registry, *entity, &registry.get<Transform>(*entity), fieldValues(*transformType, &place.transform), world.prepare); !written)
        return makeError(written.error(), "cannot write the Transform");
    return {};
}

auto applySubtree(const EditWorld& world, const SubtreeEdit& edit, EditSide side) -> Result
{
    if ((side == EditSide::New) == edit.destroy)
    {
        const auto root = findEntity(world.registry, edit.root);
        if (!root)
            return std::unexpected{ root.error() };
        world.registry.destroy(*root);
        return {};
    }

    world::Entity parent;
    if (edit.parent)
    {
        const auto found = findEntity(world.registry, *edit.parent);
        if (!found)
            return std::unexpected{ found.error() };
        parent = *found;
    }
    if (auto created = serialize::instantiate(world.registry, world.types, edit.subtree, parent, edit.index, serialize::EntityIds::Keep, world.prepare); !created)
        return makeError(created.error(), "cannot restore the entities");
    return {};
}

auto applyOverride(const EditWorld& world, const OverrideEdit& edit, EditSide side) -> Result
{
    const auto type = findType(world.types, edit.type);
    if (!type)
        return std::unexpected{ type.error() };
    const auto entity = findEntity(world.registry, edit.entity);
    if (!entity)
        return std::unexpected{ entity.error() };
    const auto holder = findEntity(world.registry, edit.holder);
    if (!holder)
        return std::unexpected{ holder.error() };
    if (!world.registry.has<serialize::SceneInstance>(*holder))
        return makeError(ErrorCode::MissingComponent, "the holder no longer holds a scene instance");
    const auto* storage = (*type)->attachment<world::ComponentStorage>();
    void* object = storage ? storage->find(world.registry, *entity) : nullptr;
    if (!object)
        return makeError(ErrorCode::MissingComponent, std::format("the entity no longer has '{}'", edit.type));

    const auto& values = side == EditSide::Old ? edit.oldValues : edit.newValues;
    const auto& overridden = side == EditSide::Old ? edit.oldOverridden : edit.newOverridden;
    if (auto written = writeComponent(**type, world.registry, *entity, object, values, world.prepare); !written)
        return makeError(written.error(), std::format("cannot write '{}'", edit.type));
    auto& instance = world.registry.get<serialize::SceneInstance>(*holder);
    for (const auto& [field, value] : values)
    {
        if (std::ranges::contains(overridden, field))
            instance.setOverride({ .entity = edit.localId, .component = (*type)->name, .field = field, .value = value });
        else
            instance.removeOverride(edit.localId, (*type)->name, field);
    }
    return {};
}

auto applyUnpack(const EditWorld& world, const UnpackEdit& edit, EditSide side) -> Result
{
    auto& registry = world.registry;
    const auto holder = findEntity(registry, edit.holder);
    if (!holder)
        return std::unexpected{ holder.error() };
    const bool unpack = side == EditSide::New;
    if (registry.has<serialize::SceneInstance>(*holder) != unpack)
    {
        return makeError(unpack ? ErrorCode::MissingComponent : ErrorCode::DuplicateComponent,
            unpack ? "the entity no longer holds a scene instance" : "the entity holds a scene instance again");
    }
    std::vector<world::Entity> members;
    for (const auto& member : edit.members)
    {
        const auto entity = findEntity(registry, member.entity);
        if (!entity)
            return std::unexpected{ entity.error() };
        members.push_back(*entity);
    }

    for (std::size_t i = 0; i < members.size(); ++i)
    {
        if (unpack && registry.has<serialize::InstanceMember>(members[i]))
            registry.remove<serialize::InstanceMember>(members[i]);
        else if (!unpack && !registry.has<serialize::InstanceMember>(members[i]))
            registry.add<serialize::InstanceMember>(members[i], edit.members[i].member);
    }
    if (unpack)
        registry.remove<serialize::SceneInstance>(*holder);
    else
        registry.add<serialize::SceneInstance>(*holder, edit.instance);
    registry.invalidateHierarchy(); // The rows show which entities belong to an instance
    return {};
}

auto rootName(const SubtreeEdit& edit) -> std::string_view
{
    const auto root = std::ranges::find(edit.subtree.entities, edit.root.value, &serialize::SceneEntity::id);
    return root != edit.subtree.entities.end() ? std::string_view{ root->name } : std::string_view{ "Entity" };
}

// The gizmo mode's name for an edit of one Transform field; empty for any other field.
auto transformVerb(std::string_view type, std::string_view field) -> std::string_view
{
    if (type != "Transform")
        return {};
    if (field == "location")
        return "Move";
    if (field == "rotation")
        return "Rotate";
    if (field == "scale")
        return "Scale";
    return {};
}

// The one field whose value differs between the two sides, or empty when none or several do.
auto onlyChangedField(const FieldValues& oldValues, const FieldValues& newValues) -> std::string_view
{
    std::string_view changed;
    for (const auto& value : newValues)
    {
        const auto old = std::ranges::find(oldValues, value.field, &FieldValue::field);
        if (old != oldValues.end() && sameValue(old->value, value.value))
            continue;
        if (!changed.empty())
            return {};
        changed = value.field;
    }
    return changed;
}

// " 'Helmet'" for the entity's name; empty when it is gone or unnamed.
auto nameSuffix(const world::Registry& registry, StableId id) -> std::string
{
    const auto entity = registry.find(id);
    if (!entity || !registry.has<Name>(entity) || registry.get<Name>(entity).name.empty())
        return {};
    return std::format(" '{}'", registry.get<Name>(entity).name);
}

auto nameSuffix(std::string_view name) -> std::string
{
    return name.empty() ? std::string{} : std::format(" '{}'", name);
}

// What a socket edit does, for messages: "adding", "renaming".
auto socketVerb(SocketChange change) -> std::string_view
{
    switch (change)
    {
    case SocketChange::Add: return "adding";
    case SocketChange::Remove: return "removing";
    case SocketChange::Rename: return "renaming";
    case SocketChange::Joint: return "moving to another joint";
    case SocketChange::Offset: return "the edit of the offset of";
    }
    return "editing";
}

// A socket edit's menu title: "Add Socket 'Hat'", "Move Socket 'Hat'".
auto socketTitle(const SocketEdit& edit) -> std::string
{
    switch (edit.change)
    {
    case SocketChange::Add: return std::format("Add Socket{}", nameSuffix(edit.socket));
    case SocketChange::Remove: return std::format("Remove Socket{}", nameSuffix(edit.socket));
    case SocketChange::Rename: return std::format("Rename Socket{}", nameSuffix(edit.socket));
    case SocketChange::Joint: return std::format("Change Joint of Socket{}", nameSuffix(edit.socket));
    case SocketChange::Offset: return std::format("Move Socket{}", nameSuffix(edit.socket));
    }
    return "Edit Sockets";
}

// The setting an import settings edit changes, for titles: "sRGB", "Texture/Label sRGB".
auto importSettingName(const ImportSettingsEdit& edit) -> std::string
{
    const std::string_view setting = edit.setting == ImportSetting::Srgb ? "sRGB" : "Strict Names";
    return edit.part.empty() ? std::string{ setting } : std::format("{} {}", edit.part, setting);
}

// What a material mode edit changes, for titles: the alpha mode, the cull mode, or both.
auto materialModeName(const MaterialModeEdit& edit) -> std::string_view
{
    const bool alpha = edit.oldAlphaMode != edit.newAlphaMode;
    const bool cull = edit.oldCullMode != edit.newCullMode;
    if (alpha && cull)
        return "alpha and cull mode";
    return cull ? "cull mode" : "alpha mode";
}
}

auto describe(const Edit& edit) -> std::string
{
    return std::visit(
        [](const auto& entry) -> std::string {
            using T = std::decay_t<decltype(entry)>;
            if constexpr (std::same_as<T, FieldEdit>)
                return std::format("the edit of {}.{}", entry.type, entry.field);
            else if constexpr (std::same_as<T, ComponentEdit>)
                return std::format("the edit of {}", entry.type);
            else if constexpr (std::same_as<T, AddComponentEdit>)
                return std::format("{} {}", entry.remove ? "removing" : "adding", entry.type);
            else if constexpr (std::same_as<T, AttachScriptEdit>)
                return std::format("{} {}", entry.detach ? "detaching" : "attaching", entry.type);
            else if constexpr (std::same_as<T, RenameEdit>)
                return std::format("renaming '{}' to '{}'", entry.oldName, entry.newName);
            else if constexpr (std::same_as<T, MoveEdit>)
                return std::format("moving the entity {:016x}", entry.entity.value);
            else if constexpr (std::same_as<T, MaterialEdit>)
                return std::format("the edit of {} in '{}'", entry.parameter, entry.file);
            else if constexpr (std::same_as<T, MaterialModeEdit>)
                return std::format("the edit of {} in '{}'", materialModeName(entry), entry.file);
            else if constexpr (std::same_as<T, SubtreeEdit>)
                return std::format("{} '{}'", entry.destroy ? "destroying" : "creating", rootName(entry));
            else if constexpr (std::same_as<T, OverrideEdit>)
                return std::format("{} {}", entry.newOverridden.empty() ? "the revert of" : "the override of", entry.type);
            else if constexpr (std::same_as<T, ControlFieldEdit>)
                return std::format("the edit of {}.{} in '{}'", entry.type, entry.field, entry.file);
            else if constexpr (std::same_as<T, ControlRenameEdit>)
                return std::format("renaming '{}' to '{}' in '{}'", entry.oldName, entry.newName, entry.file);
            else if constexpr (std::same_as<T, ControlSubtreeEdit>)
                return std::format("{} '{}' {} '{}'", entry.remove ? "deleting" : "adding", entry.subtree.name, entry.remove ? "from" : "to", entry.file);
            else if constexpr (std::same_as<T, ControlMoveEdit>)
                return std::format("moving '{}' in '{}'", entry.name, entry.file);
            else if constexpr (std::same_as<T, ControlThemeEdit>)
                return std::format("the edit of the theme overrides of '{}' in '{}'", entry.name, entry.file);
            else if constexpr (std::same_as<T, SocketEdit>)
                return std::format("{} the socket '{}' of '{}'", socketVerb(entry.change), entry.socket, entry.file);
            else if constexpr (std::same_as<T, ImportSettingsEdit>)
                return std::format("the edit of the import setting {} of '{}'", importSettingName(entry), entry.file);
            else
                return std::format("unpacking the instance {:016x}", entry.holder.value);
        },
        edit);
}

auto editTitle(const Edit& edit, const world::Registry& registry) -> std::string
{
    return std::visit(
        [&registry](const auto& entry) -> std::string {
            using T = std::decay_t<decltype(entry)>;
            if constexpr (std::same_as<T, FieldEdit> || std::same_as<T, ComponentEdit>)
            {
                std::string_view field;
                if constexpr (std::same_as<T, FieldEdit>)
                    field = entry.field;
                else
                    field = onlyChangedField(entry.oldValues, entry.newValues);
                const auto name = nameSuffix(registry, entry.entity);
                if (const auto verb = transformVerb(entry.type, field); !verb.empty())
                    return std::format("{}{}", verb, name);
                if constexpr (std::same_as<T, FieldEdit>)
                    return std::format("Edit {}.{}{}", entry.type, entry.field, name);
                else
                    return std::format("Edit {}{}", entry.type, name);
            }
            else if constexpr (std::same_as<T, AddComponentEdit>)
                return std::format("{} {}{}", entry.remove ? "Remove" : "Add", entry.type, nameSuffix(registry, entry.entity));
            else if constexpr (std::same_as<T, AttachScriptEdit>)
                return std::format("{} {}{}", entry.detach ? "Detach" : "Attach", entry.type, nameSuffix(registry, entry.entity));
            else if constexpr (std::same_as<T, RenameEdit>)
                return std::format("Rename{}", nameSuffix(entry.oldName));
            else if constexpr (std::same_as<T, MoveEdit>)
                return std::format("{}{}", entry.oldPlace.parent == entry.newPlace.parent ? "Reorder" : "Reparent", nameSuffix(registry, entry.entity));
            else if constexpr (std::same_as<T, MaterialEdit>)
                return std::format("{} {}{}", entry.newValue ? "Edit" : "Reset", entry.parameter, nameSuffix(entry.file));
            else if constexpr (std::same_as<T, MaterialModeEdit>)
                return std::format("Edit {}{}", materialModeName(entry), nameSuffix(entry.file));
            else if constexpr (std::same_as<T, SubtreeEdit>)
                return std::format("{}{}", entry.destroy ? "Delete" : "Create", nameSuffix(rootName(entry)));
            else if constexpr (std::same_as<T, OverrideEdit>)
            {
                const auto name = nameSuffix(registry, entry.entity);
                if (entry.newOverridden.empty())
                    return std::format("Revert {}{}", entry.type, name);
                const std::string_view field = entry.newValues.size() == 1 ? std::string_view{ entry.newValues.front().field } : std::string_view{};
                if (const auto verb = transformVerb(entry.type, field); !verb.empty())
                    return std::format("{}{}", verb, name);
                if (!field.empty())
                    return std::format("Edit {}.{}{}", entry.type, field, name);
                return std::format("Edit {}{}", entry.type, name);
            }
            else if constexpr (std::same_as<T, ControlFieldEdit>)
                return std::format("Edit {}.{}{}", entry.type, entry.field, nameSuffix(entry.name));
            else if constexpr (std::same_as<T, ControlRenameEdit>)
                return std::format("Rename{}", nameSuffix(entry.oldName));
            else if constexpr (std::same_as<T, ControlSubtreeEdit>)
            {
                if (entry.remove)
                    return std::format("Delete{}", nameSuffix(entry.subtree.name));
                if (!entry.duplicateOf.empty())
                    return std::format("Duplicate{}", nameSuffix(entry.duplicateOf));
                return std::format("Add {}{}", entry.subtree.type ? std::string_view{ entry.subtree.type->name } : std::string_view{ "Control" }, nameSuffix(entry.subtree.name));
            }
            else if constexpr (std::same_as<T, ControlMoveEdit>)
                return std::format("Move{}", nameSuffix(entry.name));
            else if constexpr (std::same_as<T, ControlThemeEdit>)
                return std::format("Edit '{}' Theme Overrides", entry.name);
            else if constexpr (std::same_as<T, SocketEdit>)
                return socketTitle(entry);
            else if constexpr (std::same_as<T, ImportSettingsEdit>)
                return std::format("Change{} {}", nameSuffix(entry.file), importSettingName(entry));
            else
                return std::format("Unpack{}", nameSuffix(registry, entry.holder));
        },
        edit);
}

auto fieldValues(const reflect::TypeInfo& type, const void* object) -> FieldValues
{
    FieldValues values;
    values.reserve(type.fields.size());
    for (const auto& field : type.fields)
        values.push_back({ .field = field.name, .value = field.getter(object) });
    return values;
}

auto sameValue(const reflect::Value& a, const reflect::Value& b) -> bool
{
    return a == b;
}

auto sameValues(const FieldValues& a, const FieldValues& b) -> bool
{
    return std::ranges::equal(a, b, [](const FieldValue& left, const FieldValue& right) { return left.field == right.field && sameValue(left.value, right.value); });
}

namespace
{
// Whether the file of 'edit' names another template than the edit was made for, which warns: the edit is stepped over. It
// is no failure, which would drop the history before it, unrelated edits included.
auto stepsOver(const MaterialDocument& document, const auto& edit, std::string_view what) -> bool
{
    if (document.file().templateId == edit.templateId)
        return false;
    log::warn("Skipped the edit of {} in '{}': the file names another template now", what, edit.file);
    return true;
}

// What becomes of a document's edit that its loaded asset refuses (EditWorld::applyMaterial, applySockets).
enum class Refusal
{
    Fail, // The document is as it was, and the edit fails: a direct edit, which the loaded asset couldn't show
    Warn, // The document keeps its value, and the loaded asset takes it when it loads again: an undo or redo, whose
          // failure would drop the history before it, unrelated edits included
};

// The result of an edit of 'file' that the document has and the loaded asset was given ('shown'); 'takeBack' gives the
// document its value from before.
auto afterShowing(Result shown, Refusal refusal, std::string_view file, const auto& takeBack) -> Result
{
    if (shown)
        return {};
    if (refusal == Refusal::Fail)
    {
        takeBack();
        return shown;
    }
    log::warn("The undo or redo of the edit of '{}' shows once it loads again: {}", file, describe(shown.error()));
    return {};
}

// Writes one side of a material edit to its file, then to its loaded material.
auto applyMaterialEdit(const EditWorld& world, const MaterialEdit& edit, EditSide side, Refusal refusal) -> Result
{
    auto* document = world.materials ? world.materials->find(edit.material) : nullptr;
    if (!document)
        return makeError(ErrorCode::MissingMaterial, std::format("'{}' is not open in the editor", edit.file));
    if (stepsOver(*document, edit, edit.parameter))
        return {};
    const auto* current = document->parameter(edit.parameter);
    const std::optional<reflect::Node> before = current ? std::optional{ *current } : std::nullopt;
    if (!document->setParameter(edit.parameter, side == EditSide::Old ? edit.oldValue : edit.newValue) || !world.applyMaterial)
        return {};
    return afterShowing(world.applyMaterial(*document), refusal, edit.file, [&] { document->setParameter(edit.parameter, before); });
}

// Writes one side of a material mode edit to its file, then to its loaded material.
auto applyMaterialModeEdit(const EditWorld& world, const MaterialModeEdit& edit, EditSide side, Refusal refusal) -> Result
{
    auto* document = world.materials ? world.materials->find(edit.material) : nullptr;
    if (!document)
        return makeError(ErrorCode::MissingMaterial, std::format("'{}' is not open in the editor", edit.file));
    if (stepsOver(*document, edit, materialModeName(edit)))
        return {};
    const auto beforeAlpha = document->file().alphaMode;
    const auto beforeCull = document->file().cullMode;
    const bool old = side == EditSide::Old;
    if (!document->setModes(old ? edit.oldAlphaMode : edit.newAlphaMode, old ? edit.oldCullMode : edit.newCullMode) || !world.applyMaterial)
        return {};
    return afterShowing(world.applyMaterial(*document), refusal, edit.file, [&] { document->setModes(beforeAlpha, beforeCull); });
}
}

namespace
{
// Writes one side of a socket edit to its skeleton's document, then to the loaded skeleton. The edit of a skeleton that a
// reimport removed is stepped over, as stepsOver does.
auto applySocketEdit(const EditWorld& world, const SocketEdit& edit, EditSide side, Refusal refusal) -> Result
{
    auto* document = world.skeletons ? world.skeletons->find(edit.skeleton) : nullptr;
    if (!document)
        return makeError(ErrorCode::MissingSkeleton, std::format("the skeleton of '{}' is not open in the editor", edit.file));
    if (document->removed())
    {
        log::warn("Skipped {} the socket '{}' of '{}': it no longer has the skeleton {}", socketVerb(edit.change), edit.socket, edit.file, document->key());
        return {};
    }
    auto before = document->sockets();
    if (!document->setSockets(side == EditSide::Old ? edit.oldSockets : edit.newSockets) || !world.applySockets)
        return {};
    return afterShowing(world.applySockets(*document), refusal, edit.file, [&] { document->setSockets(std::move(before)); });
}

// Writes one side of an import settings edit to its file's document. The edit of a file that is gone is stepped over, as
// stepsOver does.
auto applyImportSettingsEdit(const EditWorld& world, const ImportSettingsEdit& edit, EditSide side) -> Result
{
    auto* document = world.importSettings ? world.importSettings->find(edit.asset) : nullptr;
    if (!document)
        return makeError(ErrorCode::MissingSettings, std::format("the import settings of '{}' are not open in the editor", edit.file));
    if (document->removed())
    {
        log::warn("Skipped the edit of the import setting {} of '{}': the file is gone", importSettingName(edit), edit.file);
        return {};
    }
    document->set(edit.part, edit.setting, side == EditSide::Old ? edit.oldValue : edit.newValue);
    return {};
}

// The control 'control' of the open UI document 'document', for an edit of 'file'.
auto findControl(const EditWorld& world, std::uint64_t document, std::string_view file, ui::ControlId control)
    -> std::expected<std::pair<EditedUiDocument*, ui::Control*>, Error>
{
    auto* edited = world.uiDocuments ? world.uiDocuments->find(document) : nullptr;
    if (!edited)
        return makeError(ErrorCode::MissingDocument, std::format("'{}' is not open in the editor", file));
    auto* found = edited->tree().find(control);
    if (!found)
        return makeError(ErrorCode::MissingControl, std::format("'{}' has no control {:016x}", file, control.value));
    return std::pair{ edited, found };
}

// Writes one side of a control field edit through the setter of the control's registered type.
auto applyControlField(const EditWorld& world, const ControlFieldEdit& edit, EditSide side) -> Result
{
    const auto found = findControl(world, edit.document, edit.file, edit.control);
    if (!found)
        return std::unexpected{ found.error() };
    auto [document, control] = *found;
    const auto* type = world.types.find(std::type_index{ typeid(*control) });
    if (!type || type->category != reflect::TypeCategory::Control)
        return makeError(ErrorCode::UnknownType, std::format("the control '{}' is of a type that is not registered as a control", control->name()));
    const auto* field = type->findField(edit.field);
    if (!field)
        return makeError(ErrorCode::UnknownField, std::format("'{}' has no field '{}'", type->name, edit.field));
    // The accessors take the registered type: the most derived object
    if (auto written = field->setter(dynamic_cast<void*>(control), side == EditSide::Old ? edit.oldValue : edit.newValue); !written)
        return makeError(written.error(), std::format("cannot write {}.{}", type->name, edit.field));
    document->markChanged();
    return {};
}

// Gives a control one side's theme overrides.
auto applyControlTheme(const EditWorld& world, const ControlThemeEdit& edit, EditSide side) -> Result
{
    const auto found = findControl(world, edit.document, edit.file, edit.control);
    if (!found)
        return std::unexpected{ found.error() };
    auto [document, control] = *found;
    control->themeOverrides() = side == EditSide::Old ? edit.oldOverrides : edit.newOverrides;
    document->markChanged();
    return {};
}

// Renames a control, if the name is still one its siblings allow.
auto applyControlRename(const EditWorld& world, const ControlRenameEdit& edit, EditSide side) -> Result
{
    const auto found = findControl(world, edit.document, edit.file, edit.control);
    if (!found)
        return std::unexpected{ found.error() };
    auto [document, control] = *found;
    const std::string& name = side == EditSide::Old ? edit.oldName : edit.newName;
    if (control->name() == name)
        return {};
    if (auto checked = checkControlName(*control, name); !checked)
        return checked;
    control->setName(name);
    document->markChanged();
    return {};
}

// The first control ID of 'control' and its subtree that is zero or that a control of 'tree' has already.
auto takenId(const ui::ControlTree& tree, const serialize::UiControl& control) -> std::optional<std::uint64_t>
{
    if (control.id == 0 || tree.find(ui::ControlId{ control.id }))
        return control.id;
    for (const auto& child : control.children)
    {
        if (const auto taken = takenId(tree, child))
            return taken;
    }
    return std::nullopt;
}

// Whether a child of 'parent' is named 'name'.
auto hasChildNamed(const ui::Control& parent, std::string_view name) -> bool
{
    return std::ranges::any_of(parent.children(), [name](const auto& child) { return child->name() == name; });
}

// Inserts the subtree of a control subtree edit, or removes it.
auto applyControlSubtree(const EditWorld& world, const ControlSubtreeEdit& edit, EditSide side) -> Result
{
    auto* document = world.uiDocuments ? world.uiDocuments->find(edit.document) : nullptr;
    if (!document)
        return makeError(ErrorCode::MissingDocument, std::format("'{}' is not open in the editor", edit.file));
    auto& tree = document->tree();
    if ((side == EditSide::New) == edit.remove)
    {
        auto* control = tree.find(ui::ControlId{ edit.subtree.id });
        if (!control)
            return makeError(ErrorCode::MissingControl, std::format("'{}' has no control {:016x}", edit.file, edit.subtree.id));
        auto* parent = control->parent();
        if (!parent)
            return makeError(ErrorCode::RootControl, std::format("the root of '{}' can't be deleted", edit.file));
        parent->removeChild(*control);
        document->markChanged();
        return {};
    }

    auto* parent = tree.find(edit.parent);
    if (!parent)
        return makeError(ErrorCode::MissingControl, std::format("'{}' has no control {:016x}", edit.file, edit.parent.value));
    if (const auto taken = takenId(tree, edit.subtree))
        return makeError(ErrorCode::TakenControlId, std::format("'{}' can't take the control ID {:016x}", edit.file, *taken));
    if (hasChildNamed(*parent, edit.subtree.name))
        return makeError(ErrorCode::InvalidName, std::format("'{}' has a child named '{}' already", parent->name(), edit.subtree.name));
    auto created = serialize::instantiateControl(edit.subtree, world.types);
    if (!created)
        return makeError(created.error(), std::format("cannot create '{}'", edit.subtree.name));
    parent->insertChild(edit.index, std::move(*created));
    document->markChanged();
    return {};
}

// Moves a control to one side's parent and place, with that side's offsets.
auto applyControlMove(const EditWorld& world, const ControlMoveEdit& edit, EditSide side) -> Result
{
    const auto found = findControl(world, edit.document, edit.file, edit.control);
    if (!found)
        return std::unexpected{ found.error() };
    auto [document, control] = *found;
    if (!control->parent())
        return makeError(ErrorCode::RootControl, std::format("the root of '{}' can't be moved", edit.file));
    const bool old = side == EditSide::Old;
    const auto parentId = old ? edit.oldParent : edit.newParent;
    auto* parent = document->tree().find(parentId);
    if (!parent)
        return makeError(ErrorCode::MissingControl, std::format("'{}' has no control {:016x}", edit.file, parentId.value));
    if (parent != control->parent() && hasChildNamed(*parent, control->name()))
        return makeError(ErrorCode::InvalidName, std::format("'{}' has a child named '{}' already", parent->name(), control->name()));
    if (auto moved = document->tree().moveControl(*control, *parent, old ? edit.oldIndex : edit.newIndex); !moved)
        return makeError(moved.error(), std::format("cannot move '{}'", control->name()));
    control->setOffsets(old ? edit.oldOffsets : edit.newOffsets);
    document->markChanged();
    return {};
}

auto applySide(const EditWorld& world, const Edit& edit, EditSide side, Refusal refusal) -> Result
{
    return std::visit(
        [&](const auto& entry) -> Result {
            using T = std::decay_t<decltype(entry)>;
            if constexpr (std::same_as<T, FieldEdit>)
                return applyField(world, entry, side);
            else if constexpr (std::same_as<T, ComponentEdit>)
                return applyComponent(world, entry, side);
            else if constexpr (std::same_as<T, AddComponentEdit>)
                return applyAddComponent(world, entry, side);
            else if constexpr (std::same_as<T, AttachScriptEdit>)
                return applyAttachScript(world, entry, side);
            else if constexpr (std::same_as<T, RenameEdit>)
                return applyRename(world, entry, side);
            else if constexpr (std::same_as<T, MoveEdit>)
                return applyMove(world, entry, side);
            else if constexpr (std::same_as<T, MaterialEdit>)
                return applyMaterialEdit(world, entry, side, refusal);
            else if constexpr (std::same_as<T, MaterialModeEdit>)
                return applyMaterialModeEdit(world, entry, side, refusal);
            else if constexpr (std::same_as<T, SubtreeEdit>)
                return applySubtree(world, entry, side);
            else if constexpr (std::same_as<T, OverrideEdit>)
                return applyOverride(world, entry, side);
            else if constexpr (std::same_as<T, ControlFieldEdit>)
                return applyControlField(world, entry, side);
            else if constexpr (std::same_as<T, ControlRenameEdit>)
                return applyControlRename(world, entry, side);
            else if constexpr (std::same_as<T, ControlSubtreeEdit>)
                return applyControlSubtree(world, entry, side);
            else if constexpr (std::same_as<T, ControlMoveEdit>)
                return applyControlMove(world, entry, side);
            else if constexpr (std::same_as<T, ControlThemeEdit>)
                return applyControlTheme(world, entry, side);
            else if constexpr (std::same_as<T, SocketEdit>)
                return applySocketEdit(world, entry, side, refusal);
            else if constexpr (std::same_as<T, ImportSettingsEdit>)
                return applyImportSettingsEdit(world, entry, side);
            else
                return applyUnpack(world, entry, side);
        },
        edit);
}
}

auto applyEdit(const EditWorld& world, const Edit& edit, EditSide side) -> std::expected<void, Error>
{
    return applySide(world, edit, side, Refusal::Fail);
}

auto entryTitle(std::span<const Edit> edits, std::string_view groupTitle, const world::Registry& registry) -> std::string
{
    if (!groupTitle.empty())
        return std::string{ groupTitle };
    return edits.empty() ? std::string{} : editTitle(edits.front(), registry);
}

auto applyEdits(const EditWorld& world, std::span<const Edit> edits, EditSide side) -> std::vector<EditFailure>
{
    // An edit may need the ones before it (a component of an entity the group created): the Old side goes backwards
    const auto at = [&](std::size_t step) -> const Edit& { return side == EditSide::Old ? edits[edits.size() - 1 - step] : edits[step]; };
    const auto otherSide = side == EditSide::Old ? EditSide::New : EditSide::Old;
    for (std::size_t step = 0; step < edits.size(); ++step)
    {
        auto applied = applySide(world, at(step), side, Refusal::Warn);
        if (applied)
            continue;
        std::vector<EditFailure> failures;
        failures.push_back({ .edit = describe(at(step)), .error = std::move(applied.error()) });
        // A component or override edit may have written some of its fields (writeComponent); its target is usually
        // gone, so its own failure here says nothing new. Every other kind checks before it changes anything, and its
        // other side would create or destroy what the failed step never touched (a restore whose ID is taken).
        if (std::holds_alternative<ComponentEdit>(at(step)) || std::holds_alternative<OverrideEdit>(at(step)))
            (void)applySide(world, at(step), otherSide, Refusal::Warn);
        for (std::size_t undone = step; undone-- > 0;)
        {
            if (auto reverted = applySide(world, at(undone), otherSide, Refusal::Warn); !reverted)
                failures.push_back({ .edit = describe(at(undone)), .error = std::move(reverted.error()) });
        }
        return failures;
    }
    return {};
}

namespace
{
// The control 'id' of 'document', for the edits made from it.
auto findDocumentControl(const EditedUiDocument& document, ui::ControlId id) -> std::expected<const ui::Control*, Error>
{
    const auto* control = document.tree().find(id);
    if (!control)
        return makeError(ErrorCode::MissingControl, std::format("'{}' has no control {:016x}", document.fileName(), id.value));
    return control;
}

// A control that is not the root, for the edits that refuse the root ('verb': "deleted").
auto findChildControl(const EditedUiDocument& document, ui::ControlId id, std::string_view verb) -> std::expected<const ui::Control*, Error>
{
    const auto control = findDocumentControl(document, id);
    if (!control)
        return control;
    if (!(*control)->parent())
        return makeError(ErrorCode::RootControl, std::format("the root of '{}' can't be {}", document.fileName(), verb));
    return control;
}

// The place of 'control' among its parent's children.
auto childIndex(const ui::Control& control) -> std::size_t
{
    const auto siblings = control.parent()->children();
    return static_cast<std::size_t>(std::ranges::find(siblings, &control, &std::unique_ptr<ui::Control>::get) - siblings.begin());
}

// Gives 'control' and its subtree control IDs that no control of 'tree' has and that were not given before.
void renewIds(serialize::UiControl& control, const ui::ControlTree& tree, std::unordered_set<std::uint64_t>& given)
{
    auto id = newControlId(tree);
    while (given.contains(id.value))
        id = newControlId(tree);
    given.insert(id.value);
    control.id = id.value;
    for (auto& child : control.children)
        renewIds(child, tree, given);
}

// The snapshot of 'control' and its subtree.
auto snapshot(const reflect::TypeRegistry& types, const ui::Control& control) -> std::expected<serialize::UiControl, Error>
{
    auto saved = serialize::saveControl(control, types);
    if (!saved)
        return makeError(saved.error(), std::format("cannot capture '{}'", control.name()));
    return std::move(*saved);
}
}

auto newControlEdit(const reflect::TypeRegistry& types, const EditedUiDocument& document, std::string_view typeName, ui::ControlId parent, std::size_t index)
    -> std::expected<ControlSubtreeEdit, Error>
{
    const auto parentControl = findDocumentControl(document, parent);
    if (!parentControl)
        return std::unexpected{ parentControl.error() };
    auto created = ui::createControl(types, typeName);
    if (!created)
        return makeError(created.error(), std::format("cannot add a '{}'", typeName));
    auto& control = **created;
    const auto* type = types.find(std::type_index{ typeid(control) }); // Its current name, for an alias too
    control.setName(uniqueChildName(**parentControl, type ? std::string_view{ type->name } : typeName));
    control.setId(newControlId(document.tree()));
    auto subtree = snapshot(types, control);
    if (!subtree)
        return std::unexpected{ subtree.error() };
    return ControlSubtreeEdit{ .document = document.asset(), .file = std::string{ document.fileName() }, .parent = parent, .index = index, .subtree = std::move(*subtree) };
}

auto duplicateControlEdit(const reflect::TypeRegistry& types, const EditedUiDocument& document, ui::ControlId control) -> std::expected<ControlSubtreeEdit, Error>
{
    const auto found = findChildControl(document, control, "duplicated");
    if (!found)
        return std::unexpected{ found.error() };
    const auto& original = **found;
    auto subtree = snapshot(types, original);
    if (!subtree)
        return std::unexpected{ subtree.error() };
    std::unordered_set<std::uint64_t> given;
    renewIds(*subtree, document.tree(), given);
    subtree->name = uniqueChildName(*original.parent(), original.name());
    return ControlSubtreeEdit{
        .document = document.asset(),
        .file = std::string{ document.fileName() },
        .parent = original.parent()->id(),
        .index = childIndex(original) + 1,
        .subtree = std::move(*subtree),
        .duplicateOf = original.name(),
    };
}

auto deleteControlEdit(const reflect::TypeRegistry& types, const EditedUiDocument& document, ui::ControlId control) -> std::expected<ControlSubtreeEdit, Error>
{
    const auto found = findChildControl(document, control, "deleted");
    if (!found)
        return std::unexpected{ found.error() };
    const auto& removed = **found;
    auto subtree = snapshot(types, removed);
    if (!subtree)
        return std::unexpected{ subtree.error() };
    return ControlSubtreeEdit{
        .document = document.asset(),
        .file = std::string{ document.fileName() },
        .parent = removed.parent()->id(),
        .index = childIndex(removed),
        .subtree = std::move(*subtree),
        .remove = true,
    };
}

auto moveControlEdit(const EditedUiDocument& document, ui::ControlId control, ui::ControlId newParent, std::size_t newIndex, const ui::Sides& newOffsets)
    -> std::expected<ControlMoveEdit, Error>
{
    const auto found = findChildControl(document, control, "moved");
    if (!found)
        return std::unexpected{ found.error() };
    if (const auto parent = findDocumentControl(document, newParent); !parent)
        return std::unexpected{ parent.error() };
    const auto& moved = **found;
    return ControlMoveEdit{
        .document = document.asset(),
        .file = std::string{ document.fileName() },
        .control = control,
        .name = moved.name(),
        .oldParent = moved.parent()->id(),
        .oldIndex = childIndex(moved),
        .oldOffsets = moved.offsets(),
        .newParent = newParent,
        .newIndex = newIndex,
        .newOffsets = newOffsets,
    };
}
}
