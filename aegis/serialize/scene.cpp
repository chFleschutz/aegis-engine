module;

#include <xxhash.h>

module aegis.serialize;
import std;
import aegis.assets.data;
import aegis.core;
import aegis.reflect;
import aegis.scripting;
import aegis.world;

namespace aegis::serialize
{
namespace detail
{
using reflect::Node;

auto readComponent(const reflect::TypeInfo& type, std::uint32_t version, const Node& saved, bool withState,
    const std::function<void(const Node& field)>& unknownField) -> std::expected<SceneComponent, Error>
{
    if (auto checked = expectKind(saved, Node::Kind::Object, std::format("'{}'", type.name)); !checked)
        return std::unexpected{ checked.error() };

    Node fields = saved;
    if (auto upgraded = type.upgrade(fields, version); !upgraded)
    {
        const auto code = upgraded.error().code == reflect::ErrorCode::UnsupportedVersion ? ErrorCode::UnsupportedVersion : ErrorCode::InvalidData;
        return makeError(code, upgraded.error(), std::format("cannot upgrade '{}' from version {}", type.name, version), saved.line);
    }

    SceneComponent component{ .type = &type, .fields = Node::makeObject() };
    component.fields.line = saved.line;
    for (Node& field : fields.items)
    {
        const std::uint32_t line = field.line > 0 ? field.line : saved.line; // A migration's nodes have no line
        const reflect::FieldInfo* info = type.findField(field.key);
        if (!info && unknownField)
        {
            unknownField(field);
            continue;
        }
        if (!info)
            return makeError(ErrorCode::UnknownField, std::format("type '{}' has no field '{}'", type.name, field.key), line);
        if (info->state && !withState)
            return makeError(ErrorCode::UnknownField, std::format("'{}.{}' is a state field, which only save games hold", type.name, info->name), line);
        if (component.fields.find(info->name))
            return makeError(ErrorCode::InvalidData, std::format("the field '{}' of '{}' is set twice", info->name, type.name), line);
        if (auto value = reflect::fromNode(info->kind, field, info->enumEntries); !value)
            return makeError(ErrorCode::InvalidValue, value.error(), std::format("bad value for '{}.{}'", type.name, info->name), line);
        field.line = line;
        component.fields.add(info->name, std::move(field));
    }
    return component;
}
}

namespace
{
using reflect::Node;
using namespace detail;

constexpr std::string_view sceneType{ "Scene" };
constexpr std::string_view subtreesType{ "Subtrees" };

// What a type of 'category' is, for the error of a key that needs another category
constexpr auto describeCategory(reflect::TypeCategory category) -> std::string_view
{
    switch (category)
    {
    case reflect::TypeCategory::Component: return "a component";
    case reflect::TypeCategory::Script: return "a script";
    case reflect::TypeCategory::Settings: return "settings";
    case reflect::TypeCategory::Control: return "a UI control";
    case reflect::TypeCategory::GameState: return "game state";
    }
    return "unknown";
}

// The type a component or script key names, with the version the header gives it.
auto resolveType(const reflect::TypeRegistry& types, const TypeVersions& versions,
    const Node& entry, reflect::TypeCategory category) -> std::expected<std::pair<const reflect::TypeInfo*, std::uint32_t>, Error>
{
    const reflect::TypeInfo* type = types.find(entry.key);
    if (!type)
        return makeError(ErrorCode::UnknownType, std::format("no type named '{}' is registered", entry.key), entry.line);
    if (type->category != category)
    {
        auto message = std::format("'{}' is {}, not {}", entry.key, describeCategory(type->category), describeCategory(category));
        if (type->category == reflect::TypeCategory::Component)
            message += "; list it under \"components\"";
        else if (type->category == reflect::TypeCategory::Script)
            message += "; list it under \"scripts\"";
        return makeError(ErrorCode::InvalidData, std::move(message), entry.line);
    }
    auto version = versions.find(type);
    if (version == versions.end())
        return makeError(ErrorCode::InvalidData, std::format("'{}' is missing from the header's \"types\"", entry.key), entry.line);
    return std::pair{ type, version->second };
}

auto byName(const SceneComponent& component) -> const std::string&
{
    return component.type->name;
}

// An entity's "overrides": by the local ID of an entity of the instance's scene, its components with the
// overridden fields, read like "components".
auto readOverrides(const Node& node, const reflect::TypeRegistry& types, const TypeVersions& versions)
    -> std::expected<std::vector<SceneOverrides>, Error>
{
    std::vector<SceneOverrides> result;
    for (const Node& entry : node.items)
    {
        Node idNode = Node::makeString(entry.key);
        idNode.line = entry.line;
        auto id = parseId(idNode, "the entity ID of an override");
        if (!id)
            return std::unexpected{ id.error() };
        if (std::ranges::contains(result, *id, &SceneOverrides::entity))
            return makeError(ErrorCode::InvalidData, std::format("the overrides of {} are listed twice", formatId(*id)), entry.line);
        if (auto checked = expectKind(entry, Node::Kind::Object, std::format("the overrides of {}", formatId(*id))); !checked)
            return std::unexpected{ checked.error() };

        SceneOverrides overrides{ .entity = *id, .line = entry.line };
        for (const Node& saved : entry.items)
        {
            auto type = resolveType(types, versions, saved, reflect::TypeCategory::Component);
            if (!type)
                return std::unexpected{ type.error() };
            if (type->first->type == typeid(SceneInstance))
                return makeError(ErrorCode::InvalidData, "a SceneInstance cannot be overridden", saved.line);
            if (std::ranges::contains(overrides.components, type->first, &SceneComponent::type))
                return makeError(ErrorCode::InvalidData, std::format("the overrides of {} have '{}' twice", formatId(*id), type->first->name), saved.line);
            auto component = readComponent(*type->first, type->second, saved);
            if (!component)
                return std::unexpected{ component.error() };
            overrides.components.push_back(std::move(*component));
        }
        std::ranges::sort(overrides.components, {}, byName);
        result.push_back(std::move(overrides));
    }
    std::ranges::sort(result, {}, &SceneOverrides::entity);
    return result;
}
}

namespace detail
{
auto readEntity(const Node& node, const reflect::TypeRegistry& types, const TypeVersions& versions, std::span<const std::string_view> extraKeys,
    bool withState) -> std::expected<SceneEntity, Error>
{
    static constexpr auto entityKeys = std::to_array<std::string_view>({ "id", "name", "children", "components", "overrides", "scripts" });
    std::vector<std::string_view> keys{ entityKeys.begin(), entityKeys.end() };
    keys.append_range(extraKeys);
    if (auto checked = expectKind(node, Node::Kind::Object, "an entity"); !checked)
        return std::unexpected{ checked.error() };
    if (auto checked = checkKeys(node, keys, "an entity"); !checked)
        return std::unexpected{ checked.error() };

    SceneEntity entity{ .line = node.line };
    auto idNode = required(node, "id", Node::Kind::String, "an entity");
    if (!idNode)
        return std::unexpected{ idNode.error() };
    auto id = parseId(**idNode, "an entity's \"id\"");
    if (!id)
        return std::unexpected{ id.error() };
    entity.id = *id;

    auto name = optional(node, "name", Node::Kind::String);
    if (!name)
        return std::unexpected{ name.error() };
    if (*name)
        entity.name = (*name)->text;

    auto children = optional(node, "children", Node::Kind::Array);
    if (!children)
        return std::unexpected{ children.error() };
    if (*children)
    {
        for (const Node& child : (*children)->items)
        {
            auto childId = parseId(child, "a child ID");
            if (!childId)
                return std::unexpected{ childId.error() };
            entity.children.push_back(*childId);
        }
    }

    auto components = optional(node, "components", Node::Kind::Object);
    if (!components)
        return std::unexpected{ components.error() };
    if (*components)
    {
        for (const Node& saved : (*components)->items)
        {
            auto type = resolveType(types, versions, saved, reflect::TypeCategory::Component);
            if (!type)
                return std::unexpected{ type.error() };
            if (std::ranges::contains(entity.components, type->first, &SceneComponent::type))
                return makeError(ErrorCode::InvalidData, std::format("the entity has '{}' twice", type->first->name), saved.line);
            auto component = readComponent(*type->first, type->second, saved, withState);
            if (!component)
                return std::unexpected{ component.error() };
            entity.components.push_back(std::move(*component));
        }
        std::ranges::sort(entity.components, {}, [](const SceneComponent& component) -> const std::string& { return component.type->name; });
    }

    auto scripts = optional(node, "scripts", Node::Kind::Array);
    if (!scripts)
        return std::unexpected{ scripts.error() };
    if (*scripts)
    {
        for (const Node& wrapper : (*scripts)->items)
        {
            if (auto checked = expectKind(wrapper, Node::Kind::Object, "a script"); !checked)
                return std::unexpected{ checked.error() };
            if (wrapper.items.size() != 1)
                return makeError(ErrorCode::InvalidData, "a script is an object with one key, its type", wrapper.line);
            const Node& saved = wrapper.items.front();
            auto type = resolveType(types, versions, saved, reflect::TypeCategory::Script);
            if (!type)
                return std::unexpected{ type.error() };
            auto script = readComponent(*type->first, type->second, saved, withState);
            if (!script)
                return std::unexpected{ script.error() };
            entity.scripts.push_back(std::move(*script));
        }
    }

    auto overrides = optional(node, "overrides", Node::Kind::Object);
    if (!overrides)
        return std::unexpected{ overrides.error() };
    if (*overrides)
    {
        const bool holder = std::ranges::any_of(entity.components, [](const SceneComponent& component) { return component.type->type == typeid(SceneInstance); });
        if (!holder)
            return makeError(ErrorCode::InvalidData, "only an entity with a SceneInstance has overrides", (*overrides)->line);
        auto read = readOverrides(**overrides, types, versions);
        if (!read)
            return std::unexpected{ read.error() };
        entity.overrides = std::move(*read);
    }
    return entity;
}

auto checkHierarchy(const std::vector<SceneEntity>& entities, const std::vector<const Node*>& childLists) -> std::expected<void, Error>
{
    std::unordered_map<std::uint64_t, std::size_t> index;
    for (std::size_t i = 0; i < entities.size(); ++i)
        index.emplace(entities[i].id, i);

    std::unordered_map<std::uint64_t, std::uint64_t> parentOf;
    for (std::size_t i = 0; i < entities.size(); ++i)
    {
        const SceneEntity& entity = entities[i];
        for (std::size_t c = 0; c < entity.children.size(); ++c)
        {
            const std::uint64_t child = entity.children[c];
            const std::uint32_t line = childLists[i] ? childLists[i]->items[c].line : entity.line;
            if (!index.contains(child))
                return makeError(ErrorCode::MissingEntity, std::format("the child {} of {} is not in the scene", formatId(child), formatId(entity.id)), line);
            if (auto [it, added] = parentOf.emplace(child, entity.id); !added)
            {
                return makeError(ErrorCode::DuplicateEntity,
                    std::format("{} is listed as a child twice (of {} and of {})", formatId(child), formatId(it->second), formatId(entity.id)), line);
            }
        }
    }

    enum class State
    {
        Visiting,
        Done,
    };
    std::unordered_map<std::uint64_t, State> states;
    for (const SceneEntity& entity : entities)
    {
        std::vector<std::uint64_t> path;
        for (std::uint64_t current = entity.id;;)
        {
            auto state = states.find(current);
            if (state != states.end() && state->second == State::Done)
                break;
            if (state != states.end())
            {
                // `current` is on the path: the path from it on is a cycle
                auto start = std::ranges::find(path, current);
                std::string chain;
                for (auto it = start; it != path.end(); ++it)
                    chain += std::format("{} -> ", formatId(*it));
                chain += formatId(current);
                return makeError(ErrorCode::Cycle, std::format("the entities form a cycle (child -> parent): {}", chain), entities[index.at(current)].line);
            }
            states.emplace(current, State::Visiting);
            path.push_back(current);
            auto parent = parentOf.find(current);
            if (parent == parentOf.end())
                break;
            current = parent->second;
        }
        for (std::uint64_t id : path)
            states[id] = State::Done;
    }
    return {};
}
}

namespace detail
{
auto orderedFields(const SceneComponent& component) -> Node
{
    Node fields = Node::makeObject();
    for (const reflect::FieldInfo& field : component.type->fields)
    {
        if (const Node* value = component.fields.find(field.name))
            fields.add(field.name, *value);
    }
    return fields;
}

auto saveFields(const reflect::TypeInfo& type, const void* object, bool withState) -> std::expected<SceneComponent, Error>
{
    SceneComponent component{ .type = &type, .fields = Node::makeObject() };
    for (const reflect::FieldInfo& field : type.fields)
    {
        // An inactive field means nothing for the object: a reader that finds one would still write it, so leave it out.
        // A state field goes only into a save game.
        if (!type.isActive(object, field) || (field.state && !withState))
            continue;
        auto node = reflect::toNode(field.kind, field.getter(object), field.enumEntries);
        if (!node)
            return makeError(ErrorCode::InvalidValue, node.error(), std::format("cannot save '{}.{}'", type.name, field.name));
        component.fields.add(field.name, std::move(*node));
    }
    return component;
}

auto readTypeTable(const Node& root, const reflect::TypeRegistry& types, std::string_view what) -> std::expected<TypeVersions, Error>
{
    auto typeTable = required(root, "types", Node::Kind::Object, what);
    if (!typeTable)
        return std::unexpected{ typeTable.error() };
    TypeVersions versions;
    for (const Node& entry : (*typeTable)->items)
    {
        const reflect::TypeInfo* info = types.find(entry.key);
        if (!info)
            return makeError(ErrorCode::UnknownType, std::format("no type named '{}' is registered", entry.key), entry.line);
        auto typeVersion = parseVersion(entry, std::format("the version of '{}'", entry.key));
        if (!typeVersion)
            return std::unexpected{ typeVersion.error() };
        if (!versions.emplace(info, *typeVersion).second)
            return makeError(ErrorCode::InvalidData, std::format("'{}' is listed twice in \"types\"", info->name), entry.line);
    }
    return versions;
}
}

namespace
{
// `value`, a field's value of the kind `kind`, mapped through `ids` if it is an entity reference.
void mapReference(reflect::FieldKind kind, reflect::Value& value, const IdMap* ids)
{
    if (!ids || kind != reflect::FieldKind::EntityRef)
        return;
    auto* id = std::get_if<std::uint64_t>(&value);
    if (!id)
        return;
    if (const auto found = ids->find(*id); found != ids->end())
        *id = found->second;
}

// A holder's overrides as the file groups them: by entity, then by component.
auto saveOverrides(const reflect::TypeRegistry& types, std::span<const InstanceOverride> overrides) -> std::expected<std::vector<SceneOverrides>, Error>
{
    std::vector<SceneOverrides> saved;
    for (const InstanceOverride& entry : overrides)
    {
        const reflect::TypeInfo* type = types.find(entry.component);
        const reflect::FieldInfo* field = type ? type->findField(entry.field) : nullptr;
        if (!field)
            return makeError(ErrorCode::UnknownField, std::format("the override of '{}.{}' names no registered field", entry.component, entry.field));
        if (field->state)
            return makeError(ErrorCode::UnknownField, std::format("the override of '{}.{}' names a state field, which only save games hold", type->name, field->name));
        auto node = reflect::toNode(field->kind, entry.value, field->enumEntries);
        if (!node)
            return makeError(ErrorCode::InvalidValue, node.error(), std::format("cannot save the override of '{}.{}'", type->name, field->name));

        auto entity = std::ranges::find(saved, entry.entity, &SceneOverrides::entity);
        if (entity == saved.end())
            entity = saved.insert(saved.end(), SceneOverrides{ .entity = entry.entity });
        auto component = std::ranges::find(entity->components, type, &SceneComponent::type);
        if (component == entity->components.end())
            component = entity->components.insert(entity->components.end(), SceneComponent{ .type = type, .fields = Node::makeObject() });
        component->fields.set(field->name, std::move(*node));
    }
    std::ranges::sort(saved, {}, &SceneOverrides::entity);
    for (SceneOverrides& entity : saved)
        std::ranges::sort(entity.components, {}, byName);
    return saved;
}

// The overrides a scene file gives a holder, as its SceneInstance keeps them; `ids` maps the values of their
// EntityRef fields (a holder of a scene placed under another), or none.
auto loadOverrides(std::span<const SceneOverrides> saved, const IdMap* ids) -> std::expected<std::vector<InstanceOverride>, Error>
{
    std::vector<InstanceOverride> overrides;
    for (const SceneOverrides& entity : saved)
    {
        for (const SceneComponent& component : entity.components)
        {
            for (const Node& node : component.fields.items)
            {
                const reflect::FieldInfo* field = component.type->findField(node.key);
                if (!field)
                    return makeError(ErrorCode::UnknownField, std::format("type '{}' has no field '{}'", component.type->name, node.key), node.line);
                auto value = reflect::fromNode(field->kind, node, field->enumEntries);
                if (!value)
                    return makeError(ErrorCode::InvalidValue, value.error(), std::format("bad value for '{}.{}'", component.type->name, field->name), node.line);
                mapReference(field->kind, *value, ids);
                overrides.push_back({ .entity = entity.entity, .component = component.type->name, .field = field->name, .value = std::move(*value) });
            }
        }
    }
    std::ranges::sort(overrides, {}, [](const InstanceOverride& entry) { return std::tie(entry.entity, entry.component, entry.field); });
    return overrides;
}

}

namespace detail
{
auto storedComponents(const reflect::TypeRegistry& types) -> StoredComponents
{
    StoredComponents stored;
    for (const reflect::TypeInfo* info : types.types())
    {
        if (info->category != reflect::TypeCategory::Component)
            continue;
        if (const auto* storage = info->attachment<world::ComponentStorage>())
            stored.emplace_back(info, storage);
    }
    std::ranges::sort(stored, {}, [](const auto& entry) -> const std::string& { return entry.first->name; });
    return stored;
}

auto saveEntity(world::Registry& registry, const reflect::TypeRegistry& types, const StoredComponents& stored, world::Entity entity, bool snapshot)
    -> std::expected<SceneEntity, Error>
{
    SceneEntity saved{ .id = registry.get<StableId>(entity).value, .name = registry.get<Name>(entity).name };
    for (world::Entity child = registry.get<Children>(entity).first; child; child = registry.get<Siblings>(child).next)
    {
        if (snapshot || !registry.has<InstanceMember>(child))
            saved.children.push_back(registry.get<StableId>(child).value);
    }

    for (const auto& [info, storage] : stored)
    {
        if (const void* object = storage->find(registry, entity))
        {
            auto component = saveFields(*info, object, snapshot);
            if (!component)
                return std::unexpected{ component.error() };
            saved.components.push_back(std::move(*component));
        }
    }

    if (registry.has<SceneInstance>(entity))
    {
        auto overrides = saveOverrides(types, registry.get<SceneInstance>(entity).overrides);
        if (!overrides)
            return std::unexpected{ std::move(overrides.error()) };
        saved.overrides = std::move(*overrides);
    }

    if (registry.has<scripting::Scripts>(entity))
    {
        for (const scripting::ScriptEntry& entry : registry.get<scripting::Scripts>(entity).entries)
        {
            const reflect::TypeInfo* info = types.find(entry.name);
            if (!info || !entry.object)
                return makeError(ErrorCode::UnknownType, std::format("the script '{}' of entity {} is not registered", entry.name, formatId(saved.id)));
            auto script = saveFields(*info, entry.object, snapshot);
            if (!script)
                return std::unexpected{ script.error() };
            saved.scripts.push_back(std::move(*script));
        }
    }
    return saved;
}
}

namespace
{
// The ID of the one entity of `scene` that is no entity's child
auto findRoot(const Scene& scene) -> std::expected<std::uint64_t, Error>
{
    std::unordered_set<std::uint64_t> children;
    for (const SceneEntity& entity : scene.entities)
        children.insert_range(entity.children);

    std::optional<std::uint64_t> root;
    for (const SceneEntity& entity : scene.entities)
    {
        if (children.contains(entity.id))
            continue;
        if (root)
            return makeError(ErrorCode::InvalidData, std::format("the subtree has more than one root ({} and {})", formatId(*root), formatId(entity.id)), entity.line);
        root = entity.id;
    }
    if (!root)
        return makeError(ErrorCode::Cycle, "the subtree has no root");
    return *root;
}

// Rewrites the values of the EntityRef fields of `component` in their node form: `map` gives the ID each one
// becomes. A value that does not read is left for loadFields to report.
template<typename Map>
void remapReferences(SceneComponent& component, const Map& map)
{
    for (const reflect::FieldInfo& field : component.type->fields)
    {
        if (field.kind != reflect::FieldKind::EntityRef)
            continue;
        Node* node = component.fields.find(field.name);
        if (!node)
            continue;
        auto value = reflect::fromNode(field.kind, *node);
        if (!value || std::get<std::uint64_t>(*value) == 0)
            continue;
        const std::uint64_t id = std::get<std::uint64_t>(*value);
        const std::uint64_t mapped = map(id);
        if (mapped == id)
            continue;
        auto written = reflect::toNode(field.kind, reflect::Value{ mapped });
        if (!written)
            continue;
        written->line = node->line;
        component.fields.set(field.name, std::move(*written));
    }
}

// Whether a component, script or override of `scene` gives an EntityRef field a value.
auto namesEntities(const Scene& scene) -> bool
{
    const auto names = [](const SceneComponent& component) {
        return std::ranges::any_of(component.type->fields, [&](const reflect::FieldInfo& field) {
            const Node* node = field.kind == reflect::FieldKind::EntityRef ? component.fields.find(field.name) : nullptr;
            return node && !node->isNull();
        });
    };
    return std::ranges::any_of(scene.entities, [&](const SceneEntity& entity) {
        return std::ranges::any_of(entity.components, names) || std::ranges::any_of(entity.scripts, names) || std::ranges::any_of(entity.overrides, [&](const SceneOverrides& overrides) { return std::ranges::any_of(overrides.components, names); });
    });
}

auto randomId() -> std::uint64_t
{
    static thread_local std::mt19937_64 generator{ [] {
        std::random_device device;
        std::seed_seq seed{ device(), device(), device(), device() };
        return std::mt19937_64{ seed };
    }() };
    return generator();
}
}

namespace detail
{
auto loadFields(const SceneComponent& component, void* object, const IdMap* ids) -> std::expected<void, Error>
{
    for (const Node& saved : component.fields.items)
    {
        const reflect::FieldInfo* field = component.type->findField(saved.key);
        if (!field)
            return makeError(ErrorCode::UnknownField, std::format("type '{}' has no field '{}'", component.type->name, saved.key), saved.line);
        auto value = reflect::fromNode(field->kind, saved, field->enumEntries);
        if (!value)
            return makeError(ErrorCode::InvalidValue, value.error(), std::format("bad value for '{}.{}'", component.type->name, field->name), saved.line);
        mapReference(field->kind, *value, ids);
        if (auto set = field->setter(object, *value); !set)
            return makeError(ErrorCode::InvalidValue, set.error(), std::format("bad value for '{}.{}'", component.type->name, field->name), saved.line);
    }
    return {};
}
}

namespace
{
// Where the field `field` sits among the fields of `type`, in registration order; past them for none. Overrides of a
// component apply in this order, not in their stored one (by name), so an override of a controller (a Collider's
// shape) comes before those of the fields it decides about (its radius).
auto fieldPosition(const reflect::TypeInfo& type, std::string_view field) -> std::size_t
{
    const reflect::FieldInfo* info = type.findField(field);
    return info ? static_cast<std::size_t>(info - type.fields.data()) : type.fields.size();
}

// Writes the overrides of the component `type` of the entity `localId` to `component`, in the order of its fields.
void applyOverrides(const reflect::TypeInfo& type, void* component, std::uint64_t localId, std::span<const InstanceOverride> overrides, std::vector<bool>& applied)
{
    std::vector<std::size_t> order;
    for (std::size_t i = 0; i < overrides.size(); ++i)
    {
        if (overrides[i].entity == localId && overrides[i].component == type.name)
            order.push_back(i);
    }
    std::ranges::stable_sort(order, {}, [&](std::size_t i) { return fieldPosition(type, overrides[i].field); });
    for (const std::size_t i : order)
    {
        const InstanceOverride& entry = overrides[i];
        const reflect::FieldInfo* field = type.findField(entry.field);
        if (field && field->setter(component, entry.value))
            applied[i] = true;
    }
}
}

namespace detail
{
auto addComponents(world::Registry& registry, const reflect::TypeRegistry& types, const PrepareComponent& prepare, const SceneEntity& saved,
    world::Entity entity, std::uint64_t id, std::span<const InstanceOverride> overrides, std::vector<bool>& applied, const IdMap* ids)
    -> std::expected<void, Error>
{
    for (const SceneComponent& component : saved.components)
    {
        const auto* storage = component.type->attachment<world::ComponentStorage>();
        if (!storage)
        {
            return makeError(ErrorCode::UnknownType, std::format("'{}' was not registered with world::registerComponent", component.type->name),
                component.fields.line);
        }
        if (storage->singleton)
        {
            if (const world::Entity first = storage->first(registry))
            {
                log::warn("The world already has a {} (entity {}): entity {} drops its own", component.type->name,
                    formatId(registry.get<StableId>(first).value), formatId(id));
                continue;
            }
        }
        auto value = component.type->create();
        if (!value)
            return makeError(ErrorCode::UnknownType, value.error(), std::format("cannot create '{}'", component.type->name), component.fields.line);
        if (auto loaded = loadFields(component, value->get(), ids); !loaded)
            return loaded;
        if (component.type->type == typeid(SceneInstance) && !saved.overrides.empty())
        {
            auto loadedOverrides = loadOverrides(saved.overrides, ids);
            if (!loadedOverrides)
                return std::unexpected{ std::move(loadedOverrides.error()) };
            static_cast<SceneInstance*>(value->get())->overrides = std::move(*loadedOverrides);
        }
        applyOverrides(*component.type, value->get(), saved.id, overrides, applied);
        if (prepare)
            prepare(*component.type, value->get());
        storage->add(registry, entity, value->get());
    }

    // The components every entity has, which the file may leave out (its Transform), are written in place, each
    // component's overrides in the order of its fields
    std::vector<std::size_t> inPlace;
    for (std::size_t i = 0; i < overrides.size(); ++i)
    {
        if (!applied[i] && overrides[i].entity == saved.id)
            inPlace.push_back(i);
    }
    std::ranges::stable_sort(inPlace, {}, [&](std::size_t i) {
        const reflect::TypeInfo* type = types.find(overrides[i].component);
        return std::pair{ std::string_view{ overrides[i].component }, type ? fieldPosition(*type, overrides[i].field) : 0 };
    });
    for (const std::size_t i : inPlace)
    {
        const InstanceOverride& entry = overrides[i];
        const reflect::TypeInfo* type = types.find(entry.component);
        const auto* storage = type ? type->attachment<world::ComponentStorage>() : nullptr;
        void* component = storage ? storage->find(registry, entity) : nullptr;
        const reflect::FieldInfo* field = component ? type->findField(entry.field) : nullptr;
        if (field && field->setter(component, entry.value))
        {
            applied[i] = true;
            if (storage->changed)
                storage->changed(registry, entity);
        }
    }

    for (const SceneComponent& script : saved.scripts)
    {
        auto attached = scripting::attachScript(registry, types, entity, script.type->name);
        if (!attached)
            return makeError(ErrorCode::UnknownType, attached.error(), std::format("cannot attach the script '{}'", script.type->name), script.fields.line);
        void* object = registry.get<scripting::Scripts>(entity).entries.back().object;
        if (auto loaded = loadFields(script, object, ids); !loaded)
            return loaded;
        if (prepare)
            prepare(*script.type, object);
    }
    return {};
}
}

namespace
{
// The scene the SceneInstance of `entity` names, loaded through `prepare` as placing it does; null for an entity
// without one, a scene that did not load, or no `prepare`.
auto heldScene(const SceneEntity& entity, const PrepareComponent& prepare) -> assets::AssetRef<Scene>
{
    const auto component = std::ranges::find_if(entity.components, [](const SceneComponent& component) { return component.type->type == typeid(SceneInstance); });
    if (component == entity.components.end() || !prepare)
        return {};
    SceneInstance instance;
    if (!loadFields(*component, &instance))
        return {};
    prepare(*component->type, &instance);
    return instance.scene;
}

// `localHolder` is the local ID of the holder of `scene` in the outermost scene (none for that scene),
// `worldHolder` its world ID. `chain` keeps a scene that holds itself from recursing (placing reports it).
void collectWorldIds(const Scene& scene, std::optional<std::uint64_t> localHolder, std::uint64_t worldHolder, const PrepareComponent& prepare,
    IdMap& ids, std::vector<std::uint64_t>& chain)
{
    for (const SceneEntity& entity : scene.entities)
    {
        const std::uint64_t local = localHolder ? deriveEntityId(*localHolder, entity.id) : entity.id;
        const std::uint64_t world = deriveEntityId(worldHolder, entity.id);
        ids.emplace(local, world);
        const assets::AssetRef<Scene> nested = heldScene(entity, prepare);
        if (!nested || std::ranges::contains(chain, nested->id))
            continue;
        chain.push_back(nested->id);
        collectWorldIds(*nested, local, world, prepare, ids, chain);
        chain.pop_back();
    }
}

// The world IDs of the entities that the EntityRef values of `scene`, placed under the holder `holderId`, may
// name: by their IDs in the scene's own ID space, those of its entities and of the members of the instances it
// holds, at any depth (deriveEntityId of the nested holder's local ID). The scenes of nested holders are loaded
// through `prepare`; without it only the scene's own entities are collected.
auto worldIds(const Scene& scene, std::uint64_t holderId, const PrepareComponent& prepare) -> IdMap
{
    IdMap ids;
    std::vector<std::uint64_t> chain{ scene.id };
    collectWorldIds(scene, std::nullopt, holderId, prepare, ids, chain);
    return ids;
}

// Creates a scene's entities and then the instances they hold, and destroys all it created when told to.
class Instantiator
{
public:
    Instantiator(world::Registry& registry, const reflect::TypeRegistry& types, const PrepareComponent& prepare) :
        m_registry{ registry },
        m_types{ types },
        m_prepare{ prepare }
    {
    }

    // Creates the entities of `scene`: with their local IDs for a null `holder` (the world's root scene), else
    // with IDs derived from the holder's and as its descendants.
    auto place(const Scene& scene, world::Entity holder) -> std::expected<void, Error>
    {
        if (auto start = std::ranges::find(m_chain, scene.id); start != m_chain.end())
        {
            std::string chain;
            for (auto it = start; it != m_chain.end(); ++it)
                chain += std::format("{} -> ", formatId(*it));
            chain += formatId(scene.id);
            return makeError(ErrorCode::Cycle, std::format("the scene holds itself through its instances: {}", chain));
        }
        m_chain.push_back(scene.id);
        auto placed = placeEntities(scene, holder);
        m_chain.pop_back();
        return placed;
    }

    // Destroys every entity this created.
    void rollback()
    {
        for (auto it = m_created.rbegin(); it != m_created.rend(); ++it)
            m_registry.destroy(*it);
        m_created.clear();
    }

private:
    auto placeEntities(const Scene& scene, world::Entity holder) -> std::expected<void, Error>
    {
        const std::uint64_t holderId = holder ? m_registry.get<StableId>(holder).value : 0;
        std::unordered_map<std::uint64_t, world::Entity> created; // By local ID
        std::vector<std::pair<world::Entity, const SceneEntity*>> holders;
        // A copy: creating the scene's own holders adds SceneInstance components, which may move the holder's
        const std::vector<InstanceOverride> overrides = holder ? m_registry.get<SceneInstance>(holder).overrides : std::vector<InstanceOverride>{};
        std::vector<bool> applied(overrides.size(), false);
        // The holder's overrides are written in its world and need no mapping; the scene's own values do
        const std::optional<IdMap> referenceIds = holder && namesEntities(scene) ? std::optional{ worldIds(scene, holderId, m_prepare) } : std::nullopt;
        const IdMap* ids = referenceIds ? &*referenceIds : nullptr;

        for (const SceneEntity& saved : scene.entities)
        {
            const std::uint64_t id = holder ? deriveEntityId(holderId, saved.id) : saved.id;
            const world::Entity entity = m_registry.createWithId(id, saved.name);
            if (!entity)
                return makeError(ErrorCode::DuplicateEntity, std::format("the world already has an entity {}", formatId(id)), saved.line);
            m_created.push_back(entity);
            created.emplace(saved.id, entity);
            if (holder)
                m_registry.add<InstanceMember>(entity, InstanceMember{ .holder = holderId, .localId = saved.id });

            if (auto added = addComponents(m_registry, m_types, m_prepare, saved, entity, id, overrides, applied, ids); !added)
                return std::unexpected{ std::move(added.error()) };
            if (m_registry.has<SceneInstance>(entity))
                holders.emplace_back(entity, &saved);
        }

        for (std::size_t i = 0; i < overrides.size(); ++i)
        {
            if (!applied[i])
            {
                log::warn("The override of {}.{} on entity {} of scene {} (held by entity {}) no longer applies; it is kept", overrides[i].component,
                    overrides[i].field, formatId(overrides[i].entity), formatId(scene.id), formatId(holderId));
            }
        }

        for (const SceneEntity& saved : scene.entities)
        {
            const world::Entity parent = created.at(saved.id);
            for (std::uint64_t childId : saved.children)
            {
                auto child = created.find(childId);
                if (child == created.end())
                    return makeError(ErrorCode::MissingEntity, std::format("the child {} is not in the scene", formatId(childId)), saved.line);
                if (m_registry.get<Parent>(child->second).entity)
                    return makeError(ErrorCode::DuplicateEntity, std::format("{} is listed as a child twice", formatId(childId)), saved.line);
                if (!m_registry.addChild(parent, child->second))
                    return makeError(ErrorCode::Cycle, std::format("{} is its own ancestor", formatId(saved.id)), saved.line);
            }
        }

        // The scene's roots become the holder's children, after those its own scene gives it
        if (holder)
        {
            for (const SceneEntity& saved : scene.entities)
            {
                const world::Entity entity = created.at(saved.id);
                if (!m_registry.get<Parent>(entity).entity)
                    std::ignore = m_registry.addChild(holder, entity); // A new root of a new holder: no cycle
            }
        }

        for (const auto& [entity, saved] : holders)
        {
            // A copy: placing the instance adds SceneInstance components, which may move this one
            const assets::AssetRef<Scene> instance = m_registry.get<SceneInstance>(entity).scene;
            if (instance.slot() && instance.state() == assets::AssetState::Pending)
            {
                // Requested in the background: placePendingInstances creates its entities once it has published
                m_registry.add<PendingInstance>(entity);
                continue;
            }
            if (!instance.id().valid() && !instance.slot())
            {
                // Nothing is lost by opening it, and failing would lock the user out of the whole scene
                log::warn("The scene instance of entity {} names no scene; it stays empty", formatId(m_registry.get<StableId>(entity).value));
                continue;
            }
            if (!instance)
            {
                const auto& slot = instance.slot();
                return makeError(ErrorCode::MissingScene,
                    std::format("the scene {} of entity {} did not load{}{}", formatId(instance.id().value), formatId(saved->id),
                        slot && !slot->message.empty() ? ": " : "", slot ? slot->message : std::string{}),
                    saved->line);
            }
            if (auto placed = place(*instance, entity); !placed)
            {
                if (placed.error().code == ErrorCode::Cycle)
                    return placed;
                return std::unexpected{ Error{ .code = placed.error().code,
                    .message = std::format("in the instance of scene {} on entity {}: {}", formatId(instance->id), formatId(saved->id), describe(placed.error())),
                    .line = saved->line } };
            }
        }
        return {};
    }

    world::Registry& m_registry;
    const reflect::TypeRegistry& m_types;
    const PrepareComponent& m_prepare;
    std::vector<world::Entity> m_created;
    std::vector<std::uint64_t> m_chain; // The scenes being placed, outermost first
};
}

auto registerComponents(reflect::TypeRegistry& types) -> std::expected<void, reflect::Error>
{
    auto builder = world::registerComponent<SceneInstance>(types, "SceneInstance");
    if (!builder)
        return std::unexpected{ builder.error() };
    // Read-only in the editor: a new scene needs the instance's entities recreated, not just the field written
    builder->displayName("Scene Instance").category("Scene").field("scene", &SceneInstance::scene, { .readOnly = true });
    return builder->status();
}

auto deriveEntityId(std::uint64_t holderId, std::uint64_t localId) -> std::uint64_t
{
    std::array<unsigned char, 16> bytes{};
    for (std::size_t i = 0; i < 8; ++i)
    {
        bytes[i] = static_cast<unsigned char>(holderId >> (8 * i));
        bytes[8 + i] = static_cast<unsigned char>(localId >> (8 * i));
    }
    return XXH3_64bits(bytes.data(), bytes.size());
}

auto SceneInstance::findOverride(std::uint64_t entity, std::string_view component, std::string_view field) const -> const InstanceOverride*
{
    const auto found = std::ranges::find_if(overrides, [&](const InstanceOverride& entry) { return entry.entity == entity && entry.component == component && entry.field == field; });
    return found != overrides.end() ? &*found : nullptr;
}

void SceneInstance::setOverride(InstanceOverride entry)
{
    const auto key = [](const InstanceOverride& value) { return std::tie(value.entity, value.component, value.field); };
    const auto place = std::ranges::lower_bound(overrides, key(entry), {}, key);
    if (place != overrides.end() && key(*place) == key(entry))
        place->value = std::move(entry.value);
    else
        overrides.insert(place, std::move(entry));
}

auto SceneInstance::removeOverride(std::uint64_t entity, std::string_view component, std::string_view field) -> bool
{
    return std::erase_if(overrides, [&](const InstanceOverride& entry) { return entry.entity == entity && entry.component == component && entry.field == field; }) > 0;
}

auto sceneValue(const Scene& scene, std::uint64_t holderId, std::uint64_t localId, const reflect::TypeInfo& type, const reflect::FieldInfo& field,
    const PrepareComponent& prepare) -> std::expected<reflect::Value, Error>
{
    const auto entity = std::ranges::find(scene.entities, localId, &SceneEntity::id);
    if (entity == scene.entities.end())
        return makeError(ErrorCode::MissingEntity, std::format("the scene {} has no entity {}", formatId(scene.id), formatId(localId)));
    const auto component = std::ranges::find(entity->components, &type, &SceneComponent::type);
    if (const Node* node = component != entity->components.end() ? component->fields.find(field.name) : nullptr)
    {
        auto value = reflect::fromNode(field.kind, *node, field.enumEntries);
        if (!value)
            return makeError(ErrorCode::InvalidValue, value.error(), std::format("bad value for '{}.{}'", type.name, field.name), node->line);
        // The file names entities by their IDs in the scene; a fresh instance holds their world IDs, as placing maps them
        if (field.kind == reflect::FieldKind::EntityRef)
        {
            const IdMap ids = worldIds(scene, holderId, prepare);
            mapReference(field.kind, *value, &ids);
        }
        return std::move(*value);
    }
    auto instance = type.create();
    if (!instance)
        return makeError(ErrorCode::UnknownType, instance.error(), std::format("cannot create '{}'", type.name));
    return field.getter(instance->get());
}

auto holdsScene(world::Registry& registry, std::uint64_t scene, world::Entity root) -> bool
{
    // The instances an instance holds have their holders in the world too, so the world shows every level
    const auto holds = [&](world::Entity entity) { return registry.has<SceneInstance>(entity) && registry.get<SceneInstance>(entity).scene.id().value == scene; };
    std::vector<world::Entity> pending{ root };
    while (!pending.empty())
    {
        const world::Entity entity = pending.back();
        pending.pop_back();
        if (holds(entity))
            return true;
        for (world::Entity child = registry.get<Children>(entity).first; child; child = registry.get<Siblings>(child).next)
            pending.push_back(child);
    }
    return false;
}

namespace detail
{
void addTypeVersions(const SceneEntity& entity, std::map<std::string, std::uint32_t>& versions)
{
    for (const auto* list : { &entity.components, &entity.scripts })
    {
        for (const SceneComponent& component : *list)
            versions.emplace(component.type->name, component.type->version);
    }
    for (const SceneOverrides& overrides : entity.overrides)
    {
        for (const SceneComponent& component : overrides.components)
            versions.emplace(component.type->name, component.type->version);
    }
}

auto entityNode(const SceneEntity& entity) -> Node
{
    Node node = Node::makeObject();
    node.add("id", Node::makeString(formatId(entity.id)));
    node.add("name", Node::makeString(entity.name));
    Node& children = node.add("children", Node::makeArray());
    for (std::uint64_t child : entity.children)
        children.push(Node::makeString(formatId(child)));

    std::vector<const SceneComponent*> components;
    for (const SceneComponent& component : entity.components)
        components.push_back(&component);
    std::ranges::sort(components, {}, [](const SceneComponent* component) -> const std::string& { return component->type->name; });
    Node& componentNode = node.add("components", Node::makeObject());
    for (const SceneComponent* component : components)
        componentNode.add(component->type->name, orderedFields(*component));

    if (!entity.overrides.empty())
    {
        std::vector<const SceneOverrides*> overridden;
        for (const SceneOverrides& overrides : entity.overrides)
            overridden.push_back(&overrides);
        std::ranges::sort(overridden, {}, [](const SceneOverrides* overrides) { return overrides->entity; });
        Node& overridesNode = node.add("overrides", Node::makeObject());
        for (const SceneOverrides* overrides : overridden)
        {
            std::vector<const SceneComponent*> sorted;
            for (const SceneComponent& component : overrides->components)
                sorted.push_back(&component);
            std::ranges::sort(sorted, {}, [](const SceneComponent* component) -> const std::string& { return component->type->name; });
            Node& entityOverrides = overridesNode.add(formatId(overrides->entity), Node::makeObject());
            for (const SceneComponent* component : sorted)
                entityOverrides.add(component->type->name, orderedFields(*component));
        }
    }

    if (!entity.scripts.empty())
    {
        Node& scripts = node.add("scripts", Node::makeArray());
        for (const SceneComponent& script : entity.scripts)
            scripts.push(Node::makeObject()).add(script.type->name, orderedFields(script));
    }
    return node;
}
}

namespace
{
// Reads a scene file's root node (parseScene); with `subtree` its ID may be zero (saveScene of an entity as 0).
auto readScene(Node& root, const reflect::TypeRegistry& types, bool subtree) -> std::expected<Scene, Error>
{
    static constexpr auto keys = std::to_array<std::string_view>({ "type", "id", "version", "types", "entities" });

    auto header = readHeader(root, sceneType, sceneVersion, keys, {}, subtree);
    if (!header)
        return std::unexpected{ header.error() };

    auto versions = readTypeTable(root, types, "the scene");
    if (!versions)
        return std::unexpected{ versions.error() };

    auto entityList = required(root, "entities", Node::Kind::Array, "the scene");
    if (!entityList)
        return std::unexpected{ entityList.error() };

    Scene scene{ .id = header->id };
    std::vector<const Node*> childLists; // Each entity's "children" node, for the lines of errors about them
    std::unordered_set<std::uint64_t> ids;
    for (const Node& node : (*entityList)->items)
    {
        auto entity = readEntity(node, types, *versions);
        if (!entity)
            return std::unexpected{ entity.error() };
        if (!ids.insert(entity->id).second)
            return makeError(ErrorCode::DuplicateEntity, std::format("the entity {} is listed twice", formatId(entity->id)), entity->line);
        childLists.push_back(node.find("children"));
        scene.entities.push_back(std::move(*entity));
    }

    if (auto checked = checkHierarchy(scene.entities, childLists); !checked)
        return std::unexpected{ checked.error() };

    std::ranges::sort(scene.entities, {}, &SceneEntity::id);
    return scene;
}

// The root node of the scene file of `scene` (writeScene).
auto sceneNode(const Scene& scene) -> Node
{
    std::map<std::string, std::uint32_t> typeVersions;
    for (const SceneEntity& entity : scene.entities)
        addTypeVersions(entity, typeVersions);

    Node root = writeHeader(sceneType, scene.id, sceneVersion);
    Node& table = root.add("types", Node::makeObject());
    for (const auto& [name, version] : typeVersions)
        table.add(name, Node::makeNumber(std::to_string(version)));

    std::vector<const SceneEntity*> sorted;
    for (const SceneEntity& entity : scene.entities)
        sorted.push_back(&entity);
    std::ranges::sort(sorted, {}, [](const SceneEntity* entity) { return entity->id; });

    Node& entities = root.add("entities", Node::makeArray());
    for (const SceneEntity* entity : sorted)
        entities.push(entityNode(*entity));
    return root;
}
}

auto parseScene(std::string_view text, const reflect::TypeRegistry& types) -> std::expected<Scene, Error>
{
    auto root = parseJson(text);
    if (!root)
        return std::unexpected{ root.error() };
    return readScene(*root, types, false);
}

auto writeScene(const Scene& scene) -> std::expected<std::string, Error>
{
    return writeJson(sceneNode(scene));
}

auto parseSubtrees(std::string_view text, const reflect::TypeRegistry& types) -> std::expected<std::vector<Scene>, Error>
{
    static constexpr auto keys = std::to_array<std::string_view>({ "type", "version", "subtrees" });

    auto root = parseJson(text);
    if (!root)
        return std::unexpected{ root.error() };
    if (auto checked = expectKind(*root, Node::Kind::Object, "the document"); !checked)
        return std::unexpected{ checked.error() };
    auto typeNode = required(*root, "type", Node::Kind::String, "the document");
    if (!typeNode)
        return std::unexpected{ typeNode.error() };
    if ((*typeNode)->text != subtreesType)
        return makeError(ErrorCode::WrongType, std::format("the document is a '{}', not a '{}'", (*typeNode)->text, subtreesType), (*typeNode)->line);
    auto versionNode = required(*root, "version", Node::Kind::Number, "the document");
    if (!versionNode)
        return std::unexpected{ versionNode.error() };
    auto version = parseVersion(**versionNode, "\"version\"");
    if (!version)
        return std::unexpected{ version.error() };
    if (*version > subtreesVersion)
        return makeError(ErrorCode::UnsupportedVersion, std::format("version {} of the subtrees is newer than {}", *version, subtreesVersion), (*versionNode)->line);
    if (auto checked = checkKeys(*root, keys, "the subtrees"); !checked)
        return std::unexpected{ checked.error() };
    if (auto list = required(*root, "subtrees", Node::Kind::Array, "the document"); !list)
        return std::unexpected{ list.error() };

    std::vector<Scene> subtrees;
    for (Node& node : root->find("subtrees")->items)
    {
        auto subtree = readScene(node, types, true);
        if (!subtree)
            return std::unexpected{ std::move(subtree.error()) };
        if (auto found = findRoot(*subtree); !found)
            return std::unexpected{ std::move(found.error()) };
        subtrees.push_back(std::move(*subtree));
    }
    return subtrees;
}

auto writeSubtrees(std::span<const Scene> subtrees) -> std::string
{
    Node root = Node::makeObject();
    root.add("type", Node::makeString(std::string{ subtreesType }));
    root.add("version", Node::makeNumber(std::to_string(subtreesVersion)));
    Node& list = root.add("subtrees", Node::makeArray());
    for (const Scene& subtree : subtrees)
        list.push(sceneNode(subtree));
    return detail::uncheckedJson(root);
}

auto saveScene(world::Registry& registry, const reflect::TypeRegistry& types, std::uint64_t id) -> std::expected<Scene, Error>
{
    const auto stored = storedComponents(types);
    Scene scene{ .id = id };
    for (const auto handle : registry.view<StableId>())
    {
        const world::Entity entity{ handle };
        if (registry.has<InstanceMember>(entity))
            continue;
        auto saved = saveEntity(registry, types, stored, entity);
        if (!saved)
            return std::unexpected{ std::move(saved.error()) };
        scene.entities.push_back(std::move(*saved));
    }
    std::ranges::sort(scene.entities, {}, &SceneEntity::id);
    return scene;
}

auto saveScene(world::Registry& registry, const reflect::TypeRegistry& types, world::Entity root, std::uint64_t id) -> std::expected<Scene, Error>
{
    if (!registry.valid(root))
        return makeError(ErrorCode::MissingEntity, "the root of the subtree is not an entity of the world");
    if (registry.has<InstanceMember>(root))
    {
        return makeError(ErrorCode::InvalidData,
            std::format("{} belongs to a scene instance; capture its holder instead", formatId(registry.get<StableId>(root).value)));
    }

    const auto stored = storedComponents(types);
    Scene scene{ .id = id };
    std::vector<world::Entity> pending{ root };
    while (!pending.empty())
    {
        const world::Entity entity = pending.back();
        pending.pop_back();
        auto saved = saveEntity(registry, types, stored, entity);
        if (!saved)
            return std::unexpected{ std::move(saved.error()) };
        scene.entities.push_back(std::move(*saved));

        // An instance's entities are left out, and so are theirs: all of them are instance members
        for (world::Entity child = registry.get<Children>(entity).first; child; child = registry.get<Siblings>(child).next)
        {
            if (!registry.has<InstanceMember>(child))
                pending.push_back(child);
        }
    }
    std::ranges::sort(scene.entities, {}, &SceneEntity::id);
    return scene;
}

auto renameSubtrees(std::span<const Scene> subtrees, const world::Registry& registry, EntityIds ids) -> std::vector<Scene>
{
    std::vector<Scene> renamed{ subtrees.begin(), subtrees.end() };
    if (ids == EntityIds::Keep)
        return renamed;

    // The kept IDs first, so no new one takes them
    IdMap newIds;
    std::unordered_set<std::uint64_t> taken;
    if (ids == EntityIds::NewIfUsed)
    {
        for (const Scene& subtree : subtrees)
        {
            for (const SceneEntity& entity : subtree.entities)
            {
                if (!registry.find(StableId{ entity.id }) && taken.insert(entity.id).second)
                    newIds.emplace(entity.id, entity.id);
            }
        }
    }
    for (const Scene& subtree : subtrees)
    {
        for (const SceneEntity& entity : subtree.entities)
        {
            if (newIds.contains(entity.id))
                continue;
            std::uint64_t id = 0;
            while (id == 0 || taken.contains(id) || registry.find(StableId{ id }))
                id = randomId();
            taken.insert(id);
            newIds.emplace(entity.id, id);
        }
    }

    // The ID a reference's entity gets: its new one, or for a member of an instance held in the subtrees, the one its
    // copy derives from its holder's (whose own may be that of a nested holder); the reference stays for any other
    const auto newIdOf = [&](this const auto& self, std::uint64_t id) -> std::optional<std::uint64_t> {
        if (const auto found = newIds.find(id); found != newIds.end())
            return found->second;
        const world::Entity entity = registry.find(StableId{ id });
        if (!entity || !registry.has<InstanceMember>(entity))
            return std::nullopt;
        const InstanceMember& member = registry.get<InstanceMember>(entity);
        const auto holder = self(member.holder);
        return holder ? std::optional{ deriveEntityId(*holder, member.localId) } : std::nullopt;
    };
    const auto map = [&](std::uint64_t id) { return newIdOf(id).value_or(id); };

    for (Scene& subtree : renamed)
    {
        for (SceneEntity& entity : subtree.entities)
        {
            entity.id = newIds.at(entity.id);
            for (std::uint64_t& child : entity.children)
            {
                if (const auto found = newIds.find(child); found != newIds.end())
                    child = found->second;
            }
            for (SceneComponent& component : entity.components)
                remapReferences(component, map);
            for (SceneComponent& script : entity.scripts)
                remapReferences(script, map);
            for (SceneOverrides& overrides : entity.overrides)
            {
                for (SceneComponent& component : overrides.components)
                    remapReferences(component, map);
            }
        }
        std::ranges::sort(subtree.entities, {}, &SceneEntity::id);
    }
    return renamed;
}

auto instantiate(world::Registry& registry, const reflect::TypeRegistry& types, const Scene& scene, const PrepareComponent& prepare)
    -> std::expected<void, Error>
{
    Instantiator instantiator{ registry, types, prepare };
    if (auto placed = instantiator.place(scene, world::Entity{}); !placed)
    {
        instantiator.rollback();
        return std::unexpected{ std::move(placed.error()) };
    }
    return {};
}

auto instantiate(world::Registry& registry, const reflect::TypeRegistry& types, const Scene& subtree, world::Entity parent, std::size_t index,
    EntityIds ids, const PrepareComponent& prepare) -> std::expected<world::Entity, Error>
{
    if (parent && !registry.valid(parent))
        return makeError(ErrorCode::MissingEntity, "the parent of the subtree is not an entity of the world");
    if (parent && registry.has<InstanceMember>(parent))
    {
        return makeError(ErrorCode::InvalidData,
            std::format("{} belongs to a scene instance; it cannot get children of its own", formatId(registry.get<StableId>(parent).value)));
    }

    const std::optional<Scene> renamed = ids != EntityIds::Keep ? std::optional{ std::move(renameSubtrees(std::span{ &subtree, 1 }, registry, ids).front()) } : std::nullopt;
    const Scene& placed = renamed ? *renamed : subtree;
    auto rootId = findRoot(placed);
    if (!rootId)
        return std::unexpected{ std::move(rootId.error()) };

    Instantiator instantiator{ registry, types, prepare };
    if (auto created = instantiator.place(placed, world::Entity{}); !created)
    {
        instantiator.rollback();
        return std::unexpected{ std::move(created.error()) };
    }

    const world::Entity root = registry.find(StableId{ *rootId });
    if (parent)
        std::ignore = registry.insertChild(parent, root, index);
    return root;
}

auto instantiate(world::Registry& registry, const reflect::TypeRegistry& types, const assets::AssetRef<Scene>& scene,
    world::Entity parent, const PrepareComponent& prepare, std::uint64_t holderId) -> std::expected<world::Entity, Error>
{
    const bool pending = scene.slot() && scene.state() == assets::AssetState::Pending;
    if (!scene && !pending)
        return makeError(ErrorCode::MissingScene, std::format("the scene {} is not loaded", formatId(scene.id().value)));

    const world::Entity holder = registry.createWithId(holderId != 0 ? holderId : registry.unusedId());
    if (!holder)
        return makeError(ErrorCode::DuplicateEntity, std::format("the holder's ID {} is already in use", formatId(holderId)));
    registry.add<SceneInstance>(holder, SceneInstance{ scene });
    if (parent)
        std::ignore = registry.addChild(parent, holder);
    if (pending)
    {
        registry.add<PendingInstance>(holder);
        return holder;
    }

    Instantiator instantiator{ registry, types, prepare };
    if (auto placed = instantiator.place(*scene, holder); !placed)
    {
        instantiator.rollback();
        registry.destroy(holder);
        return std::unexpected{ std::move(placed.error()) };
    }
    return holder;
}

auto placePendingInstances(world::Registry& registry, const reflect::TypeRegistry& types, const PrepareComponent& prepare) -> std::size_t
{
    // Collected first: placing adds and removes components, and may mark the holders it creates
    std::vector<world::Entity> ready;
    for (const auto handle : registry.view<PendingInstance>())
    {
        const world::Entity holder{ handle };
        if (!registry.has<SceneInstance>(holder) || registry.get<SceneInstance>(holder).scene.state() != assets::AssetState::Pending)
            ready.push_back(holder);
    }

    std::size_t placed = 0;
    for (const world::Entity holder : ready)
    {
        registry.remove<PendingInstance>(holder);
        if (!registry.has<SceneInstance>(holder))
            continue; // Unpacked meanwhile: nothing to place
        // A copy: placing the instance adds SceneInstance components, which may move this one
        const assets::AssetRef<Scene> scene = registry.get<SceneInstance>(holder).scene;
        const std::uint64_t holderId = registry.get<StableId>(holder).value;
        if (!scene)
        {
            const auto& slot = scene.slot();
            log::warn("The scene {} of entity {} did not load{}{}; the instance stays empty", formatId(scene.id().value), formatId(holderId),
                slot && !slot->message.empty() ? ": " : "", slot ? slot->message : std::string{});
            continue;
        }
        Instantiator instantiator{ registry, types, prepare };
        if (auto created = instantiator.place(*scene, holder); !created)
        {
            instantiator.rollback();
            log::warn("Cannot create the entities of scene {} on entity {}; the instance stays empty: {}", formatId(scene.id().value), formatId(holderId),
                describe(created.error()));
            continue;
        }
        // A world that began computed its static global transforms then: the TransformSystem computes the new subtree's
        registry.markStaticDirty(holder);
        ++placed;
    }
    return placed;
}
}
