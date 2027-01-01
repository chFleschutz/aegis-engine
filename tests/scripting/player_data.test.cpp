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

// What a game remembers of its player
struct Progress
{
    std::int32_t level{ 1 };
};

// What the player chose
struct Settings
{
    float sensitivity{ 0.5f };
};

// Game state that no file keeps
struct RunState
{
    std::int32_t score{ 0 };
};

// What Asker does in its next update, once
struct Asker;
std::function<void(const Asker&)> g_ask;

struct Asker : Script
{
    // For what g_ask calls
    using Script::events;
    using Script::playerData;
    using Script::savePlayerData;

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
    REQUIRE(registerPlayerData<Progress>(types, "Progress"));
    REQUIRE(registerGameState<RunState>(types, "RunState"));
    REQUIRE(registerPlayerData<Settings>(types, "Settings"));
    return types;
}

// A world with an Asker, which finds the store and, once connect() ran, 'saves' in its registry's context
struct ScriptFixture
{
    ScriptFixture()
    {
        g_ask = {};
        scene.addSystem<ScriptSystem>();
        scene.registry().setContext<GameState>(state);
        REQUIRE(attachScript(scene.registry(), types, scene.registry().create("Asker"), "Asker"));
    }

    void connect() { scene.registry().setContext<PlayerDataSaves>(saves); }

    void ask(std::function<void(const Asker&)> what)
    {
        g_ask = std::move(what);
        scene.update(0.016f);
        CHECK_FALSE(g_ask); // It ran
    }

    reflect::TypeRegistry types{ gameTypes() };
    GameState state{ types };
    PlayerDataSaves saves;
    World scene;
};
}

TEST_SUITE("scripting::registerPlayerData")
{
    TEST_CASE("registers game state that is marked as player data")
    {
        const auto types = gameTypes();
        const auto* progress = types.find<Progress>();
        REQUIRE(progress);
        CHECK(progress->category == reflect::TypeCategory::GameState);
        CHECK(isPlayerData(*progress));
        CHECK_FALSE(isPlayerData(*types.find<RunState>()));
        CHECK_FALSE(isPlayerData(*types.find<Asker>()));
    }

    TEST_CASE("refuses a name that can't name a file and registers nothing")
    {
        reflect::TypeRegistry types;
        // "input" is the file of the player's input bindings, on Windows in any case
        for (const auto name : { "", "../Progress", "Best time", "a.b", "input", "Input" })
        {
            CAPTURE(name);
            const auto registered = registerPlayerData<Progress>(types, name);
            REQUIRE_FALSE(registered);
            CHECK(registered.error().code == reflect::ErrorCode::InvalidName);
        }
        CHECK(types.types().empty());
    }
}

TEST_SUITE("scripting::GameState player data")
{
    TEST_CASE("gives player data and its type, and null for other game state")
    {
        const auto types = gameTypes();
        GameState state{ types };
        CHECK(state.getPlayerData<Progress>() == state.get<Progress>());
        CHECK(state.playerDataType(typeid(Progress)) == types.find<Progress>());
        // What Script::playerData and savePlayerData assert on
        CHECK(state.getPlayerData<RunState>() == nullptr);
        CHECK(state.playerDataType(typeid(RunState)) == nullptr);
        CHECK(state.getPlayerData<int>() == nullptr);
    }

    TEST_CASE("reads each player data type into a fresh instance and leaves other game state alone")
    {
        const auto types = gameTypes();
        GameState state{ types };
        state.get<Progress>()->level = 9;
        state.get<RunState>()->score = 9;
        std::vector<std::string> asked;
        state.readPlayerData([&asked](const reflect::TypeInfo& type, void* object) {
            asked.push_back(type.name);
            if (type.name != "Progress")
                return false;
            CHECK(static_cast<Progress*>(object)->level == 1);
            static_cast<Progress*>(object)->level = 4;
            return true;
        });
        CHECK(asked == std::vector<std::string>{ "Progress", "Settings" });
        CHECK(state.get<Progress>()->level == 4);
        CHECK(state.playerDataRead<Progress>());
        CHECK_FALSE(state.playerDataRead<Settings>());
        CHECK_FALSE(state.playerDataRead<RunState>());
        CHECK(state.get<RunState>()->score == 9);
    }

    TEST_CASE("a reader that fails half way leaves the defaults")
    {
        const auto types = gameTypes();
        GameState state{ types };
        state.readPlayerData([](const reflect::TypeInfo& type, void* object) {
            if (type.name == "Progress")
                static_cast<Progress*>(object)->level = 4;
            return false;
        });
        CHECK(state.get<Progress>()->level == 1);
        CHECK_FALSE(state.playerDataRead<Progress>());
    }

    TEST_CASE("reset brings player data back to its defaults, as not read")
    {
        const auto types = gameTypes();
        GameState state{ types };
        state.readPlayerData([](const reflect::TypeInfo&, void*) { return true; });
        state.get<Progress>()->level = 4;
        state.reset();
        CHECK(state.get<Progress>()->level == 1);
        CHECK_FALSE(state.playerDataRead<Progress>());
    }
}

TEST_SUITE("scripting::PlayerDataSaves")
{
    TEST_CASE("take gives each type once with the worlds that asked, in the order of the first requests, and only once")
    {
        const auto types = gameTypes();
        PlayerDataSaves saves;
        World first;
        World second;
        saves.request(second, *types.find<Settings>());
        saves.request(first, *types.find<Progress>());
        saves.request(first, *types.find<Settings>());
        saves.request(second, *types.find<Settings>());
        const auto requests = saves.take();
        REQUIRE(requests.size() == 2);
        CHECK(requests[0].type == types.find<Settings>());
        CHECK(requests[0].worlds == std::vector<World*>{ &second, &first });
        CHECK(requests[1].type == types.find<Progress>());
        CHECK(requests[1].worlds == std::vector<World*>{ &first });
        CHECK(saves.take().empty());
    }

    TEST_CASE("forget drops a world's answers and keeps what it asked for")
    {
        const auto types = gameTypes();
        PlayerDataSaves saves;
        World gone;
        World kept;
        saves.request(gone, *types.find<Progress>());
        saves.request(gone, *types.find<Settings>());
        saves.request(kept, *types.find<Settings>());
        saves.forget(gone);
        const auto requests = saves.take();
        REQUIRE(requests.size() == 2);
        CHECK(requests[0].worlds.empty());
        CHECK(requests[1].worlds == std::vector<World*>{ &kept });
    }
}

TEST_SUITE("scripting::Script player data")
{
    TEST_CASE("a script reads and changes the one instance")
    {
        ScriptFixture f;
        f.ask([](const Asker& script) { script.playerData<Progress>().level += 2; });
        CHECK(f.state.get<Progress>()->level == 3);
    }

    TEST_CASE("a script's savePlayerData asks for its world's type")
    {
        ScriptFixture f;
        f.connect();
        f.ask([](const Asker& script) { script.savePlayerData<Progress>(); });
        const auto requests = f.saves.take();
        REQUIRE(requests.size() == 1);
        CHECK(requests[0].type == f.types.find<Progress>());
        CHECK(requests[0].worlds == std::vector<World*>{ &f.scene });
    }

    TEST_CASE("in a world without PlayerDataSaves savePlayerData is answered as failed")
    {
        ScriptFixture f;
        f.ask([](const Asker& script) { script.savePlayerData<Progress>(); });
        std::vector<PlayerDataSaved> answers;
        f.ask([&answers](const Asker& script) { answers.assign_range(script.events<PlayerDataSaved>()); });
        REQUIRE(answers.size() == 1);
        CHECK(answers[0].type == "Progress");
        CHECK_FALSE(answers[0].ok);
        CHECK_FALSE(answers[0].message.empty());
        CHECK(f.saves.take().empty());
    }
}
