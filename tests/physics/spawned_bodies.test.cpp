#include <doctest/doctest.h>

import std;
import aegis.assets.data;
import aegis.math;
import aegis.physics;
import aegis.reflect;
import aegis.scripting;
import aegis.serialize;
import aegis.world;

// ScriptContext::spawn and the calls of aegis.physics together: a Spawner over serialize::instantiate stands in for the
// engine's, which instantiates through the asset library the same way.
namespace
{
using namespace aegis;

constexpr assets::AssetId BALL_SCENE{ 0xba11 };
constexpr float STEP{ world::FixedStep::DEFAULT_STEP_SEC };
constexpr math::Float3 START{ 1.0f, 2.0f, 30.0f };
constexpr math::Float3 THROW{ 3.0f, 0.0f, 4.0f };

// One small ball that keeps its velocity: no damping, no gravity
constexpr std::string_view BALL_TEXT{ R"({
  "type": "Scene",
  "id": "000000000000ba11",
  "version": 1,
  "types": { "Collider": 1, "RigidBody": 1, "Transform": 1 },
  "entities": [
    {
      "id": "00000000000000b1",
      "name": "Ball",
      "components": {
        "Collider": { "shape": "Sphere", "radius": 0.01 },
        "RigidBody": { "linearDamping": 0, "gravityFactor": 0 }
      }
    }
  ]
}
)" };

class BallSpawner final : public scripting::Spawner
{
public:
    explicit BallSpawner(const reflect::TypeRegistry& types) :
        m_types{ types }
    {
        auto parsed = serialize::parseScene(BALL_TEXT, types);
        REQUIRE(parsed.has_value());
        m_scene = assets::AssetRef<serialize::Scene>::ready(BALL_SCENE, std::make_shared<serialize::Scene>(std::move(*parsed)));
    }

    auto spawn(world::World& world, assets::AssetId, world::Entity parent) -> std::expected<world::Entity, std::string> override
    {
        auto holder = serialize::instantiate(world.registry(), m_types, m_scene, parent);
        if (!holder)
            return std::unexpected{ holder.error().message };
        return *holder;
    }

private:
    const reflect::TypeRegistry& m_types;
    assets::AssetRef<serialize::Scene> m_scene;
};

// Spawns a ball and throws it, once, both in the first run of one hook
struct BallThrower : scripting::Script
{
    bool inFixedUpdate{ false };
    world::Entity ball;
    bool thrown{ false };           // What setLinearVelocity returned
    std::uint64_t stepsBefore{ 0 }; // The fixed steps that ran before the one that makes the ball's body

    void onFixedUpdate(scripting::ScriptContext& context, float) override
    {
        if (inFixedUpdate && !ball)
            throwBall(context, context.time().steps - 1); // The running step counts already
    }

    void onUpdate(scripting::ScriptContext& context, float) override
    {
        if (!inFixedUpdate && !ball)
            throwBall(context, context.time().steps);
    }

private:
    void throwBall(scripting::ScriptContext& context, std::uint64_t steps)
    {
        auto& registry = context.registry();
        const auto holder = context.spawn(BALL_SCENE, {}, Transform{ .location = START });
        REQUIRE(holder);
        // The holder has no body: the ball is below it
        for (const auto entity : registry.subtree(holder))
        {
            if (registry.has<physics::RigidBody>(entity))
                ball = entity;
        }
        REQUIRE(ball);
        thrown = physics::setLinearVelocity(Entity{ registry, ball }, THROW);
        stepsBefore = steps;
    }
};
}

TEST_SUITE("physics spawned bodies")
{
    TEST_CASE("a ball a script spawns and throws in one hook flies from its first step, at any frame rate")
    {
        reflect::TypeRegistry types;
        REQUIRE(world::registerComponents(types).has_value());
        REQUIRE(physics::registerComponents(types).has_value());
        REQUIRE(scripting::registerScript<BallThrower>(types, "BallThrower"));
        BallSpawner spawner{ types };

        for (const bool inFixedUpdate : { false, true })
        {
            for (const float frameRate : { 30.0f, 60.0f, 144.0f, 240.0f })
            {
                CAPTURE(inFixedUpdate);
                CAPTURE(frameRate);
                world::World world;
                world.addSystem<scripting::ScriptSystem>(); // Before the physics, as in the engine
                world.addSystem<physics::PhysicsSystem>();
                world.addSystem<world::TransformSystem>();
                auto& registry = world.registry();
                registry.setContext<scripting::Spawner>(spawner);
                const auto entity = registry.create("Thrower");
                REQUIRE(scripting::attachScript(registry, types, entity, "BallThrower"));
                auto& script = *dynamic_cast<BallThrower*>(registry.get<scripting::Scripts>(entity).entries[0].script.get());
                script.inFixedUpdate = inFixedUpdate;
                world.begin();

                // Until the first step after the throw ran
                for (int frame = 0; frame < 20 && (!script.ball || world.time().steps == script.stepsBefore); ++frame)
                    world.update(1.0f / frameRate);
                REQUIRE(script.ball);
                CHECK(script.thrown);
                for (int frame = 0; frame < 10; ++frame)
                {
                    const auto velocity = physics::linearVelocity(Entity{ registry, script.ball });
                    REQUIRE(velocity.has_value());
                    CHECK(math::length(*velocity - THROW) < 1.0e-4f);
                    const auto flown = static_cast<float>(world.time().steps - script.stepsBefore) * STEP;
                    CHECK(physics::overlapSphere(registry, START + THROW * flown, 0.01f) == std::vector{ Entity{ registry, script.ball } });
                    world.update(1.0f / frameRate);
                }
            }
        }
    }
}
