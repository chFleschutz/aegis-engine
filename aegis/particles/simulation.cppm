export module aegis.particles:simulation;

import std;
import aegis.math;
import :particle_emitter;
import :random;

export namespace aegis::particles
{
/// @brief Where an emitter is: its entity's GlobalTransform without the scale
struct EmitterPose
{
    math::Float3 location;
    math::Quat rotation{ math::Quat::identity() };
};

/// @brief One particle. Its color and size follow from its age over its lifetime and its ParticleEmitter.
struct Particle
{
    // In world space; with ParticleEmitter::worldSpace off in the emitter's, whose pose then places it
    math::Float3 position;
    math::Float3 velocity;
    float age{ 0.0f };        // Seconds, below its lifetime
    float lifetime{ 0.0f };   // Seconds
    std::uint32_t frame{ 0 }; // Of the flipbook: below its columns times its rows
};

/// @brief The particles of one ParticleEmitter and how far its emission is. It emits from its first step on; for an
///        emitter that waits, stop() it and restart() it later.
/// @note The same seed, emitters, poses and steps give the same particles. It does not read the emitter's seed,
///       playOnBegin and destroyWhenDone, which are for its owner.
class Simulation
{
public:
    explicit Simulation(std::uint32_t seed) :
        m_random{ seed }
    {
    }

    /// @brief Ages and moves the particles by `deltaSeconds`, then emits those due in that time from `pose`, each
    ///        aged and moved by the rest of the step. A step of 0 or less changes nothing.
    auto step(const ParticleEmitter& emitter, const EmitterPose& pose, float deltaSeconds) -> void;

    /// @brief Gives birth to `count` particles now, or as many as the budget has room for, stopped or not
    auto burst(const ParticleEmitter& emitter, const EmitterPose& pose, std::uint32_t count) -> void;

    /// @brief Emits no more; the live particles live on
    auto stop() -> void { m_emitting = false; }

    /// @brief Starts over: without particles, and the next step fires the emitter's burst again
    /// @note The random numbers go on, so each start gives other particles.
    auto restart() -> void;

    /// @brief The live particles, in the order they were born. Valid until the next call that is not const.
    [[nodiscard]] auto particles() const -> std::span<const Particle> { return m_particles; }
    [[nodiscard]] auto emitting() const -> bool { return m_emitting; }
    /// @brief Whether it emits no more and its last particle died
    [[nodiscard]] auto done() const -> bool { return !m_emitting && m_particles.empty(); }

private:
    // The phase emission starts at: half an interval, so that n / rate seconds emit n particles and no rounding
    // decides about the last one
    static constexpr double s_startPhase{ 0.5 };

    // How many more particles the budget allows
    [[nodiscard]] auto room(const ParticleEmitter& emitter) const -> std::uint32_t;
    // Gives birth to a particle that is `age` seconds old already, unless it has died by then
    auto spawn(const ParticleEmitter& emitter, const EmitterPose& pose, float age) -> void;

    detail::Random m_random;
    std::vector<Particle> m_particles;
    double m_phase{ s_startPhase }; // How much of the next particle is due, from 0 to 1
    double m_elapsed{ 0.0 };        // Seconds since it started emitting
    bool m_started{ false };        // The start's burst has fired
    bool m_emitting{ true };
};
}
