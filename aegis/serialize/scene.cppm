export module aegis.serialize:scene;
import std;
import aegis.assets.data;
import aegis.reflect;
import aegis.world;
import :error;

// Scene files (docs/asset-system.md, "Scene files"):
//
//     {
//       "type": "Scene",
//       "id": "9d41c7e0a25b6f18",
//       "version": 1,
//       "types": { "PointLight": 1, "Rotator": 2, "Transform": 1 },
//       "entities": [
//         {
//           "id": "1c5e09b7f3a8d264",
//           "name": "Lamp",
//           "children": ["7a21e4c90d3b5f86"],
//           "components": {
//             "PointLight": { "color": [1, 0.5, 0], "intensity": 200 },
//             "Transform": { "location": [0, 0, 1.5], "rotation": [0, 0, 0, 1], "scale": [1, 1, 1] }
//           },
//           "scripts": [{ "Rotator": { "speed": 1 } }]
//         },
//         {
//           "id": "3b0f5e2a9c1d4e77",
//           "name": "Lamp Prefab",
//           "children": [],
//           "components": { "SceneInstance": { "scene": "5d2c8e41a7f09b36" }, "Transform": { ... } },
//           "overrides": { "7a21e4c90d3b5f86": { "PointLight": { "intensity": 300 } } }
//         }
//       ]
//     }
//
// - The header: the file type, the scene's asset ID, the version of this layout, and the version of every
//   component and script type the file uses. Older type versions are upgraded through the type's migrations
//   when the file is read; a version newer than the registered type is an error.
// - A flat list of entities, written sorted by ID. `children` is the only hierarchy data and holds the sibling
//   order; the parent is derived. `scripts` (only written when there are any) keeps their attach order.
// - Components and scripts are written by registered name, sorted by name, with every registered field in
//   registration order. Reading accepts earlier names (aliases), any order and missing fields (they keep their
//   defaults); unknown types and fields are errors.
// - `overrides` (only on an entity with a SceneInstance, only written when there are any): field values that
//   replace those of the instance's scene, by the local ID of the entity in that scene, then by component, as
//   `components` are written. Their types are in the header's table, and a partial component object goes
//   through the type's migrations like a whole one. A SceneInstance cannot be overridden (a nested instance
//   keeps its scene).
export namespace aegis::serialize
{
// The version of the scene layout itself (header, entity list), apart from the component types' versions.
inline constexpr std::uint32_t sceneVersion = 1;

// A component or script of a scene entity: its registered type and its fields as an object node, at the
// type's current version. Each field is a member named by the field's current name.
struct SceneComponent
{
    const reflect::TypeInfo* type{ nullptr };
    reflect::Node fields;
};

// The overrides of one entity of an instance's scene: components with only the overridden fields.
struct SceneOverrides
{
    std::uint64_t entity{ 0 };              // Its local ID in the instance's scene
    std::vector<SceneComponent> components; // Sorted by type name
    std::uint32_t line{ 0 };
};

struct SceneEntity
{
    std::uint64_t id{ 0 };
    std::string name;
    std::vector<std::uint64_t> children;    // In sibling order
    std::vector<SceneComponent> components; // Sorted by type name
    std::vector<SceneComponent> scripts;    // In attach order
    std::vector<SceneOverrides> overrides;  // Sorted by entity; only with a SceneInstance
    std::uint32_t line{ 0 };                // Where the entity starts in the file it was read from
};

// A scene asset: the entities of a scene file, checked against the type registry. Never live; instantiate it
// into a world.
struct Scene
{
    static constexpr std::string_view assetType{ "Scene" }; // For the editor (reflect::FieldInfo::assetType)

    std::uint64_t id{ 0 };
    std::vector<SceneEntity> entities; // Sorted by ID
};

// One field of an instance's entity set to a value of its own, replacing the scene's: the scene file's
// `overrides`. Only entities of the instance's own scene can be overridden, not those of the instances it holds.
struct InstanceOverride
{
    std::uint64_t entity{ 0 }; // Its local ID in the instance's scene
    std::string component;     // The registered component type, by its current name
    std::string field;         // By its current name
    reflect::Value value;

    friend auto operator==(const InstanceOverride&, const InstanceOverride&) -> bool = default;
};

// The entity holding an instance of `scene`: instantiating it creates the scene's entities as its descendants
// (the scene's roots become its children), with IDs derived from its own (deriveEntityId), then writes the
// overrides to them. Saving writes the holder with this component and its overrides, not the entities of the
// instance. A scene may hold instances of other scenes.
struct SceneInstance
{
    assets::AssetRef<Scene> scene;
    std::vector<InstanceOverride> overrides; // Sorted by entity, component and field; not a registered field

    // The override of a field, or null.
    [[nodiscard]] auto findOverride(std::uint64_t entity, std::string_view component, std::string_view field) const -> const InstanceOverride*;
    // Adds the override, or replaces the value of the one for the same field.
    void setOverride(InstanceOverride override);
    // Removes the override of a field; false if there was none.
    auto removeOverride(std::uint64_t entity, std::string_view component, std::string_view field) -> bool;
};

// An entity created by a scene instance, so saveScene leaves it out (its holder recreates it): `holder` is the
// world ID of the entity holding the instance, `localId` the entity's ID in the instance's scene (what overrides
// name it by). An entity of a nested instance names the nested holder. Not registered; it is rebuilt at
// instantiation, and a save game keeps it as the entity's "member".
struct InstanceMember
{
    std::uint64_t holder{ 0 };
    std::uint64_t localId{ 0 };
};

// The tag of a holder whose scene was still pending when it was instantiated (a model file's scene, requested in the
// background); placePendingInstances creates its entities once the scene has published. It lives in aegis.world, so
// the systems that read the hierarchy (animation) can wait for it.
using PendingInstance = aegis::PendingInstance;

// Registers SceneInstance with world::registerComponent, so scene files can hold instances.
auto registerComponents(reflect::TypeRegistry& types) -> std::expected<void, reflect::Error>;

// The world ID of the entity `localId` of a scene instance held by the entity `holderId` (its world ID):
// XXH3_64 of both IDs as little-endian bytes, holder first, with seed 0. Nested instances chain it. Saved games
// and overrides name instance entities by it, so it must never change (a test pins it).
[[nodiscard]] auto deriveEntityId(std::uint64_t holderId, std::uint64_t localId) -> std::uint64_t;

// Whether `root` or one of its descendants holds an instance of the scene `scene`, directly or through the
// instances it holds: a new instance in a world saved as `scene` must not.
[[nodiscard]] auto holdsScene(world::Registry& registry, std::uint64_t scene, world::Entity root) -> bool;

// Reads a scene file and checks it against the registry: its layout, every type and field, every value's
// kind, entity IDs (unique and non-zero), children (existing, each listed once), the hierarchy (no cycle) and
// overrides (only on an entity with a SceneInstance).
// Errors carry the line they are about.
[[nodiscard]] auto parseScene(std::string_view text, const reflect::TypeRegistry& types) -> std::expected<Scene, Error>;

// The scene file of `scene`: the same input gives the same bytes.
[[nodiscard]] auto writeScene(const Scene& scene) -> std::expected<std::string, Error>;

// The version of the subtrees document's layout.
inline constexpr std::uint32_t subtreesVersion = 1;

// Subtrees as text: what the editor puts on the clipboard to copy entities, to any scene.
//
//     { "type": "Subtrees", "version": 1, "subtrees": [<scene>, ...] }
//
// Each element is a scene with one root (saveScene of an entity) as writeScene writes it; its ID may be zero, since a
// subtree names no asset.
[[nodiscard]] auto writeSubtrees(std::span<const Scene> subtrees) -> std::string;

// Reads a subtrees document: each element as parseScene reads a scene file, with one root. Fails on anything else (a
// scene file is WrongType, text that is not JSON a Syntax error), so a caller never reads the JSON itself.
[[nodiscard]] auto parseSubtrees(std::string_view text, const reflect::TypeRegistry& types) -> std::expected<std::vector<Scene>, Error>;

// Captures every entity of `registry` with its name, children, registered components (those registered with
// world::registerComponent) and scripts, as the scene `id`. The entities of scene instances are left out: the
// holder's SceneInstance recreates them.
[[nodiscard]] auto saveScene(world::Registry& registry, const reflect::TypeRegistry& types, std::uint64_t id) -> std::expected<Scene, Error>;

// Captures `root` and its descendants like the overload above, as the scene `id` with `root` as its one root (its
// own parent is left out). The editor's structural undo and Duplicate keep subtrees this way. `root` must not be
// an entity of a scene instance (capture the holder).
[[nodiscard]] auto saveScene(world::Registry& registry, const reflect::TypeRegistry& types, world::Entity root, std::uint64_t id)
    -> std::expected<Scene, Error>;

// Finishes a component read from a scene file before it joins its entity, and a script once its fields are read:
// `component` is an instance of `type` with the file's fields set. The asset library loads the asset references
// here, which the file gives as IDs, including the scene of a SceneInstance.
using PrepareComponent = std::function<void(const reflect::TypeInfo& type, void* component)>;

// Creates the scene's entities in `registry`, keeping their IDs (a world's root scene, a level), with their
// components, scripts and hierarchy, then the entities of the scene instances they hold. Each component is
// built complete (its fields read, then `prepare`) before it is added, so observers of its construction see the
// final value; a script gets `prepare` after its fields are read, so its asset references are loaded before its
// onCreate runs. Without `prepare`, asset references stay unresolved (an ID without a slot). An instance's
// overrides are written to its components before `prepare`; one whose entity or component is gone from the
// instance's scene, or whose value the field's setter refuses, is skipped with a warning and kept on the holder
// (parseScene already checked its type, field and kind). A singleton
// component (the sky, the main camera) the world already has is dropped with a warning. A holder whose scene is still
// pending gets PendingInstance instead of the instance's entities (see placePendingInstances); one that names no
// scene stays empty, with a warning. On failure (an ID the registry already uses, a value that does not fit its field,
// a type that cannot be created, an instance whose scene failed to load, a scene that holds itself through its
// instances) nothing is created.
[[nodiscard]] auto instantiate(world::Registry& registry, const reflect::TypeRegistry& types, const Scene& scene,
    const PrepareComponent& prepare = {}) -> std::expected<void, Error>;

// The IDs a subtree's entities get when it is instantiated.
enum class EntityIds
{
    Keep,      // The saved ones: undo restores a destroyed subtree
    New,       // New random ones: a duplicate
    NewIfUsed, // The saved one where the registry has no entity with it, else a new random one: a pasted copy
};

// `subtrees` (each a scene with one root, from saveScene of an entity) with the IDs `ids` gives their entities in
// `registry`, as one set: the children lists are remapped, and so is every value of an EntityRef field of their
// components, scripts and overrides that names an entity of any of the subtrees, or a member of an instance one of
// them holds (an entity of `registry` with an InstanceMember, nested instances followed through their holders),
// which becomes the ID that member's copy gets (deriveEntityId of the holder's new ID). A value naming any other
// entity stays as it is. EntityIds::Keep returns them unchanged.
[[nodiscard]] auto renameSubtrees(std::span<const Scene> subtrees, const world::Registry& registry, EntityIds ids) -> std::vector<Scene>;

// Creates `subtree`, a scene with one root (from saveScene of an entity), with its components, scripts, hierarchy
// and the instances its entities hold, and makes its root the child of `parent` at `index` among its children
// (the last one for an index past their end; a root entity for a null `parent`). Other than with EntityIds::Keep,
// its IDs are those renameSubtrees gives it alone. Otherwise like the overloads around it: on failure (with
// EntityIds::Keep, an ID the registry already uses) nothing is created. Returns the root.
[[nodiscard]] auto instantiate(world::Registry& registry, const reflect::TypeRegistry& types, const Scene& subtree, world::Entity parent,
    std::size_t index, EntityIds ids, const PrepareComponent& prepare = {}) -> std::expected<world::Entity, Error>;

// Creates an instance of `scene` (a loaded or pending reference): a new entity holds it, with the ID `holderId` (a
// random one for 0), as a child of `parent` (a root entity for a null `parent`), and the scene's entities derive their
// IDs from the holder's. A value of an EntityRef field of the scene (its components, scripts, and the overrides of the
// instances it holds) that names one of its entities, or a member of an instance it holds at any depth, is read as
// the ID that entity gets in the world; any other value stays as it is (one naming a member of a nested instance whose
// scene is pending too). A pending `scene` gives a holder with PendingInstance and no entities yet. Otherwise like the
// overload above (a `holderId` the registry already uses: DuplicateEntity; a failed `scene`: MissingScene). Returns
// the holder.
[[nodiscard]] auto instantiate(world::Registry& registry, const reflect::TypeRegistry& types, const assets::AssetRef<Scene>& scene,
    world::Entity parent, const PrepareComponent& prepare = {}, std::uint64_t holderId = 0) -> std::expected<world::Entity, Error>;

// The value a fresh instance of `scene` held by the entity `holderId` (its world ID) gives the field `field` of the
// component `type` of its entity `localId`: the file's, or a default instance's if the file leaves out the field or
// the component (every entity has a Transform). An EntityRef value is mapped as instantiate maps it (the scenes of
// nested holders loaded through `prepare`; without it only the scene's own entities are mapped). What reverting an
// override writes back. Fails with MissingEntity for no such entity.
[[nodiscard]] auto sceneValue(const Scene& scene, std::uint64_t holderId, std::uint64_t localId, const reflect::TypeInfo& type,
    const reflect::FieldInfo& field, const PrepareComponent& prepare = {}) -> std::expected<reflect::Value, Error>;

// Creates the entities of the instances whose holders have PendingInstance and whose scenes are no longer pending, as
// instantiating them would have (derived IDs, overrides, the instances they hold, `prepare`), and takes the mark off.
// It marks each such holder static-dirty (world::Registry::markStaticDirty), so a world that began computes the new
// entities' global transforms.
// A holder whose scene failed with no fallback, or whose entities cannot be created (an ID the registry already uses),
// is logged and keeps no entity of it. The engine calls it for each world at the frame's safe point, after the asset
// library published.
// @return How many holders got their entities.
auto placePendingInstances(world::Registry& registry, const reflect::TypeRegistry& types, const PrepareComponent& prepare = {}) -> std::size_t;
}

// Module-internal: shared with :model and :ui_document.
namespace aegis::serialize::detail
{
// The registered fields of `object`, an instance of `type`, that are active (reflect::TypeInfo::isActive), as a scene component.
// State fields (reflect::FieldInfo::state) only `withState`: a save game keeps them, a scene file leaves them out.
[[nodiscard]] auto saveFields(const reflect::TypeInfo& type, const void* object, bool withState = false) -> std::expected<SceneComponent, Error>;

// The fields `saved` (an object node of `type`, saved at version `version`) brought up to the type's current version
// through its migrations, under their current names (aliases followed), each checked: the type has it, it is set once
// and its value has the field's kind. A state field is accepted only `withState` (a save game), else UnknownField.
// With `unknownField`, a field the type doesn't have is handed to it and left out (player data) instead of failing.
// Errors carry the line of the field, or of `saved`.
[[nodiscard]] auto readComponent(const reflect::TypeInfo& type, std::uint32_t version, const reflect::Node& saved, bool withState = false,
    const std::function<void(const reflect::Node& field)>& unknownField = {}) -> std::expected<SceneComponent, Error>;

// The fields of `component` in its type's registration order, as files write them.
[[nodiscard]] auto orderedFields(const SceneComponent& component) -> reflect::Node;

// The version of every type a file's header lists ("types").
using TypeVersions = std::map<const reflect::TypeInfo*, std::uint32_t>;

// The entity IDs that the values of EntityRef fields are mapped to: a value it has becomes the ID it maps to, any
// other stays as it is.
using IdMap = std::unordered_map<std::uint64_t, std::uint64_t>;

// Sets the fields of `component` on `object`, an instance of its type, in their order there. `ids` maps the values of
// EntityRef fields, or none.
[[nodiscard]] auto loadFields(const SceneComponent& component, void* object, const IdMap* ids = nullptr) -> std::expected<void, Error>;

// The registered components that live on entities, by name.
using StoredComponents = std::vector<std::pair<const reflect::TypeInfo*, const world::ComponentStorage*>>;

[[nodiscard]] auto storedComponents(const reflect::TypeRegistry& types) -> StoredComponents;

// The header's "types" of `root` (a file of the kind `what`): every type registered, each listed once.
[[nodiscard]] auto readTypeTable(const reflect::Node& root, const reflect::TypeRegistry& types, std::string_view what) -> std::expected<TypeVersions, Error>;

// The type of the category `category` that the key of `entry` names (a component's, a script's), with the version the
// header gives it. Fails for a type not registered, of another category or missing from the header.
[[nodiscard]] auto resolveType(const reflect::TypeRegistry& types, const TypeVersions& versions, const reflect::Node& entry, reflect::TypeCategory category)
    -> std::expected<std::pair<const reflect::TypeInfo*, std::uint32_t>, Error>;

// An entity of a scene file, checked against the registry. `extraKeys` are the keys its caller reads itself (a save game's
// "member"); state fields are accepted only `withState` (readComponent).
[[nodiscard]] auto readEntity(const reflect::Node& node, const reflect::TypeRegistry& types, const TypeVersions& versions,
    std::span<const std::string_view> extraKeys = {}, bool withState = false) -> std::expected<SceneEntity, Error>;

// Children must exist and be listed once in all, and every entity must lead up to a root. `childLists` holds each
// entity's "children" node (or null), for the lines of errors about them.
[[nodiscard]] auto checkHierarchy(const std::vector<SceneEntity>& entities, const std::vector<const reflect::Node*>& childLists)
    -> std::expected<void, Error>;

// The entity with its name, the children that are not instance members, its components and its scripts. A `snapshot`
// (a save game's) has every child, members included, and the state fields.
[[nodiscard]] auto saveEntity(world::Registry& registry, const reflect::TypeRegistry& types, const StoredComponents& stored, world::Entity entity,
    bool snapshot = false) -> std::expected<SceneEntity, Error>;

// Adds the components and scripts of `saved` to `entity` (its world ID `id`), each built complete and then given to
// `prepare`. `overrides` are its holder's (none for a world's root scene); those written are marked in `applied`. `ids`
// maps the values of the entity's EntityRef fields, or none.
[[nodiscard]] auto addComponents(world::Registry& registry, const reflect::TypeRegistry& types, const PrepareComponent& prepare, const SceneEntity& saved,
    world::Entity entity, std::uint64_t id, std::span<const InstanceOverride> overrides, std::vector<bool>& applied, const IdMap* ids)
    -> std::expected<void, Error>;

// Adds the name and version of every type `entity` uses (components, scripts, overrides) to `versions`.
void addTypeVersions(const SceneEntity& entity, std::map<std::string, std::uint32_t>& versions);

// The entity as a scene file writes it.
[[nodiscard]] auto entityNode(const SceneEntity& entity) -> reflect::Node;
}
