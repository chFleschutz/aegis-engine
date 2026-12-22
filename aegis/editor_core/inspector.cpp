module;
// aegis.world exports EnTT, which hides these from its importers with Clang (AGENTS.md, "import std")
#include <concepts>
#include <string_view>
#include <type_traits>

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

// The components a menu offers, sorted by category, then name: not the required ones, a holder's link to its scene, the
// types without a constructor, the singletons another entity has, and (with 'entities') the ones all of them have and the
// singletons for several.
auto addable(const reflect::TypeRegistry& types, world::Registry& registry, std::span<const world::Entity> entities)
    -> std::vector<const reflect::TypeInfo*>
{
    std::vector<const reflect::TypeInfo*> result;
    for (const auto* type : types.types())
    {
        const auto* storage = type->attachment<world::ComponentStorage>();
        if (type->category != reflect::TypeCategory::Component || !storage || type->meta.required || isInstanceLink(*type) || !type->construct)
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

// The elements of the vectors 'a' and 'b' that differ.
template<class Vector>
auto differingVectorElements(const Vector& a, const Vector& b) -> VectorElements
{
    VectorElements elements{ VectorElements::None };
    for (std::size_t i = 0; i < Vector::componentCount; ++i)
    {
        if (a[i] != b[i])
            elements |= vectorElement(static_cast<int>(i));
    }
    return elements;
}

// 'base' with the 'elements' of 'source'.
template<class Vector>
auto replaceVectorElements(Vector base, const Vector& source, VectorElements elements) -> Vector
{
    for (std::size_t i = 0; i < Vector::componentCount; ++i)
    {
        if (core::hasFlag(elements, vectorElement(static_cast<int>(i))))
            base[i] = source[i];
    }
    return base;
}
}

auto differingElements(const reflect::Value& a, const reflect::Value& b) -> VectorElements
{
    return std::visit(
        [&b](const auto& left) -> VectorElements {
            using T = std::decay_t<decltype(left)>;
            if constexpr (std::same_as<T, math::Float2> || std::same_as<T, math::Float3> || std::same_as<T, math::Float4>)
            {
                if (const auto* right = std::get_if<T>(&b))
                    return differingVectorElements(left, *right);
            }
            else
            {
                if (const auto* right = std::get_if<T>(&b); right && left == *right)
                    return VectorElements::None;
            }
            return VectorElements::X;
        },
        a);
}

auto replaceElements(const reflect::Value& base, const reflect::Value& source, VectorElements elements) -> reflect::Value
{
    return std::visit(
        [&source, elements](const auto& left) -> reflect::Value {
            using T = std::decay_t<decltype(left)>;
            if constexpr (std::same_as<T, math::Float2> || std::same_as<T, math::Float3> || std::same_as<T, math::Float4>)
            {
                if (const auto* right = std::get_if<T>(&source))
                    return reflect::Value{ replaceVectorElements(left, *right, elements) };
            }
            return source;
        },
        base);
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
        VectorElements elements{ VectorElements::None };
        for (const void* object : objects.subspan(1))
            elements |= differingElements(reference, field.getter(object));
        if (elements != VectorElements::None)
            mixed.push_back({ .field = field.name, .elements = elements });
    }
    return mixed;
}

auto inactiveFields(const reflect::TypeInfo& type, std::span<const void* const> objects) -> std::vector<std::string>
{
    std::vector<std::string> inactive;
    for (const auto& field : type.fields)
    {
        if (std::ranges::any_of(objects, [&](const void* object) { return !type.isActive(object, field); }))
            inactive.push_back(field.name);
    }
    return inactive;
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
