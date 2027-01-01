#include <aegis/launch/game_module.h>
#include <aegis/reflect/field.h>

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
}

namespace
{
/// @brief Rotates its entity around the up axis
class Rotator : public aegis::scripting::Script
{
public:
    AEGIS_FIELD(speed, .unit = "rad/s") float speed{ 1.0f };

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
    AEGIS_FIELD(speed) float speed{ 0.5f };

    static void describe(auto& type) { type.template needs<aegis::MeshRenderer>(); }

    void onUpdate(aegis::scripting::ScriptContext& context, float deltaSeconds) override
    {
        m_time += deltaSeconds * speed;
        const math::Float3 color{
            (std::sin(m_time + 0.0f) + 1.0f) / 2.0f,
            (std::sin(m_time + 2.0f) + 1.0f) / 2.0f,
            (std::sin(m_time + 4.0f) + 1.0f) / 2.0f
        };

        auto& material = context.get<aegis::MeshRenderer>().material;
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
class LightPulse : public aegis::scripting::Script
{
public:
    AEGIS_FIELD(speed, .unit = "rad/s") float speed{ 1.0f };

    static void describe(auto& type) { type.template needs<aegis::PointLight>(); }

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

void registerTypes(aegis::GameTypes& types)
{
    types.script<Rotator>("Rotator");
    types.script<ColorChanger>("ColorChanger");
    types.script<LightPulse>("LightPulse");

    types.check(examples::registerSpawner(types.registry()));
    types.check(examples::registerCharacterInput(types.registry()));
    types.check(examples::registerActionSpawner(types.registry()));
    types.check(examples::registerOscillator(types.registry()));
    types.check(examples::registerContactSound(types.registry()));
    types.check(examples::registerContactMover(types.registry()));
    types.check(examples::registerLauncher(types.registry()));
    types.check(examples::registerPressCounter(types.registry()));
    types.check(examples::registerHud(types.registry()));
    types.check(examples::registerPauseMenu(types.registry()));
    types.check(examples::registerQuickSave(types.registry()));
    types.check(examples::registerClipToggle(types.registry()));
    types.check(examples::registerControlsGallery(types.registry()));
    types.check(examples::registerFirstPerson(types.registry()));
    types.check(examples::registerCheckpoint(types.registry()));
    types.check(examples::registerJumpPad(types.registry()));
    types.check(examples::registerMusicSwitch(types.registry()));
    types.check(examples::registerSoundPad(types.registry()));
    types.check(examples::registerGameFlow(types.registry()));
    types.check(examples::registerWeapon(types.registry()));
    types.check(examples::registerExpire(types.registry()));
}
}

AEGIS_GAME_MODULE({ .name = "Examples", .startupScene = "scenes/simple.scene", .registerTypes = registerTypes })
