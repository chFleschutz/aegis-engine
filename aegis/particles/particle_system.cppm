export module aegis.particles:particle_system;

import std;
import aegis.world;
import :particle_emitter;
import :simulation;

export namespace aegis::particles
{
/// @brief What the ParticleSystem keeps for an entity's ParticleEmitter: added with the first update that sees the
///        emitter (or the first play, stop or burst) and removed with it. Runtime only: neither scene files nor save
///        games hold it.
struct EmitterState
{
    Simulation simulation;
    std::uint32_t burstDue{ 0 }; // Particles burst() asked for, born after the next step, once the entity's pose is current
    bool waiting{ false };       // For the first play, stop or burst: its playOnBegin was off
    /// @brief The emitter as of the last update in UpdateMode::Edit: the registry reports no change of a component's fields.
    std::optional<ParticleEmitter> edited;
};

/// @brief The pose a Simulation takes for an entity with this global transform
[[nodiscard]] auto poseOf(const GlobalTransform& transform) -> EmitterPose;

/// @brief Starts the entity's ParticleEmitter in the world of 'registry', or starts it over, without the particles it had.
///        Its particles are born from the next update on. Nothing without a ParticleEmitter or a ParticleSystem.
void play(world::Registry& registry, world::Entity entity);

/// @brief The entity's ParticleEmitter emits no more; its live particles live on. Nothing without a ParticleEmitter or a
///        ParticleSystem.
/// @note With ParticleEmitter::destroyWhenDone the entity goes with the last of them.
void stop(world::Registry& registry, world::Entity entity);

/// @brief Gives birth to 'count' particles of the entity's ParticleEmitter with the next update, or as many as its budget
///        has room for, whether it emits or not. Nothing without a ParticleEmitter or a ParticleSystem.
void burst(world::Registry& registry, world::Entity entity, std::uint32_t count);

/// @brief Whether the entity's ParticleEmitter emits (one that starts with the next update included), or a particle of it
///        still lives or is about to be born; false without a ParticleEmitter or a ParticleSystem.
[[nodiscard]] auto isAlive(const world::Registry& registry, world::Entity entity) -> bool;

/// @brief Steps a world's ParticleEmitter components by the world's frame delta, so a time scale of 0 freezes their
///        particles. An emitter with playOnBegin starts with the first update that sees it, another waits for play. One
///        whose texture is still pending holds until it is loaded. In UpdateMode::Play, the entity of an emitter with
///        destroyWhenDone and what is below it is destroyed at the start of the update after the one that finds it done.
///
///        In UpdateMode::Edit it previews them: every emitter plays, whatever its playOnBegin, starts over when it is done
///        and when a field of it changed, and no entity is destroyed. An update in Edit of a world that began in Play (the
///        editor's paused play) holds the particles instead.
/// @note World::addSystem makes it the registry's context (world::Registry::setContext), where the free functions above
///       find it.
class ParticleSystem : public world::System
{
public:
    /// @brief After the TransformSystem, so an emitter's GlobalTransform is this frame's
    [[nodiscard]] auto phase() const -> world::Phase override { return world::Phase::LateUpdate; }
    /// @brief To preview the emitters in the editor
    [[nodiscard]] auto runsInEdit() const -> bool override { return true; }

    void onAttach(world::Registry& registry) override;
    void onDetach(world::Registry& registry) override;
    void onUpdate(world::Registry& registry, float deltaSeconds) override;

private:
    friend void play(world::Registry& registry, world::Entity entity);
    friend void stop(world::Registry& registry, world::Entity entity);
    friend void burst(world::Registry& registry, world::Entity entity, std::uint32_t count);

    // The state of the entity's emitter, added if it has none yet; null without an emitter
    auto findState(world::Registry& registry, world::Entity entity) -> EmitterState*;
    // findState of the registry's ParticleSystem; null without one
    static auto findStateIn(world::Registry& registry, world::Entity entity) -> EmitterState*;
    auto makeSimulation(const ParticleEmitter& emitter) -> Simulation;
    // Starts the emitter over if it is done or its component changed since the last update in Edit
    void preview(const ParticleEmitter& emitter, EmitterState& state);
    void onEmitterDestroyed(entt::registry& registry, entt::entity entity);

    std::uint32_t m_lastSeed{ 0 }; // The last one given to an emitter with a seed of 0: a count, so a run repeats
};
}
