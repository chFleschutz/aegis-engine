export module aegis.world:types;

import std;
import aegis.assets.data;
import aegis.reflect;
import :registry;
import :render_components;

// The save-file names of PostProcess's tone mapping
export template<>
struct aegis::reflect::EnumNames<aegis::ToneMapping>
{
    static constexpr auto values = std::to_array<std::pair<std::string_view, aegis::ToneMapping>>({
        { "Reinhard", aegis::ToneMapping::Reinhard },
        { "Aces", aegis::ToneMapping::Aces },
    });
};

// The save-file names of PostProcess's exposure mode
export template<>
struct aegis::reflect::EnumNames<aegis::ExposureMode>
{
    static constexpr auto values = std::to_array<std::pair<std::string_view, aegis::ExposureMode>>({
        { "Manual", aegis::ExposureMode::Manual },
        { "Auto", aegis::ExposureMode::Auto },
    });
};

// The save-file names of Billboard's facing
export template<>
struct aegis::reflect::EnumNames<aegis::BillboardFacing>
{
    static constexpr auto values = std::to_array<std::pair<std::string_view, aegis::BillboardFacing>>({
        { "Camera", aegis::BillboardFacing::Camera },
        { "Axis", aegis::BillboardFacing::Axis },
    });
};

// The save-file names of Billboard's blend
export template<>
struct aegis::reflect::EnumNames<aegis::SpriteBlend>
{
    static constexpr auto values = std::to_array<std::pair<std::string_view, aegis::SpriteBlend>>({
        { "Alpha", aegis::SpriteBlend::Alpha },
        { "Additive", aegis::SpriteBlend::Additive },
        { "Premultiplied", aegis::SpriteBlend::Premultiplied },
    });
};

// An entity reference field holds the StableId value of the entity it names
export template<>
struct aegis::reflect::EntityFieldTraits<aegis::EntityRef>
{
    static auto id(const aegis::EntityRef& ref) -> std::uint64_t { return ref.id.value; }
    static auto make(std::uint64_t id) -> aegis::EntityRef { return aegis::EntityRef{ aegis::StableId{ id } }; }
};

export namespace aegis::world
{
/// @brief Reaches a registered component on an entity without naming its type, for code that works only
///        through the type registry (the scene serializer, the editor). registerComponent attaches it to the type.
/// @note A tag (an empty type) has no storage: find's pointer is to a shared dummy, and it has no fields.
struct ComponentStorage
{
    /// @brief Acts on the entity's component of the type (see changed)
    using Hook = std::function<void(Registry&, Entity)>;

    /// @brief The entity's component, or null if it has none
    std::function<void*(Registry&, Entity)> find;
    /// @brief Gives the entity 'value' (an instance of the type, moved from), replacing the component it has.
    ///        Build the value first: observers of the component's construction (the draw batches) see it as it
    ///        is added.
    std::function<void(Registry&, Entity, void* value)> add;
    /// @brief Removes the entity's component. False (and nothing removed) if it has none or the type is required
    ///        (reflect::TypeMeta::required, read when it is called).
    std::function<bool(Registry&, Entity)> remove;
    /// @brief Call it after writing the entity's component through find's pointer, which entt cannot observe. It
    ///        keeps the type's rule for such writes in one place: a static entity's Transform marks it static-dirty
    ///        (the TransformSystem would see the write by itself too), a MeshRenderer tags its entity with RenderDirtyTag.
    ///        Does nothing for the other types.
    Hook changed;
    /// @brief The first entity that has one (a null Entity if none does)
    std::function<Entity(Registry&)> first;
    /// @brief A world holds one at most (the sky, the main camera): instantiating a scene into a world that
    ///        already has one drops the scene's with a warning, so the world's first wins
    bool singleton{ false };
};

/// @brief What ComponentStorage::changed does for T
template<typename T>
auto changedHook() -> ComponentStorage::Hook
{
    if constexpr (std::same_as<T, Transform>)
    {
        return [](Registry& registry, Entity entity) {
            if (!registry.has<DynamicTag>(entity))
                registry.markStaticDirty(entity);
        };
    }
    else if constexpr (std::same_as<T, MeshRenderer>)
    {
        // The instance bridge reads the entity's mesh and material again
        return [](Registry& registry, Entity entity) {
            if (!registry.has<RenderDirtyTag>(entity))
                registry.add<RenderDirtyTag>(entity);
        };
    }
    else
    {
        return [](Registry&, Entity) {};
    }
}

/// @brief The ComponentStorage of T, registered as 'type' (whose metadata says whether it is required)
template<typename T>
auto componentStorage(const reflect::TypeInfo& type) -> ComponentStorage
{
    ComponentStorage storage;
    if constexpr (TagComponent<T>)
    {
        static T tag{};
        storage.find = [](Registry& registry, Entity entity) -> void* { return registry.has<T>(entity) ? &tag : nullptr; };
        storage.add = [](Registry& registry, Entity entity, void*) {
            if (!registry.has<T>(entity))
                registry.add<T>(entity);
        };
    }
    else
    {
        storage.find = [](Registry& registry, Entity entity) -> void* { return registry.has<T>(entity) ? &registry.get<T>(entity) : nullptr; };
        storage.add = [](Registry& registry, Entity entity, void* value) {
            auto& component = *static_cast<T*>(value);
            if (registry.has<T>(entity))
                registry.get<T>(entity) = std::move(component);
            else
                registry.add<T>(entity, std::move(component));
        };
    }

    if constexpr (EntityComponent<T>)
    {
        storage.remove = [](Registry&, Entity) { return false; };
    }
    else
    {
        // The type's address is stable for its registry's lifetime; required() may come after the attach
        storage.remove = [&type](Registry& registry, Entity entity) {
            if (type.meta.required || !registry.has<T>(entity))
                return false;
            registry.remove<T>(entity);
            return true;
        };
    }
    storage.changed = changedHook<T>();
    storage.first = [](Registry& registry) { return registry.first<T>(); };
    return storage;
}

/// @brief Registers T as a component named `name` (see reflect::TypeRegistry::component) and attaches its
///        ComponentStorage, so a scene file can save and load it. T declares its persistent fields with
///        AEGIS_FIELD (aegis/reflect/field.h), or add them to the builder it returns, like the editor metadata
///        (required() for one the editor must not remove). A game registers its own components the same way, and the
///        editor's inspector and Add menu list them with no editor code.
template<typename T>
[[nodiscard]] auto registerComponent(reflect::TypeRegistry& types, std::string_view name) -> std::expected<reflect::TypeBuilder<T>, reflect::Error>
{
    auto builder = types.component<T>(name);
    if (builder)
    {
        builder->attach(componentStorage<T>(builder->info()));
        if constexpr (EntityComponent<T>)
            builder->required();
    }
    return builder;
}

/// @brief Like registerComponent, for a component a world holds one of at most (ComponentStorage::singleton)
template<typename T>
[[nodiscard]] auto registerSingleton(reflect::TypeRegistry& types, std::string_view name) -> std::expected<reflect::TypeBuilder<T>, reflect::Error>
{
    auto builder = registerComponent<T>(types, name);
    if (builder)
    {
        auto storage = componentStorage<T>(builder->info());
        storage.singleton = true;
        builder->attach(std::move(storage));
    }
    return builder;
}

/// @brief Registers the built-in components a scene file holds, under their C++ names, with their editor metadata
/// @note Not registered, because the file holds them another way or they are rebuilt at run time: Name and
///       StableId (an entity's "name" and "id"), Parent, Siblings and Children (its "children"),
///       GlobalTransform, ComputedTransform, StaticDirtyTag and RenderDirtyTag (the TransformSystem's), CameraMatrices
///       (computed by the CameraSystem), and Scripts (scripts are registered types of their own).
auto registerComponents(reflect::TypeRegistry& types) -> std::expected<void, reflect::Error>;
}
