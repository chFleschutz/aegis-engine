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

/// @brief Computes the global transforms from the hierarchy: every one at begin (invalidating the static set), then in
///        each update those of the entities whose Transform changed since (compared bit by bit with their
///        ComputedTransform) or that are marked with Registry::markStaticDirty (a new or reparented entity is), and of
///        everything below them, each once and parents first. It tags the static ones it recomputes with RenderDirtyTag.
/// @note A Transform written after it ran in a frame (Phase::LateUpdate) shows in the next one.
class TransformSystem : public System
{
public:
    TransformSystem() = default;
    ~TransformSystem() = default;

    /// @brief After the scripts and gameplay that write the transforms
    [[nodiscard]] auto phase() const -> Phase override { return Phase::PostUpdate; }
    /// @brief Edited entities move in the editor too
    [[nodiscard]] auto runsInEdit() const -> bool override { return true; }

    void onBegin(Registry& registry) override;

    void onUpdate(Registry& registry, float deltaSeconds) override;

private:
    // Fills m_changed with the entities whose Transform changed and the marked ones, whose StaticDirtyTag it removes, and
    // sets their ComputedTransform::changed
    void collectChanged(Registry& registry);

    // Recomputes the global transforms of the entity and everything below it, and clears their ComputedTransform::changed
    static void updateSubtree(Registry& registry, Entity entity, const GlobalTransform& parentGlobal);

    std::vector<Entity> m_changed; // Scratch for onUpdate
};
}
