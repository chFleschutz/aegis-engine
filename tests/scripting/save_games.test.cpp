#include <doctest/doctest.h>

import std;
import aegis.core;
import aegis.reflect;
import aegis.world;
import aegis.scripting;

namespace
{
using namespace aegis;
using namespace aegis::scripting;
using aegis::world::World;

// What Asker does in its next update, once; and the SaveGameFinished events it read, in order.
struct Asker;
std::function<void(const Asker&)> g_ask;
std::vector<SaveGameFinished> g_finished;

// Runs g_ask in its update, and records the SaveGameFinished events it reads
struct Asker : Script
{
    // For what g_ask calls
    using Script::loadGame;
    using Script::saveGame;

    void onUpdate(float) override
    {
        for (const auto& finished : events<SaveGameFinished>())
            g_finished.push_back(finished);
        if (auto ask = std::exchange(g_ask, {}))
            ask(*this);
    }
};

// Records the saves that reach it, with the entities their world had then; fails them with 'failure' if set
struct TestSaveGames final : SaveGames
{
    struct Save
    {
        World* world;
        std::string slot;
        std::size_t entities;
    };

    auto save(World& world, std::string_view slot) -> std::expected<void, std::string> override
    {
        saves.push_back({ &world, std::string{ slot }, world.registry().entityCount() });
        if (failure)
            return std::unexpected{ *failure };
        return {};
    }

    std::vector<Save> saves;
    std::optional<std::string> failure;
};

struct SaveFixture
{
    SaveFixture()
    {
        g_ask = {};
        g_finished.clear();
        REQUIRE(registerScript<Asker>(types, "Asker"));
        setUp();
        scene.registry().setContext<SaveGames>(saves);
    }

    // What the engine does to a new or reset world
    void setUp()
    {
        scene.addSystem<ScriptSystem>();
        REQUIRE(attachScript(scene.registry(), types, scene.registry().create("Asker"), "Asker"));
    }

    void update() { scene.update(0.016f); }

    reflect::TypeRegistry types;
    TestSaveGames saves;
    World scene;
};
}

TEST_SUITE("scripting::checkSlotName")
{
    TEST_CASE("accepts 1 to 64 letters, digits, underscores and dashes")
    {
        CHECK(checkSlotName("quick"));
        CHECK(checkSlotName("Slot_1-b"));
        CHECK(checkSlotName("a"));
        CHECK(checkSlotName(std::string(maxSlotNameLength, 'x')));
    }

    TEST_CASE("refuses an empty or too long name and any other character")
    {
        CHECK_FALSE(checkSlotName(""));
        CHECK_FALSE(checkSlotName(std::string(maxSlotNameLength + 1, 'x')));
        for (const auto* bad : { "../quick", "a/b", "a\\b", "a b", "quick.save", "C:", "\xc3\xa4" })
        {
            CAPTURE(bad);
            CHECK_FALSE(checkSlotName(bad));
        }
    }
}

TEST_SUITE("scripting::Script save games")
{
    TEST_CASE("saveGame saves at the start of the next update and answers in the one after")
    {
        SaveFixture f;
        f.update(); // Creates the script
        g_ask = [](const Asker& script) { script.saveGame("quick"); };
        f.update();
        CHECK(f.saves.saves.empty());
        CHECK(f.saves.queuedSaves(f.scene) == 1);

        f.update();
        REQUIRE(f.saves.saves.size() == 1);
        CHECK(f.saves.saves[0].world == &f.scene);
        CHECK(f.saves.saves[0].slot == "quick");
        CHECK(f.saves.queuedSaves(f.scene) == 0);
        CHECK(g_finished.empty());

        f.update();
        REQUIRE(g_finished.size() == 1);
        CHECK(g_finished[0].slot == "quick");
        CHECK_FALSE(g_finished[0].load);
        CHECK(g_finished[0].ok);
        CHECK(g_finished[0].message.empty());
    }

    TEST_CASE("a save runs after the changes the script queued before it")
    {
        SaveFixture f;
        const aegis::Entity doomed{ f.scene.registry(), f.scene.registry().create("Doomed") };
        f.update();
        const auto before = f.scene.registry().entityCount();
        g_ask = [doomed](const Asker& script) {
            doomed.destroy();
            script.saveGame("quick");
        };
        f.update();
        f.update();
        REQUIRE(f.saves.saves.size() == 1);
        CHECK(f.saves.saves[0].entities == before - 1);
    }

    TEST_CASE("a save that fails is answered with why")
    {
        SaveFixture f;
        f.saves.failure = "disk full";
        f.update();
        g_ask = [](const Asker& script) { script.saveGame("quick"); };
        f.update();
        f.update();
        f.update();
        REQUIRE(g_finished.size() == 1);
        CHECK_FALSE(g_finished[0].ok);
        CHECK(g_finished[0].message == "disk full");
    }

    TEST_CASE("a bad slot name is refused and answered in the next update")
    {
        SaveFixture f;
        f.update();
        g_ask = [](const Asker& script) {
            script.saveGame("../outside");
            script.loadGame("");
        };
        f.update();
        CHECK(f.saves.queuedSaves(f.scene) == 0);
        CHECK(f.saves.takeLoads().empty());
        f.update();
        CHECK(f.saves.saves.empty());
        REQUIRE(g_finished.size() == 2);
        CHECK(g_finished[0].slot == "../outside");
        CHECK_FALSE(g_finished[0].load);
        CHECK_FALSE(g_finished[0].ok);
        CHECK(g_finished[1].load);
        CHECK_FALSE(g_finished[1].ok);
        CHECK_FALSE(g_finished[1].message.empty());
    }

    TEST_CASE("a world without SaveGames answers that it cannot save or load")
    {
        SaveFixture f;
        f.scene.registry().eraseContext<SaveGames>();
        f.update();
        g_ask = [](const Asker& script) {
            script.saveGame("quick");
            script.loadGame("quick");
        };
        f.update();
        f.update();
        CHECK(f.saves.saves.empty());
        REQUIRE(g_finished.size() == 2);
        CHECK_FALSE(g_finished[0].ok);
        CHECK_FALSE(g_finished[1].ok);
    }

    TEST_CASE("loadGame asks for a load at once, and the last request of a world wins")
    {
        SaveFixture f;
        World other;
        f.update();
        g_ask = [](const Asker& script) {
            script.loadGame("first");
            script.loadGame("second");
        };
        f.update();
        f.saves.requestLoad(other, "elsewhere");
        auto loads = f.saves.takeLoads();
        REQUIRE(loads.size() == 2);
        CHECK(loads[0].world == &f.scene);
        CHECK(loads[0].slot == "second");
        CHECK(loads[1].world == &other);
        CHECK(loads[1].slot == "elsewhere");
        CHECK(f.saves.takeLoads().empty());
        f.update();
        CHECK(g_finished.empty()); // The engine answers a load once it ran
    }

    TEST_CASE("a load in the update that queued a save answers the save as dropped in the restored world")
    {
        SaveFixture f;
        f.update();
        g_ask = [](const Asker& script) {
            script.saveGame("quick");
            script.loadGame("quick");
        };
        f.update();

        // What the engine's load does at the safe point: reset the world, set it up again, answer the dropped saves
        REQUIRE(f.saves.takeLoads().size() == 1);
        f.scene.reset();
        f.setUp();
        f.saves.dropQueuedSaves(f.scene);
        CHECK(f.saves.queuedSaves(f.scene) == 0);

        f.update(); // The restored world's script reads the answer
        CHECK(f.saves.saves.empty());
        REQUIRE(g_finished.size() == 1);
        CHECK(g_finished[0].slot == "quick");
        CHECK_FALSE(g_finished[0].load);
        CHECK_FALSE(g_finished[0].ok);
        CHECK(g_finished[0].message == "dropped by a load");
    }

    TEST_CASE("forget drops a world's requests without an answer")
    {
        SaveFixture f;
        f.update();
        g_ask = [](const Asker& script) {
            script.saveGame("quick");
            script.loadGame("quick");
        };
        f.update();
        f.saves.forget(f.scene);
        CHECK(f.saves.queuedSaves(f.scene) == 0);
        CHECK(f.saves.takeLoads().empty());
    }
}
