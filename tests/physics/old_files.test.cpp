#include <doctest/doctest.h>

import std;
import aegis.animation;
import aegis.assets.data;
import aegis.math;
import aegis.physics;
import aegis.reflect;
import aegis.scripting;
import aegis.serialize;
import aegis.world;

// Files recorded before the names and units in them changed (golden/old_names*, never written again): a scene with a fly
// camera, a character and a joint attachment, a prefab it instances with an override of each of the last two, and a save
// game of that scene after ten steps. The values below are what they hold.

namespace
{
using namespace aegis;
using animation::JointAttachment;
using physics::CharacterController;
using scripting::KinematicMovementController;

constexpr std::uint64_t PREFAB{ 0x5d2c8e41a7f09b36 };
constexpr std::uint64_t CAMERA{ 0x1c5e09b7f3a8d264 };
constexpr std::uint64_t HERO{ 0x2a7b6c5d4e3f2011 };
constexpr std::uint64_t SWORD{ 0x2b9d3e7f10426a85 };
constexpr std::uint64_t HOLDER{ 0x3b0f5e2a9c1d4e77 };
constexpr std::uint64_t GUARD{ 0x6e4a1f0b8d2c7395 };  // In the prefab
constexpr std::uint64_t SHIELD{ 0x7a21e4c90d3b5f86 }; // In the prefab

auto readGolden(std::string_view name) -> std::string
{
    std::ifstream file{ std::filesystem::path{ AEGIS_TEST_GOLDEN_DIR } / name, std::ios::binary };
    REQUIRE(file.good());
    return { std::istreambuf_iterator<char>{ file }, {} };
}

// The types of the golden files, and their prefab, which 'prepare' hands to the instance as the asset library does
class Files
{
public:
    Files()
    {
        REQUIRE(world::registerComponents(types).has_value());
        REQUIRE(serialize::registerComponents(types).has_value());
        REQUIRE(physics::registerComponents(types).has_value());
        REQUIRE(animation::registerComponents(types).has_value());
        REQUIRE(scripting::registerKinematicMovementController(types).has_value());
        auto parsed = serialize::parseScene(readGolden("old_names_prefab.scene"), types);
        REQUIRE(parsed.has_value());
        m_prefab = assets::AssetRef<serialize::Scene>::ready(assets::AssetId{ PREFAB }, std::make_shared<serialize::Scene>(std::move(*parsed)));
    }

    auto prepare() const -> serialize::PrepareComponent
    {
        return [this](const reflect::TypeInfo& type, void* component) {
            if (type.type == typeid(serialize::SceneInstance))
                static_cast<serialize::SceneInstance*>(component)->scene = m_prefab;
        };
    }

    reflect::TypeRegistry types;

private:
    assets::AssetRef<serialize::Scene> m_prefab;
};

template<class T>
auto component(world::Registry& registry, std::uint64_t id) -> T&
{
    const auto entity = registry.find(StableId{ id });
    REQUIRE(entity);
    REQUIRE(registry.has<T>(entity));
    return registry.get<T>(entity);
}

// The values of the files, in the members of today
void checkValues(world::Registry& registry)
{
    const auto& scripts = component<scripting::Scripts>(registry, CAMERA).entries;
    REQUIRE(scripts.size() == 1);
    const auto* camera = dynamic_cast<const KinematicMovementController*>(scripts.front().script.get());
    REQUIRE(camera);
    CHECK(camera->moveSpeed == 12.0f);
    CHECK(camera->lookSpeed == 0.75f);
    CHECK(camera->mouseSensitivity == 0.002f);
    CHECK(camera->mousePanSpeed == 0.05f);

    const auto& hero = component<CharacterController>(registry, HERO);
    CHECK(hero.maxSlope == 35.0f);
    CHECK(hero.radius == 0.25f);
    CHECK(hero.stepHeight == 0.4f);
    const auto& sword = component<JointAttachment>(registry, SWORD);
    CHECK(sword.joint == "hand");
    CHECK(sword.translation == math::Float3{ 0.25f, -0.5f, 1.5f });
    CHECK(sword.scale == math::Float3{ 2.0f });

    // The prefab's own radius and joint, with the scene's overrides of the slope (60 degrees) and the offset
    const auto& guard = component<CharacterController>(registry, serialize::deriveEntityId(HOLDER, GUARD));
    CHECK(guard.radius == 0.35f);
    CHECK(guard.maxSlope == 60.0f);
    const auto& shield = component<JointAttachment>(registry, serialize::deriveEntityId(HOLDER, SHIELD));
    CHECK(shield.joint == "arm");
    CHECK(shield.translation == math::Float3{ 0.0f, 0.5f, 0.125f });
}
}

TEST_SUITE("physics golden files with old names and units")
{
    TEST_CASE("a scene and its prefab's overrides load with the same values, also after a save under the names of today")
    {
        const Files files;
        auto scene = serialize::parseScene(readGolden("old_names.scene"), files.types);
        REQUIRE(scene.has_value());
        world::Registry registry;
        REQUIRE(serialize::instantiate(registry, files.types, *scene, files.prepare()).has_value());
        checkValues(registry);

        auto saved = serialize::saveScene(registry, files.types, scene->id);
        REQUIRE(saved.has_value());
        auto again = serialize::parseScene(serialize::writeScene(*saved).value(), files.types);
        REQUIRE(again.has_value());
        world::Registry reloaded;
        REQUIRE(serialize::instantiate(reloaded, files.types, *again, files.prepare()).has_value());
        checkValues(reloaded);
    }

    TEST_CASE("the prefab alone loads with its own values")
    {
        const Files files;
        auto prefab = serialize::parseScene(readGolden("old_names_prefab.scene"), files.types);
        REQUIRE(prefab.has_value());
        world::Registry registry;
        REQUIRE(serialize::instantiate(registry, files.types, *prefab).has_value());
        CHECK(component<CharacterController>(registry, GUARD).maxSlope == 40.0f);
        CHECK(component<JointAttachment>(registry, SHIELD).translation == math::Float3{ 1.0f, 2.0f, 3.0f });
    }

    TEST_CASE("a save game loads with the same values, also after a save under the names of today")
    {
        const Files files;
        auto text = readGolden("old_names.save");
        for (const auto* pass : { "recorded", "saved again" })
        {
            CAPTURE(pass);
            auto saveGame = serialize::parseSaveGame(text, files.types);
            REQUIRE(saveGame.has_value());
            world::World world;
            REQUIRE(serialize::restore(world, files.types, *saveGame, files.prepare()).has_value());
            checkValues(world.registry());
            CHECK(world.time().steps == 10);
            CHECK(component<CharacterController>(world.registry(), HERO).saved.set);

            auto again = serialize::snapshot(world, files.types);
            REQUIRE(again.has_value());
            text = serialize::writeSaveGame(*again).value();
        }
    }
}
