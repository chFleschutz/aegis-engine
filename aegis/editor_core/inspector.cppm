module;

#include "aegis/core/flags.h"

export module aegis.editor.core:inspector;
import std;
import aegis.reflect;
import aegis.world;

export namespace aegis::editor
{
/// @brief A registered component an entity has: its type and its address (see world::ComponentStorage::find).
struct ComponentSection
{
    const reflect::TypeInfo* type{ nullptr };
    void* object{ nullptr };
};

/// @brief The registered components 'entity' has, the required ones (Transform) first, the others in registration
///        order. Types registered without a ComponentStorage and scripts are left out.
[[nodiscard]] auto componentSections(const reflect::TypeRegistry& types, world::Registry& registry, world::Entity entity)
    -> std::vector<ComponentSection>;

/// @brief The registered components every one of 'entities' has, in the order of the first one's componentSections
///        (the active entity's): what the inspector shows for a selection. Empty for no entities.
[[nodiscard]] auto sharedComponents(const reflect::TypeRegistry& types, world::Registry& registry, std::span<const world::Entity> entities)
    -> std::vector<const reflect::TypeInfo*>;

/// @brief Elements of a field's value, as flags: element i of a Vec2/3/4 is vectorElement(i) (X is element 0), and a
///        value of any other kind (a Quat as a whole) is X. Which elements differ between objects (MixedField), or which
///        an edit wrote (All for the whole value).
enum class VectorElements : std::uint8_t
{
    None = 0,
    X = 1 << 0,
    Y = 1 << 1,
    Z = 1 << 2,
    W = 1 << 3,
    All = 0xff,
};
AEGIS_FLAGS(VectorElements)

/// @brief Element 'index' of a vector (0 for X).
[[nodiscard]] constexpr auto vectorElement(int index) -> VectorElements
{
    return static_cast<VectorElements>(1u << static_cast<unsigned>(index));
}

/// @brief A field whose value differs between objects, and where.
struct MixedField
{
    std::string field;
    VectorElements elements{ VectorElements::None };
};

/// @brief Which elements of 'a' and 'b' differ.
[[nodiscard]] auto differingElements(const reflect::Value& a, const reflect::Value& b) -> VectorElements;

/// @brief 'base' with the 'elements' of 'source', a vector of the same kind; 'source' for a value of another kind.
[[nodiscard]] auto replaceElements(const reflect::Value& base, const reflect::Value& source, VectorElements elements) -> reflect::Value;

/// @brief The fields of 'type' whose values differ between 'objects' (instances of it), in registration order:
///        the inspector shows them as mixed. None for fewer than two objects.
[[nodiscard]] auto mixedFields(const reflect::TypeInfo& type, std::span<const void* const> objects) -> std::vector<MixedField>;

/// @brief The fields of 'type' that are inactive (reflect::TypeInfo::isActive) on any of 'objects' (instances of it),
///        in registration order: the inspector draws a field's row only when it is active on every edited object.
[[nodiscard]] auto inactiveFields(const reflect::TypeInfo& type, std::span<const void* const> objects) -> std::vector<std::string>;

/// @brief The components the Add menu offers for 'entity': the registered ones it does not have that can be
///        created, except required ones, a holder's link to its scene (isInstanceLink) and singletons another entity
///        already has. Sorted by category, then name.
[[nodiscard]] auto addableComponents(const reflect::TypeRegistry& types, world::Registry& registry, world::Entity entity)
    -> std::vector<const reflect::TypeInfo*>;

/// @brief The components the Add menu offers for several entities: those of addableComponents that some of
///        'entities' lacks; a singleton only for a single entity.
[[nodiscard]] auto addableComponents(const reflect::TypeRegistry& types, world::Registry& registry, std::span<const world::Entity> entities)
    -> std::vector<const reflect::TypeInfo*>;

/// @brief The components the Create menu offers for a new entity: those of addableComponents, for an entity that has none.
[[nodiscard]] auto creatableComponents(const reflect::TypeRegistry& types, world::Registry& registry)
    -> std::vector<const reflect::TypeInfo*>;

/// @brief The scripts the Add menu offers: every registered script, sorted by category, then name.
[[nodiscard]] auto scriptTypes(const reflect::TypeRegistry& types) -> std::vector<const reflect::TypeInfo*>;

/// @brief The types of 'types' (in their order) whose display name, registered name or category holds 'filter',
///        ignoring case: what the Add menu lists while a search is typed. All of them for an empty 'filter'.
[[nodiscard]] auto filterTypes(std::span<const reflect::TypeInfo* const> types, std::string_view filter) -> std::vector<const reflect::TypeInfo*>;

/// @brief Gives 'entity' a default instance of the component 'type'.
/// @return WrongCategory for a type without a ComponentStorage, NotConstructible for one that cannot be created
[[nodiscard]] auto addComponent(const reflect::TypeInfo& type, world::Registry& registry, world::Entity entity)
    -> std::expected<void, reflect::Error>;

/// @brief Removes the entity's component 'type'. False (and nothing removed) if it has none, the type is required or
///        has no ComponentStorage.
auto removeComponent(const reflect::TypeInfo& type, world::Registry& registry, world::Entity entity) -> bool;

/// @brief A field's value, by the field's name.
struct FieldValue
{
    std::string field;
    reflect::Value value;
};

/// @brief The values of a component's or script's registered fields, in registration order.
using FieldValues = std::vector<FieldValue>;

/// @brief Finishes a written component before its change hook runs: the asset library loads a new asset reference
///        there (AssetLibrary::resolve).
using PrepareField = std::function<void(const reflect::TypeInfo& type, void* object)>;

/// @brief Writes 'value' to 'field' of 'object', the entity's component or script of 'type', runs 'prepare' on it,
///        then the component's change hook (world::ComponentStorage::changed), so the edit keeps the type's rules
///        (docs/adr/0002-static-dynamic-hybrid.md).
/// @return The setter's error (a value of the wrong kind); nothing is written then
[[nodiscard]] auto setField(const reflect::TypeInfo& type, const reflect::FieldInfo& field, world::Registry& registry,
    world::Entity entity, void* object, const reflect::Value& value, const PrepareField& prepare = {}) -> std::expected<void, reflect::Error>;

/// @brief Writes 'values' to the fields of 'object', the entity's component or script of 'type', runs 'prepare' on it,
///        then the component's change hook, like setField: the one way the editor writes a component it did not just
///        create (docs/adr/0002-static-dynamic-hybrid.md).
/// @return UnknownField for a value of no registered field, or a setter's error; the fields before it are written
///         then, and neither 'prepare' nor the hook runs
[[nodiscard]] auto writeComponent(const reflect::TypeInfo& type, world::Registry& registry, world::Entity entity, void* object,
    const FieldValues& values, const PrepareField& prepare = {}) -> std::expected<void, reflect::Error>;
}
