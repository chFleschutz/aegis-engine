#include <doctest/doctest.h>

import std;
import aegis.core;
import aegis.engine;
import aegis.platform;
import aegis.scripting;

namespace
{
using namespace aegis;
using platform::AxisBinding;
using platform::AxisPair;
using platform::GamepadAxis;
using platform::InputMap;
using platform::InputSource;
using platform::Key;
using Requests = scripting::InputBindingRequests;

// A project's map: "Jump" (Space), "Fire" (F) and "MoveX" (A/D).
auto projectMap() -> InputMap
{
    InputMap map;
    REQUIRE(map.addAction("Jump", { Key::Space }));
    REQUIRE(map.addAction("Fire", { Key::F }));
    REQUIRE(map.addAxis("MoveX", { { .source = AxisPair{ Key::A, Key::D } } }));
    return map;
}

class WarningCapture
{
public:
    WarningCapture() :
        m_sink{ log::addSink([this](const log::Message& message) {
            if (message.level == log::Level::Warn)
                lines.emplace_back(message.text);
        }) }
    {
    }
    WarningCapture(const WarningCapture&) = delete;
    auto operator=(const WarningCapture&) -> WarningCapture& = delete;
    ~WarningCapture() { log::removeSink(m_sink); }

    std::vector<std::string> lines;

private:
    decltype(log::addSink({})) m_sink;
};
}

TEST_SUITE("engine::applyInputRequests")
{
    TEST_CASE("replaces the bindings of an action and an axis and leaves the others")
    {
        auto map = projectMap();
        const std::vector<AxisBinding> axis{ { .source = GamepadAxis::LeftX, .scale = -0.5f } };
        const std::vector<Requests::Request> requests{ Requests::SetAction{ "Jump", { Key::F, Key::J } }, Requests::SetAxis{ "MoveX", axis } };
        CHECK(applyInputRequests(map, projectMap(), requests));
        CHECK(*map.action("Jump") == std::vector<InputSource>{ Key::F, Key::J }); // Fire's key too
        CHECK(*map.action("Fire") == std::vector<InputSource>{ Key::F });
        CHECK(*map.axis("MoveX") == axis);
    }

    TEST_CASE("runs the requests in order around a reset")
    {
        auto map = projectMap();
        const std::vector<Requests::Request> requests{ Requests::SetAction{ "Jump", { Key::J } }, Requests::SetAction{ "Fire", { Key::K } }, Requests::Reset{},
            Requests::SetAction{ "Fire", { Key::L } } };
        CHECK(applyInputRequests(map, projectMap(), requests));
        CHECK(*map.action("Jump") == std::vector<InputSource>{ Key::Space });
        CHECK(*map.action("Fire") == std::vector<InputSource>{ Key::L });
    }

    TEST_CASE("leaves out an unknown name and a binding no file can hold, with a warning each")
    {
        auto map = projectMap();
        const std::vector<Requests::Request> requests{ Requests::SetAction{ "Dash", { Key::J } }, Requests::SetAxis{ "Jump", { { .source = GamepadAxis::LeftX } } },
            Requests::SetAction{ "Jump", { Key::Unknown } }, Requests::SetAxis{ "MoveX", { { .source = AxisPair{ GamepadAxis::LeftX, Key::D } } } } };
        const WarningCapture warnings;
        CHECK_FALSE(applyInputRequests(map, projectMap(), requests));
        CHECK(*map.action("Jump") == std::vector<InputSource>{ Key::Space });
        CHECK(*map.axis("MoveX") == *projectMap().axis("MoveX"));
        REQUIRE(warnings.lines.size() == 4);
        CHECK(warnings.lines[0].contains("'Dash'"));
        CHECK(warnings.lines[1].contains("no axis"));
        CHECK(warnings.lines[2].contains("without a name"));
        CHECK(warnings.lines[3].contains("in a pair"));
    }
}
