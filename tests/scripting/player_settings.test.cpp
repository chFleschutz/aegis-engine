#include <doctest/doctest.h>

import std;
import aegis.core;
import aegis.platform;
import aegis.scripting;
import aegis.world;

namespace
{
using namespace aegis;
using aegis::scripting::PlayerSettingsRequests;
using aegis::scripting::ScriptContext;

// Asks as a script of 'scene' does
void ask(world::World& scene)
{
    const platform::InputState input;
    ScriptContext{ scene.registry(), {}, input }.applyPlayerSettings();
}
}

TEST_SUITE("scripting::PlayerSettingsRequests")
{
    TEST_CASE("what the scripts of any world ask for is taken once")
    {
        PlayerSettingsRequests requests;
        CHECK_FALSE(requests.take());
        world::World first;
        world::World second;
        first.registry().setContext<PlayerSettingsRequests>(requests);
        second.registry().setContext<PlayerSettingsRequests>(requests);
        ask(first);
        ask(first);
        ask(second);
        CHECK(requests.take());
        CHECK_FALSE(requests.take());
    }

    TEST_CASE("in a world without PlayerSettingsRequests applyPlayerSettings only warns")
    {
        std::vector<std::string> warnings;
        const auto sink = log::addSink([&warnings](const log::Message& message) {
            if (message.level == log::Level::Warn)
                warnings.emplace_back(message.text);
        });
        world::World scene;
        ask(scene);
        log::removeSink(sink);
        REQUIRE(warnings.size() == 1);
        CHECK(warnings.front().contains("player's settings"));
    }
}
