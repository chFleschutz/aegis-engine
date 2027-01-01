#include <doctest/doctest.h>

import std;
import aegis.assets.data;
import aegis.game;
import aegis.math;
import aegis.physics;
import aegis.platform;
import aegis.reflect;
import aegis.scripting;
import aegis.serialize;
import aegis.world;

// The trial of docs/scripting.md: guide/pickup.cpp, door.cpp and projectile.cpp were written by an agent that had read
// only that guide, from the task at the top of each file, without these tests. They run here as the engine runs a game's
// scripts. What the files name is known by its registered name alone: the tests reach fields through the type registry.
namespace examples
{
void registerPickup(aegis::GameTypes& types);     // guide/pickup.cpp
void registerDoor(aegis::GameTypes& types);       // guide/door.cpp
void registerProjectile(aegis::GameTypes& types); // guide/projectile.cpp
}

namespace
{
using namespace aegis;

constexpr assets::AssetId BALL_SCENE{ 0xba11 };
constexpr float FAR_AWAY{ 20.0f };

// A ball that keeps its velocity: no damping, no gravity. Its mass isn't 1, so an impulse is no velocity.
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
        "RigidBody": { "mass": 2, "linearDamping": 0, "gravityFactor": 0 }
      }
    }
  ]
}
)" };

// Instantiates the ball's scene as the engine's spawner does, and nothing else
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

    auto spawn(world::World& world, assets::AssetId scene, world::Entity parent) -> std::expected<world::Entity, std::string> override
    {
        if (scene != BALL_SCENE)
            return std::unexpected{ std::string{ "no such scene" } };
        auto holder = serialize::instantiate(world.registry(), m_types, m_scene, parent);
        if (!holder)
            return std::unexpected{ holder.error().message };
        return *holder;
    }

private:
    const reflect::TypeRegistry& m_types;
    assets::AssetRef<serialize::Scene> m_scene;
};

// A game's types, the built-in ones a script here meets among them
struct Types
{
    reflect::TypeRegistry registry;

    explicit Types(void (*registerGame)(GameTypes& types))
    {
        REQUIRE(world::registerComponents(registry).has_value());
        REQUIRE(physics::registerComponents(registry).has_value());
        GameTypes types{ registry };
        registerGame(types);
        REQUIRE_MESSAGE(types.status().has_value(), (types.status() ? std::string{} : types.status().error().message));
        REQUIRE(registry.validate().has_value());
    }
};

// A playing world with the systems a game's scripts run among, on scripted input
class Game
{
public:
    explicit Game(void (*registerGame)(GameTypes& types), float frameRate) :
        m_types{ registerGame },
        m_state{ m_types.registry },
        m_spawner{ m_types.registry },
        m_frameSeconds{ 1.0f / frameRate }
    {
        platform::InputMap map;
        map.addAction("Use", { platform::Key::E });
        map.addAction("Fire", { platform::Key::F });
        m_input.setMap(std::move(map));
        m_world.addSystem<scripting::ScriptSystem>(m_input); // Before the physics, as in the engine
        m_world.addSystem<physics::PhysicsSystem>();
        m_world.addSystem<world::TransformSystem>();
        registry().setContext<scripting::GameState>(m_state);
        registry().setContext<scripting::Spawner>(m_spawner);
    }

    auto registry() -> world::Registry& { return m_world.registry(); }

    auto create(std::string name, const math::Float3& location) -> Entity
    {
        return Entity{ registry(), registry().create(std::move(name), location) };
    }

    // A character that floats at 'location' and walks where its desiredVelocity says
    auto createCharacter(std::string name, const math::Float3& location) -> Entity
    {
        const auto entity = create(std::move(name), location);
        entity.add<CharacterController>().gravityFactor = 0.0f;
        return entity;
    }

    void attach(Entity entity, std::string_view script)
    {
        const auto attached = scripting::attachScript(registry(), m_types.registry, entity, script);
        REQUIRE_MESSAGE(attached.has_value(), (attached ? std::string{} : attached.error().message));
    }

    // Writes a registered field of the entity's script, as a scene file does
    void set(Entity entity, std::string_view script, std::string_view field, const reflect::Value& value)
    {
        const auto& info = findField(script, field);
        const auto& entries = entity.get<scripting::Scripts>().entries;
        const auto entry = std::ranges::find(entries, script, &scripting::ScriptEntry::name);
        REQUIRE(entry != entries.end());
        const auto written = info.setter(entry->object, value);
        REQUIRE_MESSAGE(written.has_value(), (written ? std::string{} : written.error().message));
    }

    // A number, whichever kind the field has: the task leaves the type open
    void setNumber(Entity entity, std::string_view script, std::string_view field, int value)
    {
        switch (findField(script, field).kind)
        {
        case reflect::FieldKind::Int: return set(entity, script, field, static_cast<std::int64_t>(value));
        case reflect::FieldKind::UInt: return set(entity, script, field, static_cast<std::uint64_t>(value));
        case reflect::FieldKind::Double: return set(entity, script, field, static_cast<double>(value));
        default: return set(entity, script, field, static_cast<float>(value));
        }
    }

    void setEntity(Entity entity, std::string_view script, std::string_view field, Entity target)
    {
        set(entity, script, field, target.get<StableId>().value);
    }

    // The number in a field of a game state type
    auto stateNumber(std::string_view type, std::string_view field) -> double
    {
        std::optional<double> number;
        m_state.forEach([&](const reflect::TypeInfo& info, void* object) {
            if (info.name != type)
                return;
            const auto* found = info.findField(field);
            REQUIRE(found);
            number = std::visit([](const auto& value) -> double {
                if constexpr (std::is_arithmetic_v<std::remove_cvref_t<decltype(value)>>)
                    return static_cast<double>(value);
                else
                    return std::numeric_limits<double>::quiet_NaN();
            },
                found->getter(object));
        });
        REQUIRE(number.has_value());
        return *number;
    }

    void begin() { m_world.begin(); }

    // Runs 'seconds' of frames
    void run(float seconds)
    {
        const int frames = static_cast<int>(std::ceil(seconds / m_frameSeconds));
        for (int frame = 0; frame < frames; ++frame)
            update();
    }

    // Presses 'key', holds it for 'seconds' and releases it
    void press(platform::Key key, float seconds = 0.2f)
    {
        m_input.beginFrame();
        m_input.apply(platform::KeyEvent{ key, platform::KeyAction::Press });
        m_world.update(m_frameSeconds);
        run(seconds);
        m_input.beginFrame();
        m_input.apply(platform::KeyEvent{ key, platform::KeyAction::Release });
        m_world.update(m_frameSeconds);
    }

private:
    void update()
    {
        m_input.beginFrame();
        m_world.update(m_frameSeconds);
    }

    auto findField(std::string_view type, std::string_view field) const -> const reflect::FieldInfo&
    {
        const auto* info = m_types.registry.find(type);
        REQUIRE(info);
        const auto* found = info->findField(field);
        REQUIRE_MESSAGE(found, std::format("{} has no field {}", type, field));
        return *found;
    }

    Types m_types;
    scripting::GameState m_state;
    BallSpawner m_spawner;
    float m_frameSeconds;
    platform::InputState m_input;
    world::World m_world; // After what its systems and its context refer to
};

// Fewer frames than fixed steps, and more
constexpr std::array FRAME_RATES{ 20.0f, 60.0f, 144.0f };

// A sensor with the Pickup script, 1 m wide
auto createPickup(Game& game, const math::Float3& location, Entity player, int points) -> Entity
{
    const auto pickup = game.create("Pickup", location);
    pickup.add<Collider>(Collider{ .shape = BoxShape{}, .sensor = true });
    game.attach(pickup, "Pickup");
    game.setEntity(pickup, "Pickup", "player", player);
    game.setNumber(pickup, "Pickup", "points", points);
    return pickup;
}

auto heightOf(Entity entity) -> float
{
    return entity.worldLocation().z;
}

// Every ball that exists
auto balls(Game& game) -> std::vector<Entity>
{
    std::vector<Entity> found;
    for (const auto entity : game.registry().view<RigidBody>())
        found.push_back(Entity{ game.registry(), world::Entity{ entity } });
    return found;
}

// Whether the ball flies at 'speed' along 'direction' on the line from 'start', no further than it can be after 'seconds'
void checkFlies(Entity ball, const math::Float3& start, const math::Float3& direction, float speed, float seconds)
{
    const auto velocity = physics::linearVelocity(ball);
    REQUIRE(velocity.has_value());
    CHECK(math::length(*velocity - direction * speed) < 1.0e-3f);
    const auto flown = ball.worldLocation() - start;
    const float along = math::dot(flown, direction);
    CHECK(math::length(flown - direction * along) < 1.0e-3f);
    CHECK(along > 0.0f);
    CHECK(along < speed * seconds + 1.0e-3f);
}
}

TEST_SUITE("the scripting guide's trial")
{
    TEST_CASE("a pickup gives the player its points once and is gone")
    {
        for (const float frameRate : FRAME_RATES)
        {
            CAPTURE(frameRate);
            Game game{ examples::registerPickup, frameRate };
            const auto player = game.createCharacter("Player", { 0.0f, 0.0f, 0.0f });
            const auto first = createPickup(game, { 2.0f, 0.0f, 1.0f }, player, 5);
            const auto second = createPickup(game, { 5.0f, 0.0f, 1.0f }, player, 7);
            game.begin();
            game.run(0.5f);
            CHECK(first);
            CHECK(game.stateNumber("Score", "value") == 0.0);

            player.get<CharacterController>().desiredVelocity = { 3.0f, 0.0f, 0.0f };
            game.run(1.0f); // It is at 3 m: past the first, before the second
            CHECK_FALSE(first);
            CHECK(second);
            CHECK(game.stateNumber("Score", "value") == 5.0);

            game.run(1.5f);
            CHECK_FALSE(second);
            CHECK(game.stateNumber("Score", "value") == 12.0);
            CHECK(player);
        }
    }

    TEST_CASE("a pickup waits for the player, whoever else touches it")
    {
        for (const float frameRate : FRAME_RATES)
        {
            CAPTURE(frameRate);
            Game game{ examples::registerPickup, frameRate };
            const auto player = game.createCharacter("Player", { 0.0f, 0.0f, 0.0f });
            const auto other = game.createCharacter("Other", { -1.0f, 4.0f, 0.0f });
            const auto pickup = createPickup(game, { 2.0f, 4.0f, 1.0f }, player, 5);
            const auto crate = game.create("Crate", { 2.0f, 4.0f, 2.5f });
            crate.add<Collider>(Collider{ .shape = BoxShape{ .halfExtents = math::Float3{ 0.2f } } });
            crate.add<RigidBody>();
            game.begin();
            other.get<CharacterController>().desiredVelocity = { 3.0f, 0.0f, 0.0f };
            game.run(2.0f); // The crate falls through it, then the other character walks through it
            CHECK(other.worldLocation().x > 3.0f);
            CHECK(crate.worldLocation().z < 0.0f);
            CHECK(pickup);
            CHECK(game.stateNumber("Score", "value") == 0.0);

            physics::teleport(player, { 2.0f, 4.0f, 0.0f });
            game.run(0.2f);
            CHECK_FALSE(pickup);
            CHECK(game.stateNumber("Score", "value") == 5.0);
            CHECK(other);
            CHECK(crate);
        }
    }

    TEST_CASE("a button opens its door when the player uses it from nearby")
    {
        for (const float frameRate : FRAME_RATES)
        {
            CAPTURE(frameRate);
            Game game{ examples::registerDoor, frameRate };
            const auto player = game.createCharacter("Player", { 0.0f, -FAR_AWAY, 0.0f });
            const auto door = game.create("DoorLeaf", { 6.0f, 1.0f, 1.5f });
            door.add<Collider>(Collider{ .shape = BoxShape{ .halfExtents = { 0.5f, 0.1f, 1.0f } } });
            door.add<RigidBody>(RigidBody{ .motionType = MotionType::Kinematic });
            game.attach(door, "Door");
            game.set(door, "Door", "height", 3.0f);
            game.set(door, "Door", "seconds", 2.0f);
            const auto wall = game.create("Wall", { 10.0f, 0.0f, 0.0f });
            const auto button = game.create("ButtonPlate", { -10.0f, 0.0f, 1.0f }); // On the wall: at 0, 0, 1
            REQUIRE(button.setParent(wall));
            game.attach(button, "Button");
            game.setEntity(button, "Button", "player", player);
            game.setEntity(button, "Button", "door", door);
            game.begin();

            game.run(0.5f);
            game.press(platform::Key::E); // Too far away
            game.run(0.5f);
            CHECK(heightOf(door) == doctest::Approx(1.5f));

            physics::teleport(player, { 0.0f, -2.5f, 0.5f });
            game.run(0.2f);
            game.press(platform::Key::E); // Just too far away
            game.run(0.5f);
            CHECK(heightOf(door) == doctest::Approx(1.5f));

            physics::teleport(player, { 0.5f, -1.5f, 0.5f });
            game.run(0.5f); // Near it, without a press
            CHECK(heightOf(door) == doctest::Approx(1.5f));

            game.press(platform::Key::E, 0.5f);
            const float early = heightOf(door);
            CHECK(early > 1.6f);
            CHECK(early < 3.5f);
            game.run(0.5f); // About half the way
            const float later = heightOf(door);
            CHECK(later > early);
            CHECK(later < 4.4f);
            game.run(2.0f);
            CHECK(heightOf(door) == doctest::Approx(4.5f).epsilon(0.001));
            game.run(1.0f); // It stays there
            CHECK(heightOf(door) == doctest::Approx(4.5f).epsilon(0.001));
            CHECK(door.worldLocation().x == doctest::Approx(6.0f));
            CHECK(door.worldLocation().y == doctest::Approx(1.0f));

            // What it blocked is free: its body went along
            CHECK_FALSE(physics::raycast(game.registry(), { 6.0f, -2.0f, 1.5f }, { 0.0f, 1.0f, 0.0f }, { .maxDistance = 4.0f }).has_value());
        }
    }

    TEST_CASE("a thrown projectile starts at its entity and flies along its forward")
    {
        for (const float frameRate : FRAME_RATES)
        {
            CAPTURE(frameRate);
            Game game{ examples::registerProjectile, frameRate };
            const auto rotation = math::Quat::fromAxisAngle(math::worldUp, 0.7f) * math::Quat::fromAxisAngle(math::worldRight, 0.4f);
            const math::Float3 start{ 1.0f, 2.0f, 30.0f };
            const auto launcher = game.create("Launcher", start);
            launcher.get<Transform>().rotation = rotation;
            game.attach(launcher, "Projectile");
            game.set(launcher, "Projectile", "ball", BALL_SCENE.value);
            game.set(launcher, "Projectile", "speed", 12.0f);
            game.begin();
            game.run(0.5f);
            CHECK(balls(game).empty());

            game.press(platform::Key::F); // Held, it throws one
            auto thrown = balls(game);
            REQUIRE(thrown.size() == 1);
            checkFlies(thrown[0], start, math::forward(rotation), 12.0f, 0.2f + 3.0f / frameRate);

            game.press(platform::Key::F); // Another
            CHECK(balls(game).size() == 2);
            checkFlies(thrown[0], start, math::forward(rotation), 12.0f, 0.4f + 6.0f / frameRate);
        }
    }

    TEST_CASE("a projectile starts at an entity that hangs below another")
    {
        Game game{ examples::registerProjectile, 60.0f };
        // The turret is turned a quarter to the left, so its forward is -x and its right is +y
        const auto turret = game.create("Turret", { 5.0f, 0.0f, 10.0f });
        turret.get<Transform>().rotation = math::Quat::fromAxisAngle(math::worldUp, math::radians(90.0f));
        const auto muzzle = game.create("Muzzle", { 0.0f, 2.0f, 0.0f });
        REQUIRE(muzzle.setParent(turret));
        game.attach(muzzle, "Projectile");
        game.set(muzzle, "Projectile", "ball", BALL_SCENE.value);
        game.set(muzzle, "Projectile", "speed", 8.0f);
        game.begin();
        game.run(0.5f);

        game.press(platform::Key::F);
        const auto thrown = balls(game);
        REQUIRE(thrown.size() == 1);
        checkFlies(thrown[0], { 3.0f, 0.0f, 10.0f }, { -1.0f, 0.0f, 0.0f }, 8.0f, 0.3f);
    }
}
