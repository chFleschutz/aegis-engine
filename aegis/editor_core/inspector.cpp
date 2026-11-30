module;
// aegis.world exports EnTT, which hides these from its importers with Clang (AGENTS.md, "import std")
#include <string_view>

module aegis.editor.core;
import std;
import aegis.core;
import aegis.reflect;
import aegis.world;

namespace aegis::editor
{
namespace
{
auto byCategoryThenName(const reflect::TypeInfo* a, const reflect::TypeInfo* b) -> bool
{
    return std::tuple{ std::string_view{ a->meta.category }, a->displayName() } < std::tuple{ std::string_view{ b->meta.category }, b->displayName() };
}

// The components a menu offers, sorted by category, then name: not the required ones, the types without a constructor,
// the singletons another entity has, and (with 'entity') the ones it has.
auto addable(const reflect::TypeRegistry& types, world::Registry& registry, world::Entity entity)
    -> std::vector<const reflect::TypeInfo*>
{
    std::vector<const reflect::TypeInfo*> result;
    for (const auto* type : types.types())
    {
        const auto* storage = type->attachment<world::ComponentStorage>();
        if (type->category != reflect::TypeCategory::Component || !storage || type->meta.required || !type->construct)
            continue;
        if (entity && storage->find(registry, entity))
            continue;
        if (storage->singleton && storage->first(registry))
            continue;
        result.push_back(type);
    }
    std::ranges::stable_sort(result, byCategoryThenName);
    return result;
}
}

auto componentSections(const reflect::TypeRegistry& types, world::Registry& registry, world::Entity entity)
    -> std::vector<ComponentSection>
{
    std::vector<ComponentSection> sections;
    for (const auto* type : types.types())
    {
        const auto* storage = type->attachment<world::ComponentStorage>();
        if (type->category != reflect::TypeCategory::Component || !storage)
            continue;
        if (void* object = storage->find(registry, entity))
            sections.push_back({ .type = type, .object = object });
    }
    std::ranges::stable_partition(sections, [](const ComponentSection& section) { return section.type->meta.required; });
    return sections;
}

auto addableComponents(const reflect::TypeRegistry& types, world::Registry& registry, world::Entity entity)
    -> std::vector<const reflect::TypeInfo*>
{
    return addable(types, registry, entity);
}

auto creatableComponents(const reflect::TypeRegistry& types, world::Registry& registry)
    -> std::vector<const reflect::TypeInfo*>
{
    return addable(types, registry, {});
}

auto scriptTypes(const reflect::TypeRegistry& types) -> std::vector<const reflect::TypeInfo*>
{
    std::vector<const reflect::TypeInfo*> scripts;
    for (const auto* type : types.types())
    {
        if (type->category == reflect::TypeCategory::Script)
            scripts.push_back(type);
    }
    std::ranges::stable_sort(scripts, byCategoryThenName);
    return scripts;
}

auto filterTypes(std::span<const reflect::TypeInfo* const> types, std::string_view filter) -> std::vector<const reflect::TypeInfo*>
{
    std::vector<const reflect::TypeInfo*> matches;
    for (const auto* type : types)
    {
        if (core::containsIgnoringCase(type->displayName(), filter) || core::containsIgnoringCase(type->name, filter) || core::containsIgnoringCase(type->meta.category, filter))
            matches.push_back(type);
    }
    return matches;
}

auto addComponent(const reflect::TypeInfo& type, world::Registry& registry, world::Entity entity)
    -> std::expected<void, reflect::Error>
{
    const auto* storage = type.attachment<world::ComponentStorage>();
    if (type.category != reflect::TypeCategory::Component || !storage)
        return reflect::makeError(reflect::ErrorCode::WrongCategory, std::format("'{}' is not a component with storage", type.name));
    auto instance = type.create();
    if (!instance)
        return std::unexpected{ instance.error() };
    storage->add(registry, entity, instance->get());
    return {};
}

auto removeComponent(const reflect::TypeInfo& type, world::Registry& registry, world::Entity entity) -> bool
{
    const auto* storage = type.attachment<world::ComponentStorage>();
    return storage && storage->remove(registry, entity);
}

auto setField(const reflect::TypeInfo& type, const reflect::FieldInfo& field, world::Registry& registry,
    world::Entity entity, void* object, const reflect::Value& value, const PrepareField& prepare) -> std::expected<void, reflect::Error>
{
    if (auto written = field.setter(object, value); !written)
        return written;
    if (prepare)
        prepare(type, object);
    if (const auto* storage = type.attachment<world::ComponentStorage>())
        storage->changed(registry, entity);
    return {};
}

auto writeComponent(const reflect::TypeInfo& type, world::Registry& registry, world::Entity entity, void* object,
    const FieldValues& values, const PrepareField& prepare) -> std::expected<void, reflect::Error>
{
    for (const auto& [name, value] : values)
    {
        const auto* field = type.findField(name);
        if (!field)
            return reflect::makeError(reflect::ErrorCode::UnknownField, std::format("'{}' has no field '{}'", type.name, name));
        if (auto written = field->setter(object, value); !written)
            return written;
    }
    if (prepare)
        prepare(type, object);
    if (const auto* storage = type.attachment<world::ComponentStorage>())
        storage->changed(registry, entity);
    return {};
}
}
