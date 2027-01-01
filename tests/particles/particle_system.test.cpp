#include <doctest/doctest.h>

import std;
import aegis.assets.data;
import aegis.math;
import aegis.particles;
import aegis.world;
import test_support;

namespace math = aegis::math;
namespace particles = aegis::particles;

using aegis::particles::EmitterState;
using aegis::particles::ParticleEmitter;
using aegis::particles::ParticleSystem;
using aegis::world::Entity;
using aegis::world::UpdateMode;
using test_support::LogCapture;

namespace
{
constexpr float step{ 0.125f };

// A world as the engine sets it up, as far as particles need it. The caller begins it.
struct Fixture
{
    aegis::world::World world;

    Fixture() { addSystems(); }

    void addSystems()
    {
        world.addSystem<aegis::world::TransformSystem>();
        world.addSystem<ParticleSystem>();
    }

    auto registry() -> aegis::world::Registry& { return world.registry(); }

    auto add(ParticleEmitter emitter, const math::Float3& location = math::Float3{ 0.0f }) -> Entity
    {
        const auto entity = registry().create("Emitter", location);
        registry().add<ParticleEmitter>(entity, std::move(emitter));
        return entity;
    }

    void run(int updates, UpdateMode mode = UpdateMode::Play)
    {
        for (int i = 0; i < updates; ++i)
            world.update(step, mode);
    }

    auto live(Entity entity) -> std::span<const particles::Particle> { return registry().get<EmitterState>(entity).simulation.particles(); }
    auto count(Entity entity) -> std::size_t { return live(entity).size(); }
};

// 8 particles a second, one per update, each living half a second
auto stream() -> ParticleEmitter
{
    return { .rate = 8.0f, .lifetime = 0.5f, .seed = 1 };
}

// 5 particles at once that live 'lifetime' seconds
auto puff(float lifetime = 0.25f) -> ParticleEmitter
{
    return { .rate = 0.0f, .burst = 5, .loop = false, .duration = 0.0f, .lifetime = lifetime, .seed = 1 };
}

auto waiting(ParticleEmitter emitter) -> ParticleEmitter
{
    emitter.playOnBegin = false;
    return emitter;
}

// The calls that do something to an entity's emitter, by what their warning says can't be done
constexpr std::array<std::pair<std::string_view, bool (*)(aegis::Entity)>, 3> calls{ {
    { "play", [](aegis::Entity entity) { return particles::play(entity); } },
    { "stop", [](aegis::Entity entity) { return particles::stop(entity); } },
    { "burst", [](aegis::Entity entity) { return particles::burst(entity, 3); } },
} };
}

TEST_SUITE("particles::ParticleSystem")
{
    TEST_CASE("starts an emitter with playOnBegin on begin, or when it is added later")
    {
        Fixture f;
        const auto first = f.add(stream());
        f.world.begin();
        f.run(2);
        CHECK(f.count(first) == 2);

        const auto later = f.add(stream(), { 1.0f, 2.0f, 3.0f });
        f.run(1);
        REQUIRE(f.count(later) == 1);
        // Born where the entity is, although its global transform was new in this update
        CHECK(math::length(f.live(later)[0].position - math::Float3{ 1.0f, 2.0f, 3.0f }) < 0.2f);
    }

    TEST_CASE("lets an emitter without playOnBegin wait for play, which also starts one over")
    {
        Fixture f;
        const auto entity = f.add(waiting(puff(100.0f)));
        f.world.begin();
        CHECK_FALSE(particles::isAlive(aegis::Entity{ f.registry(), entity }));
        f.run(2);
        CHECK(f.count(entity) == 0);
        CHECK_FALSE(particles::isAlive(aegis::Entity{ f.registry(), entity }));

        particles::play(aegis::Entity{ f.registry(), entity });
        CHECK(particles::isAlive(aegis::Entity{ f.registry(), entity }));
        f.run(3);
        REQUIRE(f.count(entity) == 5);
        CHECK(f.live(entity)[0].age == doctest::Approx(3 * step));

        particles::play(aegis::Entity{ f.registry(), entity });
        f.run(1);
        REQUIRE(f.count(entity) == 5);
        CHECK(f.live(entity)[0].age == doctest::Approx(step));
    }

    TEST_CASE("lets the particles end after stop")
    {
        Fixture f;
        const auto entity = f.add(stream());
        f.world.begin();
        f.run(2);
        particles::stop(aegis::Entity{ f.registry(), entity });
        f.run(1);
        CHECK(f.count(entity) == 2);
        CHECK(particles::isAlive(aegis::Entity{ f.registry(), entity }));
        f.run(4);
        CHECK(f.count(entity) == 0);
        CHECK_FALSE(particles::isAlive(aegis::Entity{ f.registry(), entity }));
    }

    TEST_CASE("plays, stops and bursts an emitter it has not seen yet")
    {
        Fixture f;
        f.world.begin();
        const auto played = f.add(waiting(stream()));
        const auto stopped = f.add(stream());
        const auto burst = f.add(waiting(stream()), { 1.0f, 2.0f, 3.0f });
        CHECK(particles::isAlive(aegis::Entity{ f.registry(), stopped }));
        particles::play(aegis::Entity{ f.registry(), played });
        particles::stop(aegis::Entity{ f.registry(), stopped });
        particles::burst(aegis::Entity{ f.registry(), burst }, 3);
        CHECK(particles::isAlive(aegis::Entity{ f.registry(), played }));
        CHECK_FALSE(particles::isAlive(aegis::Entity{ f.registry(), stopped }));
        CHECK(particles::isAlive(aegis::Entity{ f.registry(), burst }));

        f.run(2);
        CHECK(f.count(played) == 2);
        CHECK(f.count(stopped) == 0);
        REQUIRE(f.count(burst) == 3); // Its burst alone: it still waits for play
        CHECK(math::length(f.live(burst)[0].position - math::Float3{ 1.0f, 2.0f, 3.0f }) < 0.5f);
    }

    TEST_CASE("shows a burst that lives shorter than the update, with the room of the particles that ended in it")
    {
        Fixture f;
        auto emitter = waiting(puff(step * 0.5f));
        emitter.maxParticles = 8;
        const auto entity = f.add(emitter);
        f.world.begin();
        for (int shot = 0; shot < 3; ++shot)
        {
            particles::burst(aegis::Entity{ f.registry(), entity }, 8);
            f.run(1);
            REQUIRE(f.count(entity) == 8);
            CHECK(f.live(entity)[0].age == 0.0f);
        }
        f.run(1);
        CHECK(f.count(entity) == 0);
    }

    TEST_CASE("refuses an entity without an emitter, a destroyed one and a null one, warning once")
    {
        Fixture f;
        const aegis::Entity plain{ f.registry(), f.registry().create("Plain") };
        const aegis::Entity gone{ f.registry(), f.add(stream()) };
        f.registry().destroyKeepingChildren(gone);
        const aegis::Entity none{ f.registry(), {} };
        for (const auto& [name, call] : calls)
        {
            CAPTURE(name);
            for (const auto& [entity, warning] : { std::pair{ plain, std::format("Cannot {} the particles: it has no ParticleEmitter (entity 'Plain')", name) },
                     { gone, std::format("Cannot {} the particles: the entity is null or gone (an entity that is gone)", name) },
                     { none, std::format("Cannot {} the particles: the entity is null or gone", name) } })
            {
                const LogCapture log;
                for (int i = 0; i < 10; ++i)
                    CHECK_FALSE(call(entity));
                CHECK(log.warnings == std::vector{ warning });
            }
            CHECK_FALSE(call(aegis::Entity{}));
        }
        CHECK_FALSE(plain.has<EmitterState>());

        const LogCapture log; // A question never warns
        for (const auto entity : { plain, gone, none, aegis::Entity{} })
            CHECK_FALSE(particles::isAlive(entity));
        CHECK(log.warnings.empty());
    }

    TEST_CASE("warns once of a world without a ParticleSystem, whatever is asked of it")
    {
        aegis::world::World bare;
        const aegis::Entity entity{ bare.registry(), bare.registry().create("Emitter") };
        entity.add<ParticleEmitter>();
        const LogCapture log;
        for (int i = 0; i < 10; ++i)
        {
            for (const auto& [name, call] : calls)
                CHECK_FALSE(call(entity));
        }
        CHECK(log.warnings == std::vector<std::string>{ "This world has no particles: it has no ParticleSystem" });
        CHECK_FALSE(particles::isAlive(entity));
        CHECK_FALSE(entity.has<EmitterState>());
    }

    TEST_CASE("takes play, stop and a burst, of nothing too, without a warning")
    {
        Fixture f;
        const aegis::Entity entity{ f.registry(), f.add(stream()) };
        const LogCapture log;
        for (const auto& [name, call] : calls)
            CHECK(call(entity));
        CHECK(particles::burst(entity, 0));
        CHECK(log.warnings.empty());
    }

    TEST_CASE("holds the particles at a time scale of 0 and in a paused play")
    {
        Fixture f;
        const auto entity = f.add(stream());
        f.world.begin();
        f.run(2);
        const auto before = f.live(entity)[0];
        const auto held = [&] {
            const auto now = f.live(entity);
            return now.size() == 2 && now[0].age == before.age && now[0].position == before.position;
        };

        f.world.setTimeScale(0.0f);
        particles::burst(aegis::Entity{ f.registry(), entity }, 3);
        f.run(5);
        CHECK(held());

        f.world.setTimeScale(1.0f);
        f.run(5, UpdateMode::Edit);
        CHECK(held());

        f.run(1);
        CHECK(f.count(entity) == 6); // And the burst, and the stream's next
    }

    TEST_CASE("holds the emitters of a scene that is loaded while play is paused until it plays on")
    {
        Fixture f;
        f.world.begin();
        f.run(1);
        f.world.reset();
        f.addSystems();
        const auto playing = f.add(stream());
        const auto unplayed = f.add(waiting(stream()));
        f.world.begin(UpdateMode::Edit);
        f.run(3, UpdateMode::Edit);
        CHECK_FALSE(f.registry().has<EmitterState>(playing));

        f.world.begin();
        f.run(2);
        CHECK(f.count(playing) == 2);
        CHECK(f.count(unplayed) == 0);
        CHECK_FALSE(particles::isAlive(aegis::Entity{ f.registry(), unplayed }));
    }

    TEST_CASE("destroys the entity of a done emitter with destroyWhenDone, and what is below it, in Play")
    {
        Fixture f;
        auto emitter = puff();
        emitter.destroyWhenDone = true;
        const auto entity = f.add(emitter);
        const auto child = f.registry().create("Child");
        REQUIRE(f.registry().setParent(child, entity));
        const auto unplayed = f.add(waiting(emitter));
        f.world.begin();
        f.run(1);
        CHECK(f.registry().valid(entity));
        f.run(3);
        CHECK_FALSE(f.registry().valid(entity));
        CHECK_FALSE(f.registry().valid(child));

        // One that waits for play is not done, nor after a burst of nothing
        particles::burst(aegis::Entity{ f.registry(), unplayed }, 0);
        f.run(2);
        REQUIRE(f.registry().valid(unplayed));
        particles::play(aegis::Entity{ f.registry(), unplayed });
        f.run(4);
        CHECK_FALSE(f.registry().valid(unplayed));
    }

    TEST_CASE("keeps the entity of a done emitter that is started again, or loses destroyWhenDone, before it is destroyed")
    {
        Fixture f;
        auto emitter = puff();
        emitter.destroyWhenDone = true;
        const auto ended = f.add(emitter);
        const auto played = f.add(emitter);
        const auto burst = f.add(emitter);
        const auto kept = f.add(emitter);
        f.world.begin();
        while (particles::isAlive(aegis::Entity{ f.registry(), ended }))
            f.run(1);
        REQUIRE(f.registry().valid(ended)); // Found done by this update, destroyed by the next
        particles::play(aegis::Entity{ f.registry(), played });
        particles::burst(aegis::Entity{ f.registry(), burst }, 3);
        f.registry().get<ParticleEmitter>(kept).destroyWhenDone = false;

        f.run(1);
        CHECK_FALSE(f.registry().valid(ended));
        REQUIRE(f.registry().valid(played));
        CHECK(f.count(played) == 5);
        REQUIRE(f.registry().valid(burst));
        CHECK(f.count(burst) == 3);
        CHECK(f.registry().valid(kept));

        f.run(4);
        CHECK_FALSE(f.registry().valid(played));
        CHECK_FALSE(f.registry().valid(burst));
        CHECK(f.registry().valid(kept));
    }

    TEST_CASE("destroys a stopped emitter with destroyWhenDone once its last particle died")
    {
        Fixture f;
        auto emitter = stream();
        emitter.destroyWhenDone = true;
        const auto entity = f.add(emitter);
        f.world.begin();
        f.run(10);
        REQUIRE(f.registry().valid(entity));
        particles::stop(aegis::Entity{ f.registry(), entity });
        f.run(2);
        CHECK(f.registry().valid(entity));
        f.run(4);
        CHECK_FALSE(f.registry().valid(entity));
    }

    TEST_CASE("previews in Edit: plays every emitter, starts a done one over and destroys none")
    {
        Fixture f;
        auto emitter = waiting(puff());
        emitter.destroyWhenDone = true;
        const auto entity = f.add(emitter);
        f.world.begin(UpdateMode::Edit);
        int starts = 0;
        for (int i = 0; i < 12; ++i)
        {
            f.run(1, UpdateMode::Edit);
            REQUIRE(f.registry().valid(entity));
            if (f.count(entity) == 5 && f.live(entity)[0].age == doctest::Approx(step))
                ++starts;
        }
        CHECK(starts >= 3);
    }

    TEST_CASE("starts an edited emitter over in Edit, not in Play")
    {
        for (const auto mode : { UpdateMode::Edit, UpdateMode::Play })
        {
            CAPTURE(static_cast<int>(mode));
            Fixture f;
            const auto entity = f.add(puff(100.0f));
            f.world.begin(mode);
            f.run(4, mode);
            CHECK(f.live(entity)[0].age == doctest::Approx(4 * step));

            f.registry().get<ParticleEmitter>(entity).startSize = 2.0f;
            f.run(1, mode);
            REQUIRE(f.count(entity) == 5);
            CHECK(f.live(entity)[0].age == doctest::Approx(mode == UpdateMode::Edit ? step : 5 * step));

            // It is one edit: the next update goes on
            f.run(1, mode);
            CHECK(f.live(entity)[0].age == doctest::Approx(mode == UpdateMode::Edit ? 2 * step : 6 * step));
        }
    }

    TEST_CASE("gives the particles of an edited seed in Edit")
    {
        Fixture f;
        auto emitter = puff(100.0f);
        const auto edited = f.add(emitter);
        emitter.seed = 7;
        const auto fresh = f.add(emitter);
        f.world.begin(UpdateMode::Edit);
        f.run(1, UpdateMode::Edit);
        const auto expected = f.live(fresh)[0].velocity;
        CHECK_FALSE(f.live(edited)[0].velocity == expected);

        f.registry().get<ParticleEmitter>(edited).seed = 7;
        f.run(1, UpdateMode::Edit);
        CHECK(f.live(edited)[0].velocity == expected);
    }

    TEST_CASE("gives emitters without a seed particles of their own, the same in every run")
    {
        const auto run = [] {
            Fixture f;
            auto emitter = puff(100.0f);
            emitter.seed = 0;
            const auto a = f.add(emitter);
            const auto b = f.add(emitter);
            f.world.begin();
            f.run(1);
            return std::pair{ f.live(a)[0].velocity, f.live(b)[0].velocity };
        };
        const auto first = run();
        const auto second = run();
        CHECK_FALSE(first.first == first.second);
        CHECK(first.first == second.first);
        CHECK(first.second == second.second);
    }

    TEST_CASE("holds an emitter until its texture has loaded, and not for one that failed")
    {
        using aegis::assets::AssetId;
        using aegis::assets::AssetState;
        using aegis::assets::Texture;
        const auto slot = std::make_shared<aegis::assets::AssetSlot<Texture>>();
        auto emitter = stream();
        emitter.texture = aegis::assets::AssetRef<Texture>{ AssetId{ 0x5359 }, slot };

        Fixture f;
        const auto entity = f.add(emitter);
        f.world.begin();
        f.run(3);
        CHECK(f.count(entity) == 0);
        CHECK(particles::isAlive(aegis::Entity{ f.registry(), entity }));

        slot->state = AssetState::Failed;
        f.run(2);
        CHECK(f.count(entity) == 2);

        // Nor for a reference without a slot, which no load fills
        emitter.texture = aegis::assets::AssetRef<Texture>{ AssetId{ 0x5359 } };
        const auto unresolved = f.add(emitter);
        f.run(2);
        CHECK(f.count(unresolved) == 2);
    }

    TEST_CASE("drops an emitter's state with its component, its entity and a reset of the world")
    {
        Fixture f;
        const auto removed = f.add(stream());
        const auto destroyed = f.add(stream());
        const auto kept = f.add(stream());
        f.world.begin();
        f.run(2);
        const auto states = [&] { return std::ranges::distance(f.registry().view<EmitterState>()); };
        CHECK(states() == 3);

        f.registry().remove<ParticleEmitter>(removed);
        CHECK_FALSE(f.registry().has<EmitterState>(removed));
        f.registry().destroyKeepingChildren(destroyed);
        CHECK(states() == 1);
        CHECK(f.count(kept) == 2);

        f.world.reset();
        CHECK(states() == 0);

        // Set up again, as for the next scene
        f.addSystems();
        const auto next = f.add(stream());
        f.world.begin();
        f.run(1);
        CHECK(f.count(next) == 1);
    }
}
