module aegis.particles;

import std;
import aegis.math;

namespace aegis::particles
{
namespace
{
// `value` times a random factor from 1 - variation to 1 + variation
auto vary(detail::Random& random, float value, float variation) -> float
{
    return value * (1.0f + math::saturate(variation) * random.signedUnit());
}

// The sine of an angle from 0 to pi / 2, by its Taylor series. std::sin may differ in the last bit between the platforms'
// math libraries, and a seed gives the same particles on all of them.
auto portableSin(float x) -> float
{
    const float s = x * x;
    return x * (1.0f - s / 6.0f * (1.0f - s / 20.0f * (1.0f - s / 42.0f * (1.0f - s / 72.0f * (1.0f - s / 110.0f)))));
}

// Uniform in the unit ball. By rejection, like the direction's turn about its axis below, which needs no library
// function but the square root, exact everywhere (see portableSin).
auto randomInBall(detail::Random& random) -> math::Float3
{
    while (true)
    {
        const float x = random.signedUnit();
        const float y = random.signedUnit();
        const float z = random.signedUnit();
        const math::Float3 point{ x, y, z };
        if (math::dot(point, point) <= 1.0f)
            return point;
    }
}

// Uniform over the directions within `coneAngle` of the forward axis
auto randomDirection(detail::Random& random, float coneAngle) -> math::Float3
{
    // 1 - cos(angle), which keeps its precision in a narrow cone, where the cosine rounds to 1
    const float halfSine = portableSin(math::clamp(coneAngle, 0.0f, math::pi<float>) * 0.5f);
    const float drop = random.unit() * 2.0f * halfSine * halfSine;
    const float sideways = math::sqrt(math::max(drop * (2.0f - drop), 0.0f));

    while (true)
    {
        const float x = random.signedUnit();
        const float z = random.signedUnit();
        const float lengthSquared = x * x + z * z;
        if (lengthSquared > 1.0f || lengthSquared < 1e-6f)
            continue;
        const float scale = sideways / math::sqrt(lengthSquared);
        return math::world::right<float> * (x * scale) + math::world::forward<float> * (1.0f - drop) + math::world::up<float> * (z * scale);
    }
}

// Semi-implicit Euler: the velocity first, then the position. The drag is implicit, so that no step is long enough to
// turn a velocity around.
auto integrate(Particle& particle, math::Float3 acceleration, float drag, float deltaSeconds) -> void
{
    particle.velocity = (particle.velocity + acceleration * deltaSeconds) / (1.0f + math::max(drag, 0.0f) * deltaSeconds);
    particle.position += particle.velocity * deltaSeconds;
}

// The emitter's acceleration in the space its particles are kept in
auto accelerationOf(const ParticleEmitter& emitter, const EmitterPose& pose) -> math::Float3
{
    return emitter.worldSpace ? emitter.acceleration : math::conjugate(pose.rotation) * emitter.acceleration;
}

auto frameCount(const ParticleEmitter& emitter) -> std::uint32_t
{
    const std::uint64_t count = std::uint64_t{ math::max(emitter.flipbookColumns, 1u) } * math::max(emitter.flipbookRows, 1u);
    return static_cast<std::uint32_t>(math::min(count, std::uint64_t{ std::numeric_limits<std::uint32_t>::max() }));
}
}

auto Simulation::step(const ParticleEmitter& emitter, const EmitterPose& pose, float deltaSeconds) -> void
{
    if (!(deltaSeconds > 0.0f))
        return;

    if (m_emitting && !m_started)
    {
        m_started = true;
        burst(emitter, pose, emitter.burst);
    }

    const math::Float3 acceleration = accelerationOf(emitter, pose);
    for (Particle& particle : m_particles)
    {
        particle.age += deltaSeconds;
        integrate(particle, acceleration, emitter.drag, deltaSeconds);
    }
    std::erase_if(m_particles, [](const Particle& particle) { return particle.age >= particle.lifetime; });

    if (!m_emitting)
        return;

    // The part of the step it emits in: all of it, or up to the end of its duration
    double emitSeconds = deltaSeconds;
    if (!emitter.loop)
    {
        const double left = math::max(static_cast<double>(emitter.duration) - m_elapsed, 0.0);
        if (left <= emitSeconds)
        {
            emitSeconds = left;
            m_emitting = false;
        }
    }
    m_elapsed += deltaSeconds;
    if (!(emitter.rate > 0.0f))
        return;

    // Finite, or the phase would become NaN and stay it
    const double rate = math::min(emitter.rate, std::numeric_limits<float>::max());
    const double progress = m_phase + rate * emitSeconds;
    const double due = std::floor(progress);
    m_phase = progress - due;

    // With more due than there is room for, the last ones are born: the first may have died within a long step
    const auto count = static_cast<std::uint32_t>(math::min(due, static_cast<double>(room(emitter))));
    const double sinceEmission = deltaSeconds - emitSeconds;
    for (std::uint32_t i = count; i-- > 0;)
        spawn(emitter, pose, static_cast<float>(sinceEmission + (m_phase + i) / rate));
}

auto Simulation::burst(const ParticleEmitter& emitter, const EmitterPose& pose, std::uint32_t count) -> void
{
    count = math::min(count, room(emitter));
    for (std::uint32_t i = 0; i < count; ++i)
        spawn(emitter, pose, 0.0f);
}

auto Simulation::restart() -> void
{
    m_particles.clear();
    m_phase = s_startPhase;
    m_elapsed = 0.0;
    m_started = false;
    m_emitting = true;
}

auto Simulation::room(const ParticleEmitter& emitter) const -> std::uint32_t
{
    const std::size_t live = m_particles.size();
    return emitter.maxParticles > live ? static_cast<std::uint32_t>(emitter.maxParticles - live) : 0;
}

auto Simulation::spawn(const ParticleEmitter& emitter, const EmitterPose& pose, float age) -> void
{
    Particle particle;
    particle.lifetime = vary(m_random, emitter.lifetime, emitter.lifetimeVariation);
    particle.position = randomInBall(m_random) * emitter.radius;
    // Drawn one after the other: in one expression the compiler picks which comes first
    const math::Float3 direction = randomDirection(m_random, emitter.coneAngle);
    const float speed = vary(m_random, emitter.speed, emitter.speedVariation);
    particle.velocity = direction * speed;
    particle.frame = m_random.below(frameCount(emitter));
    particle.age = age;
    if (!(age < particle.lifetime))
        return;

    if (emitter.worldSpace)
    {
        particle.position = pose.location + pose.rotation * particle.position;
        particle.velocity = pose.rotation * particle.velocity;
    }
    integrate(particle, accelerationOf(emitter, pose), emitter.drag, age);
    m_particles.push_back(particle);
}
}
