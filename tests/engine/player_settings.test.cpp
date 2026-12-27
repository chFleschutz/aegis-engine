#include <doctest/doctest.h>

import std;
import aegis.audio;
import aegis.engine;
import aegis.platform;
import aegis.reflect;
import aegis.rhi;
import aegis.scripting;
import aegis.serialize;

namespace
{
using aegis::busVolumes;
using aegis::DisplaySettings;
using aegis::displaySettings;
using aegis::PlayerSettings;
using aegis::audio::Bus;
using aegis::platform::WindowMode;
using aegis::rhi::PresentMode;

// 'settings' as a run started with these arguments applies them
auto started(const PlayerSettings& settings, std::initializer_list<const char*> arguments) -> DisplaySettings
{
    std::vector<const char*> args{ "app" };
    args.append_range(arguments);
    const auto desc = aegis::parseArgs(std::span<const char* const>{ args });
    REQUIRE(desc.has_value());
    return aegis::withCommandLine(displaySettings(settings), *desc);
}
}

TEST_SUITE("engine::displaySettings")
{
    TEST_CASE("a first run is windowed with vsync on and without a frame limit")
    {
        CHECK(displaySettings({}) == DisplaySettings{ .windowMode = WindowMode::Windowed, .presentMode = PresentMode::Fifo, .frameLimit = 0 });
    }

    TEST_CASE("fullscreen gives the window's mode, vsync the present mode and the frame limit itself")
    {
        CHECK(displaySettings({ .fullscreen = true }) == DisplaySettings{ .windowMode = WindowMode::Fullscreen, .presentMode = PresentMode::Fifo, .frameLimit = 0 });
        CHECK(displaySettings({ .vsync = false }) == DisplaySettings{ .windowMode = WindowMode::Windowed, .presentMode = PresentMode::Immediate, .frameLimit = 0 });
        CHECK(displaySettings({ .frameLimit = 30 }) == DisplaySettings{ .windowMode = WindowMode::Windowed, .presentMode = PresentMode::Fifo, .frameLimit = 30 });
    }
}

TEST_SUITE("engine::busVolumes")
{
    TEST_CASE("a first run plays every bus at its full volume")
    {
        CHECK(busVolumes({}) == std::array{ 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f });
    }

    TEST_CASE("a bus gets the square of its slider, which stays between 0 and 1")
    {
        const auto music = [](float slider) { return busVolumes({ .musicVolume = slider })[std::to_underlying(Bus::Music)]; };
        CHECK(music(1.0f) == 1.0f);
        CHECK(music(0.5f) == 0.25f);
        CHECK(music(0.0f) == 0.0f);
        CHECK(music(2.0f) == 1.0f);
        CHECK(music(-1.0f) == 0.0f);
    }

    TEST_CASE("each slider sets its own bus")
    {
        const auto volumes = busVolumes({ .masterVolume = 0.0f, .effectsVolume = 0.125f, .musicVolume = 0.25f, .ambienceVolume = 0.5f, .voiceVolume = 0.75f, .uiVolume = 1.0f });
        CHECK(volumes[std::to_underlying(Bus::Master)] == 0.0f);
        CHECK(volumes[std::to_underlying(Bus::Effects)] == 0.015625f);
        CHECK(volumes[std::to_underlying(Bus::Music)] == 0.0625f);
        CHECK(volumes[std::to_underlying(Bus::Ambience)] == 0.25f);
        CHECK(volumes[std::to_underlying(Bus::Voice)] == 0.5625f);
        CHECK(volumes[std::to_underlying(Bus::Ui)] == 1.0f);
    }
}

TEST_SUITE("engine::withCommandLine")
{
    constexpr PlayerSettings chosen{ .fullscreen = true, .vsync = false, .frameLimit = 30 };

    TEST_CASE("without the options the player's settings stay")
    {
        CHECK(started(chosen, {}) == displaySettings(chosen));
        CHECK(started({}, {}) == displaySettings({}));
    }

    TEST_CASE("--present-mode wins over vsync and leaves the rest")
    {
        CHECK(started(chosen, { "--present-mode", "mailbox" }) == DisplaySettings{ .windowMode = WindowMode::Fullscreen, .presentMode = PresentMode::Mailbox, .frameLimit = 30 });
        CHECK(started(chosen, { "--present-mode", "fifo" }).presentMode == PresentMode::Fifo);
    }

    TEST_CASE("--frame-limit wins over the settings' limit, 0 too, and leaves the rest")
    {
        CHECK(started(chosen, { "--frame-limit", "60" }) == DisplaySettings{ .windowMode = WindowMode::Fullscreen, .presentMode = PresentMode::Immediate, .frameLimit = 60 });
        CHECK(started(chosen, { "--frame-limit", "0" }).frameLimit == 0);
    }
}

TEST_SUITE("engine::registerPlayerSettings")
{
    TEST_CASE("the engine's types have the player's settings as player data, with every field")
    {
        aegis::reflect::TypeRegistry types;
        REQUIRE(aegis::registerEngineTypes(types).has_value());
        const auto* type = types.find<PlayerSettings>();
        REQUIRE(type);
        CHECK(type->name == "PlayerSettings");
        CHECK(aegis::scripting::isPlayerData(*type));
        CHECK(type->fields.size() == 9);
    }

    TEST_CASE("a settings file from before the volumes reads every volume as 1")
    {
        aegis::reflect::TypeRegistry types;
        REQUIRE(aegis::registerEngineTypes(types).has_value());
        const auto* type = types.find<PlayerSettings>();
        REQUIRE(type);
        constexpr std::string_view text{ R"({
  "id": "0000000000000000",
  "type": "PlayerData",
  "version": 1,
  "types": { "PlayerSettings": 1 },
  "fields": {
    "fullscreen": true,
    "vsync": false,
    "frameLimit": 30
  }
}
)" };
        PlayerSettings settings;
        const auto skipped = aegis::serialize::readPlayerData(text, *type, &settings);
        REQUIRE_MESSAGE(skipped, aegis::serialize::describe(skipped.error()));
        CHECK(skipped->empty());
        CHECK(settings.fullscreen);
        CHECK_FALSE(settings.vsync);
        CHECK(settings.frameLimit == 30);
        CHECK(busVolumes(settings) == busVolumes({}));
    }
}
