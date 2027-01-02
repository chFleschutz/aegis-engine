#include <aegis/launch/game_module.h>
#include <aegis/reflect/field.h>

import std;
import aegis.game;

namespace math = aegis::math;

namespace examples
{
void registerSpawner(aegis::GameTypes& types);         // spawner.cpp
void registerCharacterInput(aegis::GameTypes& types);  // character_input.cpp
void registerActionSpawner(aegis::GameTypes& types);   // action_spawner.cpp
void registerOscillator(aegis::GameTypes& types);      // oscillator.cpp
void registerContactSound(aegis::GameTypes& types);    // contact_sound.cpp
void registerContactMover(aegis::GameTypes& types);    // contact_mover.cpp
void registerLauncher(aegis::GameTypes& types);        // launcher.cpp
void registerPressCounter(aegis::GameTypes& types);    // press_counter.cpp
void registerHud(aegis::GameTypes& types);             // hud.cpp
void registerPauseMenu(aegis::GameTypes& types);       // pause_menu.cpp
void registerQuickSave(aegis::GameTypes& types);       // quick_save.cpp
void registerClipToggle(aegis::GameTypes& types);      // clip_toggle.cpp
void registerControlsGallery(aegis::GameTypes& types); // controls_gallery.cpp
void registerFirstPerson(aegis::GameTypes& types);     // first_person.cpp
void registerCheckpoint(aegis::GameTypes& types);      // checkpoint.cpp
void registerJumpPad(aegis::GameTypes& types);         // jump_pad.cpp
void registerMusicSwitch(aegis::GameTypes& types);     // music_switch.cpp
void registerSoundPad(aegis::GameTypes& types);        // sound_pad.cpp
void registerGameFlow(aegis::GameTypes& types);        // game_flow.cpp
void registerWeapon(aegis::GameTypes& types);          // weapon.cpp
void registerExpire(aegis::GameTypes& types);          // expire.cpp
void registerRunner(aegis::GameTypes& types);          // runner.cpp

/// @brief Rotates its entity around the up axis
class Rotator : public aegis::Script
{
public:
    AEGIS_FIELD(speed, .unit = "rad/s") float speed{ 1.0f };

    void onUpdate(float deltaSeconds) override
    {
        auto& transform = entity().get<aegis::Transform>();
        transform.rotation *= math::Quat::fromAxisAngle(math::worldUp, speed * deltaSeconds);
    }
};

/// @brief Cycles the albedo of its entity's material through the colors
/// @note Changes the material for everything that uses it: give the entity a material of its own
class ColorChanger : public aegis::Script
{
public:
    AEGIS_FIELD(speed) float speed{ 0.5f };

    static void describe(auto& type) { type.template needs<aegis::MeshRenderer>(); }

    void onUpdate(float deltaSeconds) override
    {
        m_time += deltaSeconds * speed;
        const math::Float3 color{
            (std::sin(m_time + 0.0f) + 1.0f) / 2.0f,
            (std::sin(m_time + 2.0f) + 1.0f) / 2.0f,
            (std::sin(m_time + 4.0f) + 1.0f) / 2.0f
        };

        auto& material = entity().get<aegis::MeshRenderer>().material;
        if (!material)
            return; // None yet: it still loads, or the editor just added the MeshRenderer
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
class LightPulse : public aegis::Script
{
public:
    AEGIS_FIELD(speed, .unit = "rad/s") float speed{ 1.0f };

    static void describe(auto& type) { type.template needs<aegis::PointLight>(); }

    void onCreate() override { m_intensity = entity().get<aegis::PointLight>().intensity; }

    void onUpdate(float deltaSeconds) override
    {
        m_time += deltaSeconds * speed;
        entity().get<aegis::PointLight>().intensity = m_intensity * (std::sin(m_time) + 1.0f) / 2.0f;
    }

private:
    float m_intensity{ 0.0f };
    float m_time{ 0.0f };
};

void registerTypes(aegis::GameTypes& types)
{
    types.script<Rotator>("Rotator");
    types.script<ColorChanger>("ColorChanger");
    types.script<LightPulse>("LightPulse");

    registerSpawner(types);
    registerCharacterInput(types);
    registerActionSpawner(types);
    registerOscillator(types);
    registerContactSound(types);
    registerContactMover(types);
    registerLauncher(types);
    registerPressCounter(types);
    registerHud(types);
    registerPauseMenu(types);
    registerQuickSave(types);
    registerClipToggle(types);
    registerControlsGallery(types);
    registerFirstPerson(types);
    registerCheckpoint(types);
    registerJumpPad(types);
    registerMusicSwitch(types);
    registerSoundPad(types);
    registerGameFlow(types);
    registerWeapon(types);
    registerExpire(types);
    registerRunner(types);
}
}

AEGIS_GAME_MODULE({ .name = "Examples", .startupScene = "scenes/simple.scene", .registerTypes = examples::registerTypes })
