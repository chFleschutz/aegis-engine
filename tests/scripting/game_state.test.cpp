#include <doctest/doctest.h>

import std;
import aegis.reflect;
import aegis.scripting;
import aegis.world;

namespace
{
using namespace aegis;
using namespace aegis::scripting;
using aegis::world::World;

// What a game remembers of the last run
struct RunState
{
    std::int32_t level{ 1 };
    float seconds{ -1.0f };
};

// What its menu picked
struct MenuState
{
    std::string mode{ "Normal" };
};

// A component of the game
struct Health
{
    float value{ 100.0f };
};

// What Asker does in its next update, once
struct Asker;
std::function<void(const Asker&)> g_ask;

struct Asker : Script
{
    // For what g_ask calls
    using Script::gameState;

    void onUpdate(float) override
    {
        if (auto ask = std::exchange(g_ask, {}))
            ask(*this);
    }
};

auto gameTypes() -> reflect::TypeRegistry
{
    reflect::TypeRegistry types;
    REQUIRE(registerScript<Asker>(types, "Asker"));
    REQUIRE(world::registerComponent<Health>(types, "Health"));
    auto run = registerGameState<RunState>(types, "RunState");
    REQUIRE(run);
    REQUIRE(run->field("level", &RunState::level).field("seconds", &RunState::seconds).status());
    REQUIRE(registerGameState<MenuState>(types, "MenuState"));
    return types;
}

// Runs 'what' as a script of 'world', whose registry context is 'state'
void ask(World& world, GameState& state, const reflect::TypeRegistry& types, std::function<void(const Asker&)> what)
{
    world.addSystem<ScriptSystem>();
    world.registry().setContext<GameState>(state);
    REQUIRE(attachScript(world.registry(), types, world.registry().create("Asker"), "Asker"));
    g_ask = std::move(what);
    world.update(0.016f);
    CHECK_FALSE(g_ask); // It ran
}
}

TEST_SUITE("scripting::GameState")
{
    TEST_CASE("holds a default instance of each registered game state type")
    {
        const auto types = gameTypes();
        GameState state{ types };
        const auto* run = state.get<RunState>();
        REQUIRE(run);
        CHECK(run->level == 1);
        CHECK(run->seconds == -1.0f);
        const auto* menu = state.get<MenuState>();
        REQUIRE(menu);
        CHECK(menu->mode == "Normal");
        CHECK(state.find(typeid(RunState)) == run);
    }

    TEST_CASE("a type registered as a component, or not at all, is not in the store")
    {
        const auto types = gameTypes();
        GameState state{ types };
        CHECK(state.get<Health>() == nullptr);
        CHECK(state.get<Asker>() == nullptr);
        CHECK(state.get<int>() == nullptr);
    }

    TEST_CASE("reset brings every instance back to its defaults")
    {
        const auto types = gameTypes();
        GameState state{ types };
        *state.get<RunState>() = { .level = 7, .seconds = 42.0f };
        state.get<MenuState>()->mode = "Hard";
        state.reset();
        CHECK(state.get<RunState>()->level == 1);
        CHECK(state.get<RunState>()->seconds == -1.0f);
        CHECK(state.get<MenuState>()->mode == "Normal");
    }

    TEST_CASE("forEach visits each type with its instance, in registration order")
    {
        const auto types = gameTypes();
        GameState state{ types };
        std::vector<std::string> names;
        state.forEach([&](const reflect::TypeInfo& type, void* object) {
            names.push_back(type.name);
            CHECK(object == state.find(type.type));
            if (type.name == "RunState")
                CHECK(type.setText(object, "level", "3"));
        });
        CHECK(names == std::vector<std::string>{ "RunState", "MenuState" });
        CHECK(state.get<RunState>()->level == 3);
    }

    TEST_CASE("a value a script writes is read by a script of another world")
    {
        const auto types = gameTypes();
        GameState state{ types };
        World menu;
        World level;
        ask(menu, state, types, [](const Asker& script) { script.gameState<RunState>().level = 5; });
        std::int32_t read{ 0 };
        ask(level, state, types, [&read](const Asker& script) { read = script.gameState<RunState>().level; });
        CHECK(read == 5);
    }

    TEST_CASE("a value survives the reset of the world that wrote it")
    {
        const auto types = gameTypes();
        GameState state{ types };
        World world;
        ask(world, state, types, [](const Asker& script) { script.gameState<RunState>().seconds = 12.5f; });
        world.reset();
        CHECK(world.registry().context<GameState>() == &state);
        float read{ 0.0f };
        ask(world, state, types, [&read](const Asker& script) { read = script.gameState<RunState>().seconds; });
        CHECK(read == 12.5f);
    }
}
