#include <doctest/doctest.h>

import std;
import aegis.assets.data;
import aegis.core;
import aegis.reflect;
import aegis.world;
import aegis.scripting;

namespace
{
using namespace aegis;
using namespace aegis::scripting;
using aegis::assets::AssetId;
using aegis::world::World;

constexpr AssetId MENU{ 0x11 };
constexpr AssetId LEVEL{ 0x22 };

// What Asker does in its next update, once
struct Asker;
std::function<void(const Asker&)> g_ask;

struct Asker : Script
{
    // For what g_ask calls
    using Script::loadScene;
    using Script::quit;
    using Script::scene;

    void onUpdate(float) override
    {
        if (auto ask = std::exchange(g_ask, {}))
            ask(*this);
    }
};

// A world with an Asker, whose registry context is 'changes' once connect() ran
struct ScriptFixture
{
    ScriptFixture()
    {
        g_ask = {};
        REQUIRE(registerScript<Asker>(types, "Asker"));
        scene.addSystem<ScriptSystem>();
        REQUIRE(attachScript(scene.registry(), types, scene.registry().create("Asker"), "Asker"));
    }

    void connect() { scene.registry().setContext<SceneChanges>(changes); }

    void ask(std::function<void(const Asker&)> what)
    {
        g_ask = std::move(what);
        scene.update(0.016f);
        CHECK_FALSE(g_ask); // It ran
    }

    reflect::TypeRegistry types;
    SceneChanges changes;
    World scene;
};
}

TEST_SUITE("scripting::SceneChanges")
{
    TEST_CASE("a later scene request of a world replaces its earlier one")
    {
        SceneChanges changes;
        World world;
        changes.requestScene(world, MENU);
        changes.requestScene(world, LEVEL);
        const auto requests = changes.takeSceneRequests();
        REQUIRE(requests.size() == 1);
        CHECK(requests[0].world == &world);
        CHECK(requests[0].scene == LEVEL);
    }

    TEST_CASE("takeSceneRequests gives one request per world in the order they first asked, and only once")
    {
        SceneChanges changes;
        World first;
        World second;
        changes.requestScene(second, MENU);
        changes.requestScene(first, MENU);
        changes.requestScene(second, LEVEL);
        const auto requests = changes.takeSceneRequests();
        REQUIRE(requests.size() == 2);
        CHECK(requests[0].world == &second);
        CHECK(requests[0].scene == LEVEL);
        CHECK(requests[1].world == &first);
        CHECK(requests[1].scene == MENU);
        CHECK(changes.takeSceneRequests().empty());
    }

    TEST_CASE("takeQuits gives each world that asked to quit once, in the order they first asked")
    {
        SceneChanges changes;
        World first;
        World second;
        changes.requestQuit(second);
        changes.requestQuit(first);
        changes.requestQuit(second);
        const auto quits = changes.takeQuits();
        REQUIRE(quits.size() == 2);
        CHECK(quits[0] == &second);
        CHECK(quits[1] == &first);
        CHECK(changes.takeQuits().empty());
    }

    TEST_CASE("each world has the scene file it was given last, or none")
    {
        SceneChanges changes;
        World first;
        World second;
        CHECK_FALSE(changes.scene(first).has_value());
        changes.setScene(first, MENU);
        changes.setScene(second, MENU);
        changes.setScene(second, LEVEL);
        CHECK(changes.scene(first) == MENU);
        CHECK(changes.scene(second) == LEVEL);
        changes.setScene(first, std::nullopt);
        CHECK_FALSE(changes.scene(first).has_value());
        CHECK(changes.scene(second) == LEVEL);
    }

    TEST_CASE("forget drops a world's scene request, quit and scene, and keeps another world's")
    {
        SceneChanges changes;
        World gone;
        World kept;
        for (auto* world : { &gone, &kept })
        {
            changes.requestScene(*world, LEVEL);
            changes.requestQuit(*world);
            changes.setScene(*world, MENU);
        }
        changes.forget(gone);
        CHECK_FALSE(changes.scene(gone).has_value());
        CHECK(changes.scene(kept) == MENU);
        const auto quits = changes.takeQuits();
        REQUIRE(quits.size() == 1);
        CHECK(quits[0] == &kept);
        const auto requests = changes.takeSceneRequests();
        REQUIRE(requests.size() == 1);
        CHECK(requests[0].world == &kept);
    }
}

TEST_SUITE("scripting::Script scene changes")
{
    TEST_CASE("a script's loadScene asks for its world's scene, by ID and by asset reference")
    {
        ScriptFixture f;
        f.connect();
        f.ask([](const Asker& script) { script.loadScene(MENU); });
        auto requests = f.changes.takeSceneRequests();
        REQUIRE(requests.size() == 1);
        CHECK(requests[0].world == &f.scene);
        CHECK(requests[0].scene == MENU);

        f.ask([](const Asker& script) { script.loadScene(assets::AssetRef<assets::Texture>{ LEVEL }); });
        requests = f.changes.takeSceneRequests();
        REQUIRE(requests.size() == 1);
        CHECK(requests[0].scene == LEVEL);
    }

    TEST_CASE("a script reads the scene file its world was loaded from")
    {
        ScriptFixture f;
        f.connect();
        std::optional<AssetId> read{ LEVEL };
        f.ask([&read](const Asker& script) { read = script.scene(); });
        CHECK_FALSE(read.has_value());
        f.changes.setScene(f.scene, MENU);
        f.ask([&read](const Asker& script) { read = script.scene(); });
        CHECK(read == MENU);
    }

    TEST_CASE("a script's quit asks to end the game its world runs")
    {
        ScriptFixture f;
        f.connect();
        f.ask([](const Asker& script) { script.quit(); });
        const auto quits = f.changes.takeQuits();
        REQUIRE(quits.size() == 1);
        CHECK(quits[0] == &f.scene);
    }

    TEST_CASE("in a world without SceneChanges loadScene and quit do nothing and there is no scene")
    {
        ScriptFixture f;
        f.changes.setScene(f.scene, MENU);
        std::optional<AssetId> read{ LEVEL };
        f.ask([&read](const Asker& script) {
            script.loadScene(LEVEL);
            script.quit();
            read = script.scene();
        });
        CHECK_FALSE(read.has_value());
        CHECK(f.changes.takeSceneRequests().empty());
        CHECK(f.changes.takeQuits().empty());
    }
}
