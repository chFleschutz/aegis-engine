export module aegis.editor.core:hierarchy;
import std;
import aegis.world;
import :selection;

export namespace aegis::editor
{
/// @brief One row of the hierarchy panel: an entity, how deep it sits, and whether its children follow.
struct HierarchyRow
{
    StableId id;
    world::Entity entity;
    std::uint32_t depth{ 0 }; ///< 0 for a root
    bool hasChildren{ false };
    bool open{ false }; ///< Whether its children follow it in the rows (never for a node without children)
};

/// @brief What an entity is, for the icon of its row.
enum class EntityKind
{
    Camera,
    DirectionalLight,
    PointLight,
    SpotLight,
    AmbientLight,
    Sky,
    Mesh,
    SceneInstance, ///< The holder of a scene instance (serialize::SceneInstance)
    Scripted,      ///< Scripts and none of the components above
    Group,         ///< Children and none of the above
    Empty,
};

/// @brief The kind of 'entity': the first of Camera, DirectionalLight, PointLight, SpotLight, AmbientLight, Sky, Mesh (a
///        MeshRenderer) and SceneInstance it has a component for; else Scripted with scripts, Group with children,
///        else Empty.
/// @note The entity must be alive.
[[nodiscard]] auto entityKind(const world::Registry& registry, world::Entity entity) -> EntityKind;

/// @brief The ImGui drag and drop type of a hierarchy row; its payload is the row's StableId.
inline constexpr const char* entityPayloadType = "AEGIS_ENTITY";

/// @brief Where a drop on a hierarchy row puts the entities it moves: before or after the row, as its siblings, or into
///        it, as its last children.
enum class DropZone
{
    Before,
    Into,
    After,
};

/// @brief The zone of a hierarchy row that an entity drag over it is in, or none when the row takes no such drop there.
///        'share' is how far down the row the cursor is (0 at its top, 1 at its bottom): the top and bottom quarters are
///        Before and After, the middle Into. Roots have no order (rootsOf), so on a root row ('rootRow') the quarters take
///        the drag only when an entity it moves has a parent ('movesChild'), which the drop makes a root; a drag of roots
///        only gets Into there.
[[nodiscard]] auto rowDropZone(float share, bool rootRow, bool movesChild) -> std::optional<DropZone>;

/// @brief What an entity slot shows for the StableId value 'id': "None" for 0, the entity's name ("Entity" for one
///        with an empty name), or "Missing" when no entity of the registry has that ID (missing is then true).
struct EntityRefLabel
{
    std::string text;
    bool missing{ false };
};

[[nodiscard]] auto entityRefLabel(const world::Registry& registry, std::uint64_t id) -> EntityRefLabel;

/// @brief The names of the ancestors of 'entity', its root first, joined by " / "; empty for a root.
/// @note The entity must be alive.
[[nodiscard]] auto parentPath(const world::Registry& registry, world::Entity entity) -> std::string;

/// @brief An entity an entity slot's picker lists.
struct EntityChoice
{
    StableId id;
    std::string name; ///< As entityRefLabel names it
    EntityKind kind{ EntityKind::Empty };
    std::string path; ///< Its parentPath when another listed entity has the same name, else empty
};

/// @brief The entities of 'registry' whose name holds 'filter' (ignoring case), by name (ignoring case), those of one
///        name by their parent path: what an entity slot's picker lists.
[[nodiscard]] auto entityChoices(const world::Registry& registry, std::string_view filter) -> std::vector<EntityChoice>;

/// @brief The root entities in the order they were created: the order the hierarchy lists them in (roots have no
///        stored order).
[[nodiscard]] auto rootsOf(world::Registry& registry) -> std::vector<world::Entity>;

/// @brief Whether the hierarchy node of an entity is open, asked once per node that has children.
using NodeOpen = std::function<bool(StableId)>;

/// @brief The rows the hierarchy shows, top to bottom: the roots, then each node's children after it, both in
///        sibling order (the order of the list and of the scene file). The children of a closed node are left out.
///
///        With a non-empty 'filter' only the entities whose name holds it (ignoring case) and their ancestors are
///        listed, the ancestors open whatever 'isOpen' says (it is not asked), and a node shows only the children
///        that are listed: hasChildren and open are about those. The children of a match are not listed for
///        being its children.
/// @note Walks iteratively, so a deep tree cannot overflow the stack.
[[nodiscard]] auto hierarchyRows(world::Registry& registry, const NodeOpen& isOpen, std::string_view filter = {}) -> std::vector<HierarchyRow>;

/// @brief 'rows' with the nodes 'isOpen' calls closed closed: their rows' open turns false and their subtrees are left
///        out. 'isOpen' is asked once per open row that is not left out. For a filtered hierarchy, whose rows are all open
///        (hierarchyRows), with a tree state of its own.
[[nodiscard]] auto closeRows(std::span<const HierarchyRow> rows, const NodeOpen& isOpen) -> std::vector<HierarchyRow>;

/// @brief The index of the row of 'id' in 'rows', or none: where a list scrolls to show it.
[[nodiscard]] auto rowIndex(std::span<const HierarchyRow> rows, StableId id) -> std::optional<std::size_t>;

/// @brief The ancestors of 'entity', its parent first: the nodes to open for its row to be listed.
/// @note The entity must be alive.
[[nodiscard]] auto ancestorIds(world::Registry& registry, world::Entity entity) -> std::vector<StableId>;

/// @brief The rows from the one of 'from' to the one of 'to', both included, in that order (a Shift+click from the
///        active row): the last is 'to'. Only 'to' when 'from' is not among the rows (under a closed node, filtered
///        out); empty when 'to' is not among them.
[[nodiscard]] auto rangeSelection(std::span<const HierarchyRow> rows, StableId from, StableId to) -> std::vector<StableId>;

/// @brief The selected entities that have no selected ancestor, top to bottom as the hierarchy lists them: what Delete,
///        Duplicate and a drag act on (a selected entity's descendants go with it). Ids of no entity are skipped.
[[nodiscard]] auto selectedRoots(world::Registry& registry, const Selection& selection) -> std::vector<world::Entity>;
}
