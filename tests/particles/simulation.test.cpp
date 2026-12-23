#include <doctest/doctest.h>

import std;
import aegis.math;
import aegis.particles;

namespace math = aegis::math;

using aegis::particles::EmitterPose;
using aegis::particles::Particle;
using aegis::particles::ParticleEmitter;
using aegis::particles::Simulation;

namespace
{
const EmitterPose origin{};

// Turns the forward axis (y) to -x
const EmitterPose turned{ .location = { 1.0f, 2.0f, 3.0f }, .rotation = math::Quat::fromAxisAngle({ 0.0f, 0.0f, 1.0f }, math::radians(90.0f)) };

auto same(const Particle& a, const Particle& b) -> bool
{
    return a.position == b.position && a.velocity == b.velocity && a.age == b.age && a.lifetime == b.lifetime && a.frame == b.frame;
}

auto same(const Simulation& a, const Simulation& b) -> bool
{
    return std::ranges::equal(a.particles(), b.particles(), [](const Particle& x, const Particle& y) { return same(x, y); });
}

auto steps(Simulation& simulation, const ParticleEmitter& emitter, int count, float deltaSeconds) -> void
{
    for (int i = 0; i < count; ++i)
        simulation.step(emitter, origin, deltaSeconds);
}

// Emits nothing by itself, for tests that call burst()
auto quiet() -> ParticleEmitter
{
    return { .rate = 0.0f };
}
}

TEST_SUITE("particles::Simulation")
{
    TEST_CASE("gives the same particles for the same seed and steps, others for another seed")
    {
        const ParticleEmitter emitter{ .rate = 100.0f, .burst = 5, .lifetimeVariation = 0.5f, .speedVariation = 0.5f, .radius = 1.0f, .flipbookColumns = 4 };
        Simulation first{ 1 };
        Simulation second{ 1 };
        Simulation other{ 2 };
        for (int i = 0; i < 90; ++i)
        {
            const float deltaSeconds = i % 2 == 0 ? 1.0f / 60.0f : 1.0f / 90.0f;
            first.step(emitter, turned, deltaSeconds);
            second.step(emitter, turned, deltaSeconds);
            other.step(emitter, turned, deltaSeconds);
        }
        REQUIRE(first.particles().size() > 50);
        CHECK(same(first, second));
        CHECK_FALSE(same(first, other));
    }

    TEST_CASE("gives a seed's particle the same values on every platform")
    {
        ParticleEmitter emitter = quiet();
        emitter.lifetimeVariation = 0.5f;
        emitter.speedVariation = 0.5f;
        emitter.coneAngle = math::radians(60.0f);
        emitter.radius = 1.0f;
        emitter.flipbookColumns = 1000;
        Simulation simulation{ 1 };
        simulation.burst(emitter, origin, 2);
        const Particle& particle = simulation.particles()[1]; // The second: the first's draws count too
        CHECK(math::nearlyEqual(particle.lifetime, 1.0158205f));
        CHECK(math::nearlyEqual(particle.position, math::Float3{ -0.0993257f, 0.5522519f, 0.8025883f }));
        CHECK(math::nearlyEqual(particle.velocity, math::Float3{ -1.0960361f, 0.7868948f, -0.5606179f }));
        CHECK(particle.frame == 391);
    }

    TEST_CASE("emits its rate whatever the step")
    {
        const ParticleEmitter emitter{ .rate = 10.0f, .lifetime = 100.0f };
        for (const int framesPerSecond : { 30, 60, 144 })
        {
            CAPTURE(framesPerSecond);
            Simulation simulation{ 1 };
            steps(simulation, emitter, framesPerSecond, 1.0f / static_cast<float>(framesPerSecond));
            CHECK(simulation.particles().size() == 10);
            steps(simulation, emitter, framesPerSecond * 4, 1.0f / static_cast<float>(framesPerSecond));
            CHECK(simulation.particles().size() == 50);
        }
    }

    TEST_CASE("ages and moves a particle born within a step by the rest of it")
    {
        const ParticleEmitter emitter{ .rate = 2.0f, .lifetime = 10.0f, .speed = 4.0f, .coneAngle = 0.0f };
        Simulation simulation{ 1 };
        simulation.step(emitter, origin, 1.0f); // Births at 0.25 s and 0.75 s
        const auto particles = simulation.particles();
        REQUIRE(particles.size() == 2);
        CHECK(math::nearlyEqual(particles[0].age, 0.75f));
        CHECK(math::nearlyEqual(particles[1].age, 0.25f));
        CHECK(math::nearlyEqual(particles[0].position, math::Float3{ 0.0f, 3.0f, 0.0f }));
        CHECK(math::nearlyEqual(particles[1].position, math::Float3{ 0.0f, 1.0f, 0.0f }));
    }

    TEST_CASE("fires the emitter's burst once, at the start of its first step")
    {
        const ParticleEmitter emitter{ .rate = 0.0f, .burst = 8, .lifetime = 10.0f };
        Simulation simulation{ 1 };
        simulation.step(emitter, origin, 0.5f);
        REQUIRE(simulation.particles().size() == 8);
        CHECK(simulation.particles()[0].age == 0.5f);
        steps(simulation, emitter, 5, 0.5f);
        CHECK(simulation.particles().size() == 8);
        CHECK(simulation.emitting());
    }

    TEST_CASE("never passes the budget and kills no particle early for a new one")
    {
        const ParticleEmitter emitter{ .rate = 1e9f, .burst = 10, .maxParticles = 20, .lifetime = 1.0f };
        Simulation simulation{ 1 };
        simulation.step(emitter, origin, 0.1f);
        REQUIRE(simulation.particles().size() == 20);
        const math::Float3 oldest = simulation.particles()[0].velocity; // No acceleration: it keeps it
        for (int i = 0; i < 30; ++i)
        {
            simulation.step(emitter, origin, 0.1f);
            simulation.burst(emitter, origin, 5);
            CHECK(simulation.particles().size() == 20);
            if (i < 8) // Until 0.9 s
                CHECK(simulation.particles()[0].velocity == oldest);
        }
    }

    TEST_CASE("fills the budget at an infinite rate and recovers from it")
    {
        ParticleEmitter emitter{ .rate = std::numeric_limits<float>::infinity(), .maxParticles = 20, .lifetime = 0.5f };
        Simulation simulation{ 1 };
        simulation.step(emitter, origin, 0.1f);
        CHECK(simulation.particles().size() == 20);
        emitter.rate = 10.0f;
        steps(simulation, emitter, 20, 0.1f);
        CHECK(simulation.particles().size() == 5);
    }

    TEST_CASE("lets the live particles live on under a lowered budget")
    {
        ParticleEmitter emitter{ .rate = 100.0f, .maxParticles = 20, .lifetime = 10.0f };
        Simulation simulation{ 1 };
        simulation.step(emitter, origin, 1.0f);
        REQUIRE(simulation.particles().size() == 20);
        emitter.maxParticles = 5;
        simulation.step(emitter, origin, 1.0f);
        simulation.burst(emitter, origin, 3);
        CHECK(simulation.particles().size() == 20);
    }

    TEST_CASE("gives no particles without a budget or a lifetime")
    {
        ParticleEmitter emitter{ .rate = 100.0f, .burst = 10 };
        SUBCASE("a budget of 0")
        {
            emitter.maxParticles = 0;
        }
        SUBCASE("a lifetime of 0")
        {
            emitter.lifetime = 0.0f;
        }
        SUBCASE("a negative lifetime")
        {
            emitter.lifetime = -1.0f;
        }
        Simulation simulation{ 1 };
        steps(simulation, emitter, 10, 0.1f);
        simulation.burst(emitter, origin, 10);
        CHECK(simulation.particles().empty());
    }

    TEST_CASE("keeps lifetimes, speeds, places, frames and directions in their ranges")
    {
        ParticleEmitter emitter = quiet();
        emitter.maxParticles = 4000;
        emitter.lifetime = 2.0f;
        emitter.lifetimeVariation = 0.25f;
        emitter.speed = 4.0f;
        emitter.speedVariation = 0.5f;
        emitter.coneAngle = math::radians(30.0f);
        emitter.radius = 0.5f;
        emitter.flipbookColumns = 3;
        emitter.flipbookRows = 2;
        Simulation simulation{ 1 };
        simulation.burst(emitter, turned, 4000);
        REQUIRE(simulation.particles().size() == 4000);

        float shortest = 100.0f;
        float longest = 0.0f;
        float slowest = 100.0f;
        float fastest = 0.0f;
        float farthest = 0.0f;
        float narrowest = 1.0f; // The smallest cosine to the axis
        std::set<std::uint32_t> frames;
        const math::Float3 axis = math::forward(turned.rotation);
        for (const Particle& particle : simulation.particles())
        {
            const float speed = math::length(particle.velocity);
            shortest = math::min(shortest, particle.lifetime);
            longest = math::max(longest, particle.lifetime);
            slowest = math::min(slowest, speed);
            fastest = math::max(fastest, speed);
            farthest = math::max(farthest, math::distance(particle.position, turned.location));
            narrowest = math::min(narrowest, math::dot(particle.velocity, axis) / speed);
            frames.insert(particle.frame);
        }
        // Within the range, and close to both of its ends
        CHECK(shortest >= 1.5f);
        CHECK(shortest < 1.51f);
        CHECK(longest <= 2.5f);
        CHECK(longest > 2.49f);
        CHECK(slowest >= 2.0f - 1e-4f);
        CHECK(slowest < 2.02f);
        CHECK(fastest <= 6.0f + 1e-4f);
        CHECK(fastest > 5.98f);
        CHECK(farthest <= 0.5f + 1e-4f);
        CHECK(farthest > 0.49f);
        CHECK(narrowest >= std::cos(emitter.coneAngle) - 1e-4f);
        CHECK(narrowest < std::cos(emitter.coneAngle) + 1e-3f);
        CHECK(frames == std::set<std::uint32_t>{ 0, 1, 2, 3, 4, 5 });
    }

    TEST_CASE("reaches every direction evenly with a cone of 180 degrees")
    {
        ParticleEmitter emitter = quiet();
        emitter.maxParticles = 8000;
        emitter.coneAngle = math::radians(180.0f);
        Simulation simulation{ 1 };
        simulation.burst(emitter, origin, 8000);

        std::array<int, 8> octants{};
        for (const Particle& particle : simulation.particles())
        {
            const math::Float3 v = particle.velocity;
            ++octants[(v.x > 0.0f ? 1u : 0u) + (v.y > 0.0f ? 2u : 0u) + (v.z > 0.0f ? 4u : 0u)];
        }
        for (const int count : octants)
        {
            CHECK(count > 850);
            CHECK(count < 1150);
        }
    }

    TEST_CASE("sends every particle along the forward axis with a cone of 0")
    {
        ParticleEmitter emitter = quiet();
        emitter.coneAngle = 0.0f;
        emitter.speed = 2.0f;
        Simulation simulation{ 1 };
        simulation.burst(emitter, turned, 10);
        for (const Particle& particle : simulation.particles())
        {
            CHECK(math::nearlyEqual(particle.velocity, math::Float3{ -2.0f, 0.0f, 0.0f }));
            CHECK(particle.position == turned.location);
        }
    }

    TEST_CASE("stops a non-looping emitter after its duration and is done once its last particle died")
    {
        const ParticleEmitter emitter{ .rate = 10.0f, .loop = false, .duration = 0.5f, .lifetime = 1.0f };
        Simulation simulation{ 1 };
        steps(simulation, emitter, 4, 0.1f);
        CHECK(simulation.emitting());
        steps(simulation, emitter, 2, 0.1f); // 0.6 s
        CHECK_FALSE(simulation.emitting());
        CHECK(simulation.particles().size() == 5);
        CHECK_FALSE(simulation.done());
        steps(simulation, emitter, 8, 0.1f); // 1.4 s: the last one, born at 0.45 s, still lives
        CHECK(simulation.particles().size() == 1);
        CHECK_FALSE(simulation.done());
        steps(simulation, emitter, 1, 0.1f);
        CHECK(simulation.done());
    }

    TEST_CASE("emits only up to its duration within a longer step")
    {
        const ParticleEmitter emitter{ .rate = 10.0f, .loop = false, .duration = 0.5f, .lifetime = 10.0f };
        Simulation simulation{ 1 };
        simulation.step(emitter, origin, 2.0f);
        CHECK_FALSE(simulation.emitting());
        REQUIRE(simulation.particles().size() == 5);
        CHECK(math::nearlyEqual(simulation.particles().front().age, 1.95f));
        CHECK(math::nearlyEqual(simulation.particles().back().age, 1.55f));
    }

    TEST_CASE("fires only its burst with a duration of 0")
    {
        const ParticleEmitter emitter{ .rate = 1000.0f, .burst = 6, .loop = false, .duration = 0.0f, .lifetime = 1.0f };
        Simulation simulation{ 1 };
        simulation.step(emitter, origin, 0.1f);
        CHECK(simulation.particles().size() == 6);
        CHECK_FALSE(simulation.emitting());
    }

    TEST_CASE("moves a particle by its acceleration and drag, the velocity first")
    {
        ParticleEmitter emitter = quiet();
        emitter.lifetime = 10.0f;
        emitter.speed = 3.0f;
        emitter.coneAngle = 0.0f;
        emitter.acceleration = { 0.0f, 0.0f, -10.0f };
        Simulation simulation{ 1 };
        simulation.burst(emitter, origin, 1);

        SUBCASE("the acceleration alone")
        {
            simulation.step(emitter, origin, 0.5f); // v = (0, 3, -5)
            simulation.step(emitter, origin, 0.5f); // v = (0, 3, -10)
            CHECK(math::nearlyEqual(simulation.particles()[0].velocity, math::Float3{ 0.0f, 3.0f, -10.0f }));
            CHECK(math::nearlyEqual(simulation.particles()[0].position, math::Float3{ 0.0f, 3.0f, -7.5f }));
        }
        SUBCASE("with drag")
        {
            emitter.drag = 2.0f;
            simulation.step(emitter, origin, 0.5f); // v = (0, 3, -5) / 2
            simulation.step(emitter, origin, 0.5f); // v = (0, 1.5, -7.5) / 2
            CHECK(math::nearlyEqual(simulation.particles()[0].velocity, math::Float3{ 0.0f, 0.75f, -3.75f }));
            CHECK(math::nearlyEqual(simulation.particles()[0].position, math::Float3{ 0.0f, 1.125f, -3.125f }));
        }
        SUBCASE("a drag that a step can't turn around")
        {
            emitter.acceleration = math::Float3{ 0.0f };
            emitter.drag = 100.0f;
            simulation.step(emitter, origin, 1.0f);
            CHECK(simulation.particles()[0].velocity.y > 0.0f);
            CHECK(simulation.particles()[0].velocity.y < 0.1f);
        }
    }

    TEST_CASE("keeps particles in the emitter's space with worldSpace off, the acceleration in the world's")
    {
        ParticleEmitter emitter = quiet();
        emitter.lifetime = 10.0f;
        emitter.speed = 2.0f;
        emitter.coneAngle = 0.0f;
        emitter.worldSpace = false;
        emitter.acceleration = { 4.0f, 0.0f, 0.0f };
        Simulation simulation{ 1 };
        simulation.burst(emitter, turned, 1);
        CHECK(simulation.particles()[0].position == math::Float3{ 0.0f });
        CHECK(math::nearlyEqual(simulation.particles()[0].velocity, math::Float3{ 0.0f, 2.0f, 0.0f }));

        // The world's x is the turned emitter's -y
        simulation.step(emitter, turned, 0.25f);
        CHECK(math::nearlyEqual(simulation.particles()[0].velocity, math::Float3{ 0.0f, 1.0f, 0.0f }));
        CHECK(math::nearlyEqual(simulation.particles()[0].position, math::Float3{ 0.0f, 0.25f, 0.0f }));
    }

    TEST_CASE("leaves particles where they were born with worldSpace on")
    {
        ParticleEmitter emitter = quiet();
        emitter.lifetime = 10.0f;
        emitter.speed = 0.0f;
        Simulation simulation{ 1 };
        simulation.burst(emitter, turned, 1);
        simulation.step(emitter, origin, 0.5f);
        CHECK(simulation.particles()[0].position == turned.location);
    }

    TEST_CASE("changes nothing in a step of 0")
    {
        const ParticleEmitter emitter{ .rate = 100.0f, .burst = 5, .loop = false, .duration = 0.2f };
        Simulation simulation{ 1 };
        simulation.step(emitter, origin, 0.0f);
        CHECK(simulation.particles().empty());

        Simulation reference{ 1 };
        for (int i = 0; i < 5; ++i)
        {
            simulation.step(emitter, origin, 0.05f);
            simulation.step(emitter, origin, 0.0f);
            simulation.step(emitter, origin, -1.0f);
            reference.step(emitter, origin, 0.05f);
        }
        REQUIRE_FALSE(reference.particles().empty());
        CHECK(same(simulation, reference));
        CHECK(simulation.emitting() == reference.emitting());
    }

    TEST_CASE("leaves only what is still alive after a step of 5 s")
    {
        ParticleEmitter emitter{ .rate = 10.0f, .burst = 5, .lifetime = 1.0f };
        SUBCASE("with room for all that were due") {}
        SUBCASE("with room for only those that still live")
        {
            emitter.maxParticles = 10;
        }
        Simulation simulation{ 1 };
        simulation.step(emitter, origin, 5.0f);
        CHECK(simulation.particles().size() == 10);
        for (const Particle& particle : simulation.particles())
            CHECK(particle.age < 1.0f);
    }

    TEST_CASE("lets its particles live on after stop")
    {
        const ParticleEmitter emitter{ .rate = 10.0f, .burst = 3, .lifetime = 1.0f };
        Simulation simulation{ 1 };
        simulation.step(emitter, origin, 0.5f);
        REQUIRE(simulation.particles().size() == 8);
        simulation.stop();
        CHECK_FALSE(simulation.emitting());
        CHECK_FALSE(simulation.done());
        simulation.step(emitter, origin, 0.25f);
        CHECK(simulation.particles().size() == 8);
        simulation.step(emitter, origin, 1.0f);
        CHECK(simulation.done());
    }

    TEST_CASE("fires no burst when it is stopped before its first step")
    {
        const ParticleEmitter emitter{ .burst = 3 };
        Simulation simulation{ 1 };
        simulation.stop();
        simulation.step(emitter, origin, 0.1f);
        CHECK(simulation.done());
    }

    TEST_CASE("starts over with its burst after restart")
    {
        const ParticleEmitter emitter{ .rate = 10.0f, .burst = 3, .loop = false, .duration = 0.5f, .lifetime = 10.0f };
        Simulation simulation{ 1 };
        simulation.step(emitter, origin, 1.0f);
        REQUIRE(simulation.particles().size() == 8);
        REQUIRE_FALSE(simulation.emitting());
        simulation.restart();
        CHECK(simulation.emitting());
        CHECK(simulation.particles().empty());
        simulation.step(emitter, origin, 1.0f);
        CHECK(simulation.particles().size() == 8);
        CHECK_FALSE(simulation.emitting());
    }

    TEST_CASE("gives birth to a burst at once, stopped or not")
    {
        const ParticleEmitter emitter = quiet();
        Simulation simulation{ 1 };
        simulation.stop();
        simulation.burst(emitter, turned, 7);
        REQUIRE(simulation.particles().size() == 7);
        CHECK(simulation.particles()[0].age == 0.0f);
        CHECK(simulation.particles()[0].position == turned.location);
        CHECK_FALSE(simulation.emitting());
        CHECK_FALSE(simulation.done());
    }
}
