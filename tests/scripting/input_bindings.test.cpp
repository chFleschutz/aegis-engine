#include <doctest/doctest.h>

import std;
import aegis.core;
import aegis.platform;
import aegis.scripting;
import aegis.world;

namespace
{
using namespace aegis;
using platform::GamepadAxis;
using platform::InputSource;
using platform::Key;
using scripting::InputBindingRequests;
using scripting::ScriptContext;

// Every call a script has for its input's bindings, as a script of 'scene' makes them
void askForAll(world::World& scene)
{
    const platform::InputState input;
    const ScriptContext context{ scene.registry(), {}, input };
    context.resetInputBindings();
    context.setActionBindings("Jump", { Key::J });
    context.setAxisBindings("MoveY", { { .source = GamepadAxis::LeftY, .scale = -1.0f } });
}
}

TEST_SUITE("scripting::InputBindingRequests")
{
    TEST_CASE("what a script asks for is taken once, in the order it asked")
    {
        InputBindingRequests requests;
        world::World scene;
        scene.registry().setContext<InputBindingRequests>(requests);
        askForAll(scene);

        const auto taken = requests.take();
        REQUIRE(taken.size() == 3);
        CHECK(std::holds_alternative<InputBindingRequests::Reset>(taken[0]));
        const auto* action = std::get_if<InputBindingRequests::SetAction>(&taken[1]);
        REQUIRE(action != nullptr);
        CHECK(action->name == "Jump");
        CHECK(action->sources == std::vector<InputSource>{ Key::J });
        const auto* axis = std::get_if<InputBindingRequests::SetAxis>(&taken[2]);
        REQUIRE(axis != nullptr);
        CHECK(axis->name == "MoveY");
        CHECK(axis->bindings == std::vector<platform::AxisBinding>{ { .source = GamepadAxis::LeftY, .scale = -1.0f } });
        CHECK(requests.take().empty());
    }

    TEST_CASE("in a world without InputBindingRequests each call only warns")
    {
        std::vector<std::string> warnings;
        const auto sink = log::addSink([&warnings](const log::Message& message) {
            if (message.level == log::Level::Warn)
                warnings.emplace_back(message.text);
        });
        world::World scene;
        askForAll(scene);
        log::removeSink(sink);
        REQUIRE(warnings.size() == 3);
        CHECK(warnings.front().contains("bindings"));
    }
}
