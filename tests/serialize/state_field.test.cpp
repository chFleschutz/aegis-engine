#include <doctest/doctest.h>

import std;
import aegis.math;
import aegis.reflect;
import aegis.scripting;
import aegis.serialize;
import aegis.world;

namespace math = aegis::math;

namespace
{
using aegis::reflect::TypeRegistry;
using aegis::serialize::ErrorCode;
using aegis::serialize::SceneInstance;
using aegis::world::Registry;

// A game's component with run-time state: its velocity
struct Ball
{
    float mass{ 1.0f };
    math::Float3 velocity;
};

// A game's script that acts once: whether it has
class Launcher : public aegis::scripting::Script
{
public:
    float force{ 1.0f };
    bool launched{ false };
};

auto registerTypes(TypeRegistry& types) -> void
{
    REQUIRE(aegis::world::registerComponents(types).has_value());
    REQUIRE(aegis::serialize::registerComponents(types).has_value());
    auto ball = aegis::world::registerComponent<Ball>(types, "Ball");
    REQUIRE(ball.has_value());
    REQUIRE(ball->field("mass", &Ball::mass).field("velocity", &Ball::velocity).state().status().has_value());
    auto launcher = aegis::scripting::registerScript<Launcher>(types, "Launcher");
    REQUIRE(launcher.has_value());
    REQUIRE(launcher->field("force", &Launcher::force).field("launched", &Launcher::launched).state().status().has_value());
}

// A scene file around one entity, `entity` (its text after the ID)
auto sceneText(std::string_view entity) -> std::string
{
    return std::format(R"({{
  "type": "Scene",
  "id": "00000000000000aa",
  "version": 1,
  "types": {{ "Ball": 1, "Launcher": 1, "SceneInstance": 1, "Transform": 1 }},
  "entities": [
    {{ "id": "0000000000000001"{} }},
  ]
}}
)",
        entity);
}
}

TEST_SUITE("serialize::scene state fields")
{
    TEST_CASE("a scene file leaves out state fields, so they load as their defaults")
    {
        TypeRegistry types;
        registerTypes(types);
        Registry original;
        const auto ball = original.createWithId(0x0000000000000001, "Ball");
        original.add<Ball>(ball, 2.0f, math::Float3{ 1.0f, 2.0f, 3.0f });
        auto script = aegis::scripting::attachScript(original, types, ball, "Launcher");
        REQUIRE(script.has_value());
        static_cast<Launcher*>(*script)->force = 5.0f;
        static_cast<Launcher*>(*script)->launched = true;

        auto saved = aegis::serialize::saveScene(original, types, 0x00000000000000aa);
        REQUIRE(saved.has_value());
        const std::string text = aegis::serialize::writeScene(*saved).value();
        CHECK(text.contains("\"mass\""));
        CHECK(text.contains("\"force\""));
        CHECK_FALSE(text.contains("velocity"));
        CHECK_FALSE(text.contains("launched"));

        auto scene = aegis::serialize::parseScene(text, types);
        REQUIRE(scene.has_value());
        Registry loaded;
        REQUIRE(aegis::serialize::instantiate(loaded, types, *scene).has_value());
        const auto loadedBall = loaded.find(aegis::StableId{ 0x0000000000000001 });
        REQUIRE(loadedBall);
        CHECK(loaded.get<Ball>(loadedBall).mass == 2.0f);
        CHECK(loaded.get<Ball>(loadedBall).velocity == math::Float3{});
        const auto& entries = loaded.get<aegis::scripting::Scripts>(loadedBall).entries;
        REQUIRE(entries.size() == 1);
        CHECK(static_cast<Launcher*>(entries[0].script.get())->force == 5.0f);
        CHECK_FALSE(static_cast<Launcher*>(entries[0].script.get())->launched);
    }

    TEST_CASE("a scene file that names a state field fails with a message naming it")
    {
        struct Case
        {
            std::string_view name;
            std::string_view entity;
            std::string_view field;
        };
        const auto cases = std::to_array<Case>({
            { "in a component", R"(, "components": { "Ball": { "velocity": [1, 0, 0] } })", "Ball.velocity" },
            { "in a script", R"(, "scripts": [{ "Launcher": { "launched": true } }])", "Launcher.launched" },
            { "in an override", R"(, "components": { "SceneInstance": { "scene": "00000000000000bb" } }, "overrides": { "0000000000000002": { "Ball": { "velocity": [1, 0, 0] } } })", "Ball.velocity" },
        });

        TypeRegistry types;
        registerTypes(types);
        for (const auto& c : cases)
        {
            CAPTURE(c.name);
            auto scene = aegis::serialize::parseScene(sceneText(c.entity), types);
            REQUIRE_FALSE(scene.has_value());
            const std::string description = aegis::serialize::describe(scene.error());
            CAPTURE(description);
            CHECK(scene.error().code == ErrorCode::UnknownField);
            CHECK(scene.error().line == 7);
            CHECK(description.contains(c.field));
            CHECK(description.contains("state field"));
        }
    }

    TEST_CASE("saving an override set in memory that names a state field fails with a message naming it")
    {
        TypeRegistry types;
        registerTypes(types);
        Registry registry;
        const auto holder = registry.createWithId(0x0000000000000010, "Holder");
        auto& instance = registry.add<SceneInstance>(holder);
        instance.setOverride({ .entity = 2, .component = "Ball", .field = "velocity", .value = math::Float3{ 1.0f, 0.0f, 0.0f } });

        auto saved = aegis::serialize::saveScene(registry, types, 0x00000000000000aa);
        REQUIRE_FALSE(saved.has_value());
        const std::string description = aegis::serialize::describe(saved.error());
        CAPTURE(description);
        CHECK(saved.error().code == ErrorCode::UnknownField);
        CHECK(description.contains("Ball.velocity"));
        CHECK(description.contains("state field"));
    }
}
