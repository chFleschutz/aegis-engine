#include "aegis/reflect/field.h"
#include <doctest/doctest.h>

import std;
import aegis.engine;
import aegis.reflect;
import aegis.scripting;
import aegis.world;

// A game's types, listed in a GameTypes by GameModule::registerTypes, and how Engine::start and the cook take them
// (registerGameTypes).
namespace
{
using aegis::EngineErrorCode;
using aegis::GameModule;
using aegis::GameTypes;
using aegis::registerGameTypes;
using aegis::reflect::ErrorCode;
using aegis::reflect::TypeCategory;
using aegis::reflect::TypeRegistry;

struct Health
{
    AEGIS_FIELD(value, .min = 0.0) float value{ 100.0f };
};

struct Sky
{
};

struct Progress
{
    AEGIS_FIELD(level) int level{ 1 };
};

struct Record
{
    AEGIS_FIELD(best) int best{ 0 };
};

struct Healer : aegis::scripting::Script
{
    AEGIS_FIELD(rate) float rate{ 1.0f };

    static void describe(auto& type) { type.template needs<Health>(); }
};

// Two components that are wrong: limits the wrong way round, and a condition on a field there is none of
struct Crooked
{
    AEGIS_FIELD(size, .min = 2.0, .max = 1.0) float size{ 1.0f };
};

struct Lost
{
    static void describe(auto& type) { type.select("missing"); }
};

auto start(void (*registerTypes)(GameTypes& types), TypeRegistry& types) -> std::expected<void, aegis::EngineError>
{
    return registerGameTypes(types, GameModule{ .name = "Game", .registerTypes = registerTypes });
}
}

TEST_SUITE("engine::GameTypes")
{
    TEST_CASE("registers each kind of type with its declared fields")
    {
        TypeRegistry types;
        const auto registerTypes = [](GameTypes& game) {
            game.script<Healer>("Healer"); // Before the component it needs
            game.component<Health>("Health");
            game.singleton<Sky>("Sky");
            game.gameState<Progress>("Progress");
            game.playerData<Record>("Record");
        };
        REQUIRE(start(registerTypes, types).has_value());

        CHECK(types.find<Healer>()->category == TypeCategory::Script);
        CHECK(types.find<Healer>()->findField("rate") != nullptr);
        const auto* health = types.find("Health");
        REQUIRE(health);
        CHECK(health->findField("value") != nullptr);
        REQUIRE(health->attachment<aegis::world::ComponentStorage>());
        CHECK_FALSE(health->attachment<aegis::world::ComponentStorage>()->singleton);
        CHECK(types.find("Sky")->attachment<aegis::world::ComponentStorage>()->singleton);
        CHECK(types.find("Progress")->category == TypeCategory::GameState);
        CHECK_FALSE(aegis::scripting::isPlayerData(*types.find("Progress")));
        CHECK(aegis::scripting::isPlayerData(*types.find("Record")));
    }

    TEST_CASE("a game with two wrong types fails its start with the first one's name")
    {
        TypeRegistry types;
        const auto registerTypes = [](GameTypes& game) {
            game.component<Crooked>("Crooked");
            game.component<Lost>("Lost");
            game.component<Health>("Health");
        };
        const auto started = start(registerTypes, types);
        REQUIRE_FALSE(started.has_value());
        CHECK(started.error().code == EngineErrorCode::TypesFailed);
        CHECK(started.error().message.contains("Game"));
        CHECK(started.error().message.contains("'Crooked'"));
        CHECK_FALSE(started.error().message.contains("Lost"));
        CHECK(types.find("Health") != nullptr); // The types after a wrong one still register
    }

    TEST_CASE("names the type whose registration fails, whatever the registry's message names")
    {
        TypeRegistry types;
        GameTypes game{ types };
        game.component<Health>("Health");
        CHECK(game.status().has_value());
        game.component<Health>("Armor"); // The C++ type again
        REQUIRE_FALSE(game.status().has_value());
        CHECK(game.status().error().code == ErrorCode::DuplicateType);
        CHECK(game.status().error().message.contains("'Armor'"));
    }

    TEST_CASE("check keeps the first error of what went through the registry")
    {
        TypeRegistry types;
        GameTypes game{ types };
        CHECK(&game.registry() == &types);
        game.check({});
        CHECK(game.status().has_value());
        game.check(aegis::reflect::makeError(ErrorCode::InvalidName, "first"));
        game.check(aegis::reflect::makeError(ErrorCode::UnknownType, "second"));
        game.component<Crooked>("Crooked");
        game.check({});
        REQUIRE_FALSE(game.status().has_value());
        CHECK(game.status().error().message == "first");
    }

    TEST_CASE("the start fails on a script that needs a component nobody registered")
    {
        TypeRegistry types;
        const auto started = start([](GameTypes& game) { game.script<Healer>("Healer"); }, types);
        REQUIRE_FALSE(started.has_value());
        CHECK(started.error().code == EngineErrorCode::TypesFailed);
        CHECK(started.error().message.contains("'Healer'"));
        CHECK(started.error().message.contains("Health"));
    }

    TEST_CASE("a game without types starts")
    {
        TypeRegistry types;
        CHECK(start(nullptr, types).has_value());
    }
}
