export module aegis.world:transform_system;

import std;
import :registry;
import :system;

export namespace aegis::world
{
/// @brief Composes the global transform of a child from its parent's global transform and its own local transform
/// @note The product of the matrices (parent * local), so the parent's rotation and scale apply to the child's
/// location, and the shear of a rotated child under a non-uniformly scaled parent is kept.
[[nodiscard]] auto compose(const GlobalTransform& parentGlobal, const Transform& local) -> GlobalTransform;

/// @brief Converts a world matrix into the local transform of an entity below the given parent (inverse of compose)
[[nodiscard]] auto toLocal(const GlobalTransform& parentGlobal, const math::Float4x4& world) -> Transform;

/// @brief The entity's global transform composed from the Transforms of it and its ancestors, root first, starting
///        from the identity: what the TransformSystem computes for it
/// @note Read the GlobalTransform component instead, unless it may be stale: before the TransformSystem has run (at
///       begin), or in the same update as a script that moved the entity or an ancestor. The entity must be alive.
[[nodiscard]] auto globalFromTransforms(const Registry& registry, Entity entity) -> GlobalTransform;
}

export namespace aegis::world::detail
{
// The editor still names them here; they go once it calls world::compose and world::toLocal (#852)
using world::compose;
using world::toLocal;
}

export namespace aegis::world
{
/// @brief Computes the global transforms from the hierarchy: every one at begin (invalidating the static set), then
///        each frame the dynamic entities' (parents first, so a dynamic child follows its parent in the same frame)
///        and the static ones marked with Registry::markStaticDirty (a new entity is), each of which it tags with
///        RenderDirtyTag
/// @note An entity that loses its DynamicTag gets its global transform once more, from where its Transform puts it.
class TransformSystem : public System
{
public:
    TransformSystem() = default;
    ~TransformSystem() = default;

    /// @brief After the scripts and gameplay that write the transforms
    [[nodiscard]] auto phase() const -> Phase override { return Phase::PostUpdate; }
    /// @brief Edited entities move in the editor too
    [[nodiscard]] auto runsInEdit() const -> bool override { return true; }

    /// @brief Starts listening for entities that lose their DynamicTag
    void onAttach(Registry& registry) override;
    void onDetach(Registry& registry) override;

    void onBegin(Registry& registry) override;

    void onUpdate(Registry& registry, float deltaSeconds) override;

private:
    struct Ranked
    {
        std::uint32_t depth; // Ancestors above the entity
        Entity entity;
    };

    void onDynamicDestroy(entt::registry& registry, entt::entity entity);

    // Recomputes the global transforms of the dynamic entities, parents before their children
    void updateDynamic(Registry& registry);

    // Recomputes the global transforms of the entities marked with Registry::markStaticDirty and of
    // their descendants from their parents' current ones, and tags each of them with RenderDirtyTag.
    static void updateStaticDirty(Registry& registry);

    // Removes every StaticDirtyTag and returns the entities that had one and have no marked ancestor: updating the
    // subtrees of these covers them all.
    [[nodiscard]] static auto takeStaticDirty(Registry& registry) -> std::vector<Entity>;

    static void updateSubtree(Registry& registry, Entity entity);

    std::vector<Entity> m_lostDynamic; // Entities whose DynamicTag went since the last update
    std::vector<Ranked> m_dynamic;     // Scratch for updateDynamic
};
}
