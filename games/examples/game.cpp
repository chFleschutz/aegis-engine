#include <aegis/launch/game_module.h>

import std;
import aegis.game;

namespace math = aegis::math;

namespace examples
{
auto registerSpawner(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>;         // spawner.cpp
auto registerCharacterInput(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>;  // character_input.cpp
auto registerActionSpawner(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>;   // action_spawner.cpp
auto registerOscillator(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>;      // oscillator.cpp
auto registerContactSound(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>;    // contact_sound.cpp
auto registerContactMover(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>;    // contact_mover.cpp
auto registerLauncher(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>;        // launcher.cpp
auto registerPressCounter(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>;    // press_counter.cpp
auto registerHud(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>;             // hud.cpp
auto registerPauseMenu(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>;       // pause_menu.cpp
auto registerQuickSave(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>;       // quick_save.cpp
auto registerClipToggle(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>;      // clip_toggle.cpp
auto registerControlsGallery(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>; // controls_gallery.cpp
auto registerFirstPerson(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>;     // first_person.cpp
auto registerCheckpoint(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>;      // checkpoint.cpp
auto registerJumpPad(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>;         // jump_pad.cpp
auto registerMusicSwitch(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>;     // music_switch.cpp
auto registerSoundPad(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>;        // sound_pad.cpp
auto registerGameFlow(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>;        // game_flow.cpp
auto registerWeapon(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>;          // weapon.cpp
auto registerExpire(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>;          // expire.cpp
auto registerRunner(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>;          // runner.cpp
}

namespace
{
/// @brief Rotates its entity around the up axis
class Rotator : public aegis::scripting::Script
{
public:
    float speed{ 1.0f }; // Radians per second, a registered field

    void onUpdate(aegis::scripting::ScriptContext& context, float deltaSeconds) override
    {
        auto& transform = context.get<aegis::Transform>();
        transform.rotation *= math::Quat::fromAxisAngle(aegis::math::world::up<float>, speed * deltaSeconds);
    }
};

/// @brief Cycles the albedo of its entity's material through the colors
/// @note Changes the material for everything that uses it: give the entity a material of its own
class ColorChanger : public aegis::scripting::Script
{
public:
    float speed{ 0.5f }; // A registered field

    void onUpdate(aegis::scripting::ScriptContext& context, float deltaSeconds) override
    {
        m_time += deltaSeconds * speed;
        const math::Float3 color{
            (std::sin(m_time + 0.0f) + 1.0f) / 2.0f,
            (std::sin(m_time + 2.0f) + 1.0f) / 2.0f,
            (std::sin(m_time + 4.0f) + 1.0f) / 2.0f
        };

        auto& material = context.get<aegis::MeshRenderer>().material;
        if (auto set = material->setParameter(aegis::assets::pbr::albedo, color); !set && !m_warned)
        {
            aegis::log::warn("ColorChanger can't set the albedo of its material");
            m_warned = true;
        }
    }

private:
    float m_time{ 0.0f };
    bool m_warned{ false };
};

/// @brief Pulses the intensity of its entity's point light between zero and the intensity it started with
class LightPulse : public aegis::scripting::Script
{
public:
    float speed{ 1.0f }; // Radians per second, a registered field

    void onCreate(aegis::scripting::ScriptContext& context) override { m_intensity = context.get<aegis::PointLight>().intensity; }

    void onUpdate(aegis::scripting::ScriptContext& context, float deltaSeconds) override
    {
        m_time += deltaSeconds * speed;
        context.get<aegis::PointLight>().intensity = m_intensity * (std::sin(m_time) + 1.0f) / 2.0f;
    }

private:
    float m_intensity{ 0.0f };
    float m_time{ 0.0f };
};

auto registerTypes(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>
{
    return aegis::scripting::registerScript<Rotator>(types, "Rotator")
        .and_then([](auto builder) { return builder.field("speed", &Rotator::speed).status(); })
        .and_then([&types] { return aegis::scripting::registerScript<ColorChanger>(types, "ColorChanger"); })
        .and_then([](auto builder) { return builder.field("speed", &ColorChanger::speed).status(); })
        .and_then([&types] { return aegis::scripting::registerScript<LightPulse>(types, "LightPulse"); })
        .and_then([](auto builder) { return builder.field("speed", &LightPulse::speed).status(); })
        .and_then([&types] { return examples::registerSpawner(types); })
        .and_then([&types] { return examples::registerCharacterInput(types); })
        .and_then([&types] { return examples::registerActionSpawner(types); })
        .and_then([&types] { return examples::registerOscillator(types); })
        .and_then([&types] { return examples::registerContactSound(types); })
        .and_then([&types] { return examples::registerContactMover(types); })
        .and_then([&types] { return examples::registerLauncher(types); })
        .and_then([&types] { return examples::registerPressCounter(types); })
        .and_then([&types] { return examples::registerHud(types); })
        .and_then([&types] { return examples::registerPauseMenu(types); })
        .and_then([&types] { return examples::registerQuickSave(types); })
        .and_then([&types] { return examples::registerClipToggle(types); })
        .and_then([&types] { return examples::registerControlsGallery(types); })
        .and_then([&types] { return examples::registerFirstPerson(types); })
        .and_then([&types] { return examples::registerCheckpoint(types); })
        .and_then([&types] { return examples::registerJumpPad(types); })
        .and_then([&types] { return examples::registerMusicSwitch(types); })
        .and_then([&types] { return examples::registerSoundPad(types); })
        .and_then([&types] { return examples::registerGameFlow(types); })
        .and_then([&types] { return examples::registerWeapon(types); })
        .and_then([&types] { return examples::registerExpire(types); })
        .and_then([&types] { return examples::registerRunner(types); });
}
}

AEGIS_GAME_MODULE({ .name = "Examples", .startupScene = "scenes/simple.scene", .registerTypes = registerTypes })
