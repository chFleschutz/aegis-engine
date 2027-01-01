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

// For scripts: play, stop and burst report their own failures
// (docs/adr/0026-calls-for-scripts-report-their-own-failures.md). For an entity that is null, gone or without a
// ParticleEmitter each does nothing, logs one warning that names the entity and the reason (world::warnOnce) and returns
// false; without a ParticleSystem the world warns once, whatever is asked of it.

/// @brief Starts the entity's ParticleEmitter, or starts it over, without the particles it had. Its particles are born from
///        the next update on.
auto play(Entity entity) -> bool;

/// @brief The entity's ParticleEmitter emits no more; its live particles live on.
/// @note With ParticleEmitter::destroyWhenDone the entity goes with the last of them.
auto stop(Entity entity) -> bool;

/// @brief Gives birth to 'count' particles of the entity's ParticleEmitter with the next update, or as many as its budget
///        has room for, whether it emits or not. A count of 0 changes nothing, and is no failure.
auto burst(Entity entity, std::uint32_t count) -> bool;

/// @brief Whether the entity's ParticleEmitter emits (one that starts with the next update included), or a particle of it
///        still lives or is about to be born; false without a ParticleEmitter or a ParticleSystem.
[[nodiscard]] auto isAlive(Entity entity) -> bool;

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
    friend auto play(Entity entity) -> bool;
    friend auto stop(Entity entity) -> bool;
    friend auto burst(Entity entity, std::uint32_t count) -> bool;

    // The state of the entity's emitter, added if it has none yet; null without an emitter
    auto findState(world::Registry& registry, world::Entity entity) -> EmitterState*;
    // findState for a script's 'call' ("play"), of the ParticleSystem of the entity's world; null after a warning that says
    // why there is no state
    static auto findStateOrWarn(Entity entity, std::string_view call) -> EmitterState*;
    auto makeSimulation(const ParticleEmitter& emitter) -> Simulation;
    // Starts the emitter over if it is done or its component changed since the last update in Edit
    void preview(const ParticleEmitter& emitter, EmitterState& state);
    void onEmitterDestroyed(entt::registry& registry, entt::entity entity);

    std::uint32_t m_lastSeed{ 0 }; // The last one given to an emitter with a seed of 0: a count, so a run repeats
};
}
