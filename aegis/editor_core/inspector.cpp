module;
// aegis.world exports EnTT, which hides these from its importers with Clang (AGENTS.md, "import std")
#include <string_view>

module aegis.editor.core;
import std;
import aegis.core;
import aegis.math;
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
// the singletons another entity has, and (with 'entities') the ones all of them have and the singletons for several.
auto addable(const reflect::TypeRegistry& types, world::Registry& registry, std::span<const world::Entity> entities)
    -> std::vector<const reflect::TypeInfo*>
{
    std::vector<const reflect::TypeInfo*> result;
    for (const auto* type : types.types())
    {
        const auto* storage = type->attachment<world::ComponentStorage>();
        if (type->category != reflect::TypeCategory::Component || !storage || type->meta.required || !type->construct)
            continue;
        if (!entities.empty() && std::ranges::all_of(entities, [&](world::Entity entity) { return storage->find(registry, entity) != nullptr; }))
            continue;
        if (storage->singleton && (entities.size() > 1 || storage->first(registry)))
            continue;
        result.push_back(type);
    }
    std::ranges::stable_sort(result, byCategoryThenName);
    return result;
}

// The elements of 'a' and 'b' that differ (see MixedElements).
template<class Vector>
auto differingElements(const Vector& a, const Vector& b, int count) -> MixedElements
{
    MixedElements elements{ 0 };
    for (int i = 0; i < count; ++i)
    {
        if (a[i] != b[i])
            elements = static_cast<MixedElements>(elements | (1u << i));
    }
    return elements;
}

auto differingElements(const reflect::Value& a, const reflect::Value& b) -> MixedElements
{
    if (const auto* a2 = std::get_if<math::Float2>(&a); a2 && std::holds_alternative<math::Float2>(b))
        return differingElements(*a2, std::get<math::Float2>(b), 2);
    if (const auto* a3 = std::get_if<math::Float3>(&a); a3 && std::holds_alternative<math::Float3>(b))
        return differingElements(*a3, std::get<math::Float3>(b), 3);
    if (const auto* a4 = std::get_if<math::Float4>(&a); a4 && std::holds_alternative<math::Float4>(b))
        return differingElements(*a4, std::get<math::Float4>(b), 4);
    return a == b ? MixedElements{ 0 } : MixedElements{ 1 };
}
}

auto sharedComponents(const reflect::TypeRegistry& types, world::Registry& registry, std::span<const world::Entity> entities)
    -> std::vector<const reflect::TypeInfo*>
{
    std::vector<const reflect::TypeInfo*> shared;
    if (entities.empty())
        return shared;
    for (const auto& section : componentSections(types, registry, entities.front()))
    {
        const auto* storage = section.type->attachment<world::ComponentStorage>();
        if (std::ranges::all_of(entities.subspan(1), [&](world::Entity entity) { return storage->find(registry, entity) != nullptr; }))
            shared.push_back(section.type);
    }
    return shared;
}

auto mixedFields(const reflect::TypeInfo& type, std::span<const void* const> objects) -> std::vector<MixedField>
{
    std::vector<MixedField> mixed;
    if (objects.size() < 2)
        return mixed;
    for (const auto& field : type.fields)
    {
        const auto reference = field.getter(objects.front());
        MixedElements elements{ 0 };
        for (const void* object : objects.subspan(1))
            elements = static_cast<MixedElements>(elements | differingElements(reference, field.getter(object)));
        if (elements != 0)
            mixed.push_back({ .field = field.name, .elements = elements });
    }
    return mixed;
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
    return addable(types, registry, std::span{ &entity, 1 });
}

auto addableComponents(const reflect::TypeRegistry& types, world::Registry& registry, std::span<const world::Entity> entities)
    -> std::vector<const reflect::TypeInfo*>
{
    return addable(types, registry, entities);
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
