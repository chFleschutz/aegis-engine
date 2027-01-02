#include <doctest/doctest.h>

#include "aegis/reflect/field.h"

import std;
import aegis.assets.data;
import aegis.math;
import aegis.reflect;
import aegis.scripting;
import aegis.serialize;
import aegis.world;

namespace math = aegis::math;

namespace
{
using aegis::reflect::Node;
using aegis::reflect::TypeRegistry;
using aegis::serialize::ErrorCode;
using aegis::serialize::Scene;
using aegis::world::Entity;
using aegis::world::Registry;

enum class Armor
{
    None,
    Light,
    Heavy,
};

// A game's component, unknown to the engine
struct Health
{
    float value{ 100.0f };
    Armor armor{ Armor::None };
};

// A game's component that declares its fields, one of them renamed
struct Shield
{
    AEGIS_FIELD(strength, .formerly = "amount") float strength{ 1.0f };
    AEGIS_FIELD(hits, .state = true) int hits{ 0 };
};

// A game's script
class Spinner : public aegis::scripting::Script
{
public:
    float speed{ 1.0f };
};

// A game's component that names other entities
struct Sensor
{
    aegis::EntityRef target;
    aegis::EntityRef self;
    aegis::EntityRef unset;
};

// A game's script that names another entity
class Opener : public aegis::scripting::Script
{
public:
    aegis::EntityRef gate;
};

// A game's script that names an asset
class Shooter : public aegis::scripting::Script
{
public:
    aegis::assets::AssetRef<aegis::serialize::Scene> projectile;
};
}

template<>
struct aegis::reflect::EnumNames<Armor>
{
    static constexpr auto values = std::to_array<std::pair<std::string_view, Armor>>({
        { "None", Armor::None },
        { "Light", Armor::Light },
        { "Heavy", Armor::Heavy },
    });
};

namespace
{
auto registerTypes(TypeRegistry& types) -> void
{
    REQUIRE(aegis::world::registerComponents(types).has_value());
    auto health = aegis::world::registerComponent<Health>(types, "Health");
    REQUIRE(health.has_value());
    REQUIRE(health->field("value", &Health::value).field("armor", &Health::armor).status().has_value());
    auto spinner = aegis::scripting::registerScript<Spinner>(types, "Spinner");
    REQUIRE(spinner.has_value());
    REQUIRE(spinner->field("speed", &Spinner::speed).status().has_value());
}

auto readFile(const std::filesystem::path& path) -> std::string
{
    std::ifstream file{ path, std::ios::binary };
    REQUIRE(file.good());
    return std::string{ std::istreambuf_iterator<char>{ file }, {} };
}

// The golden file without carriage returns, which a Windows checkout may add
auto golden() -> std::string
{
    std::string text = readFile(std::filesystem::path{ AEGIS_TEST_GOLDEN_DIR } / "scene.scene");
    std::erase(text, '\r');
    return text;
}

// A scene file around `entities` (the text of the entity list) that lists `types` in its header
auto sceneText(std::string_view entities, std::string_view types = R"("Health": 1, "Spinner": 1, "Transform": 1)") -> std::string
{
    return std::format(R"({{
  "type": "Scene",
  "id": "00000000000000aa",
  "version": 1,
  "types": {{ {} }},
  "entities": [
{}
  ]
}}
)",
        types, entities);
}

auto entityText(std::string_view id, std::string_view rest = {}) -> std::string
{
    return std::format(R"(    {{ "id": "{}", "name": "E"{} }},)", id, rest);
}

auto parse(const std::string& text, const TypeRegistry& types) -> std::expected<Scene, aegis::serialize::Error>
{
    return aegis::serialize::parseScene(text, types);
}

// A world with a hierarchy, built-in and game components, a tag and a script
auto buildWorld(Registry& registry, const TypeRegistry& types) -> void
{
    auto lamp = registry.createWithId(0x1c5e09b7f3a8d264, "Lamp", { 0.0f, 0.0f, 1.5f });
    registry.add<aegis::PointLight>(lamp, math::Float3{ 1.0f, 0.5f, 0.25f }, 200.0f);
    auto bulb = registry.createWithId(0x7a21e4c90d3b5f86, "Spinning Bulb", { 0.0f, 0.0f, 0.25f });
    registry.add<aegis::DynamicTag>(bulb);
    auto crate = registry.createWithId(0x3b0f5e2a9c1d4e77, "Crate", { 2.0f, -1.0f, 0.0f });
    registry.add<Health>(crate, 75.0f, Armor::Heavy);
    registry.get<aegis::Transform>(crate).scale = math::Float3{ 0.5f };
    REQUIRE(registry.addChild(lamp, bulb));
    REQUIRE(registry.addChild(lamp, crate));

    auto spinner = aegis::scripting::attachScript(registry, types, bulb, "Spinner");
    REQUIRE(spinner.has_value());
    static_cast<Spinner*>(*spinner)->speed = 2.5f;
}

auto saveText(Registry& registry, const TypeRegistry& types) -> std::string
{
    auto scene = aegis::serialize::saveScene(registry, types, 0x9d41c7e0a25b6f18);
    REQUIRE(scene.has_value());
    return aegis::serialize::writeScene(*scene).value();
}
}

TEST_SUITE("serialize::scene")
{
    TEST_CASE("saves, loads and saves a world to identical bytes")
    {
        TypeRegistry types;
        registerTypes(types);
        Registry original;
        buildWorld(original, types);
        const std::string first = saveText(original, types);

        auto scene = parse(first, types);
        REQUIRE(scene.has_value());
        Registry loaded;
        REQUIRE(aegis::serialize::instantiate(loaded, types, *scene).has_value());
        CHECK(saveText(loaded, types) == first);
    }

    TEST_CASE("keeps a reordered sibling order through a scene file")
    {
        TypeRegistry types;
        registerTypes(types);
        Registry original;
        buildWorld(original, types);
        const auto lamp = original.find(aegis::StableId{ 0x1c5e09b7f3a8d264 });
        const auto crate = original.find(aegis::StableId{ 0x3b0f5e2a9c1d4e77 });
        REQUIRE(original.insertChild(lamp, crate, 0));

        auto scene = parse(saveText(original, types), types);
        REQUIRE(scene.has_value());
        Registry loaded;
        REQUIRE(aegis::serialize::instantiate(loaded, types, *scene).has_value());

        const auto loadedLamp = loaded.find(aegis::StableId{ 0x1c5e09b7f3a8d264 });
        const auto first = loaded.get<aegis::Children>(loadedLamp).first;
        REQUIRE(first);
        CHECK(first == loaded.find(aegis::StableId{ 0x3b0f5e2a9c1d4e77 }));
        CHECK(loaded.get<aegis::Siblings>(first).next == loaded.find(aegis::StableId{ 0x7a21e4c90d3b5f86 }));
    }

    TEST_CASE("restores names, values, tags, scripts and the sibling order")
    {
        TypeRegistry types;
        registerTypes(types);
        Registry original;
        buildWorld(original, types);
        auto scene = parse(saveText(original, types), types);
        REQUIRE(scene.has_value());
        Registry loaded;
        REQUIRE(aegis::serialize::instantiate(loaded, types, *scene).has_value());

        CHECK(loaded.entityCount() == 3);
        auto lamp = loaded.find(aegis::StableId{ 0x1c5e09b7f3a8d264 });
        auto bulb = loaded.find(aegis::StableId{ 0x7a21e4c90d3b5f86 });
        auto crate = loaded.find(aegis::StableId{ 0x3b0f5e2a9c1d4e77 });
        REQUIRE(lamp);
        REQUIRE(bulb);
        REQUIRE(crate);
        CHECK(loaded.get<aegis::Name>(lamp).name == "Lamp");
        CHECK(loaded.get<aegis::PointLight>(lamp).intensity == 200.0f);
        CHECK(loaded.get<aegis::PointLight>(lamp).color.y == 0.5f);
        CHECK(loaded.get<Health>(crate).armor == Armor::Heavy);
        CHECK(loaded.get<aegis::Transform>(crate).scale.x == 0.5f);
        CHECK(loaded.has<aegis::DynamicTag>(bulb));
        CHECK_FALSE(loaded.has<aegis::DynamicTag>(crate));

        CHECK(loaded.get<aegis::Children>(lamp).first == bulb); // Sibling order kept
        CHECK(loaded.get<aegis::Children>(lamp).last == crate);
        CHECK(loaded.get<aegis::Parent>(crate).entity == lamp);

        REQUIRE(loaded.has<aegis::scripting::Scripts>(bulb));
        const auto& entries = loaded.get<aegis::scripting::Scripts>(bulb).entries;
        REQUIRE(entries.size() == 1);
        CHECK(entries[0].name == "Spinner");
        CHECK(static_cast<Spinner*>(entries[0].script.get())->speed == 2.5f);
    }

    TEST_CASE("round-trips a camera's post-processing settings")
    {
        TypeRegistry types;
        registerTypes(types);
        Registry original;
        const auto camera = original.createWithId(0xc0ffee0000000002, "Camera");
        original.add<aegis::Camera>(camera);
        original.add<aegis::PostProcess>(camera, aegis::PostProcess{
                                                     .toneMapping = aegis::ToneMapping::Reinhard,
                                                     .exposureMode = aegis::ExposureMode::Auto,
                                                     .exposure = 2.5f,
                                                     .exposureCompensation = -1.5f,
                                                     .minExposure = -4.0f,
                                                     .maxExposure = 6.0f,
                                                     .adaptationSpeedUp = 2.0f,
                                                     .adaptationSpeedDown = 0.5f,
                                                     .gamma = 2.0f,
                                                     .bloomIntensity = 0.75f,
                                                     .bloomThreshold = 1.25f,
                                                     .bloomSoftThreshold = 0.25f,
                                                     .temperature = 4200.0f,
                                                     .tint = -0.25f,
                                                     .colorFilter = math::Float3{ 1.0f, 0.75f, 0.5f },
                                                     .contrast = 1.25f,
                                                     .saturation = 0.5f,
                                                     .colorLut = aegis::assets::AssetRef<aegis::assets::Texture>{ aegis::assets::AssetId{ 0x1a2b3c4d5e6f7081 } },
                                                     .colorLutIntensity = 0.6f,
                                                     .vignetteIntensity = 0.75f,
                                                     .vignetteSmoothness = 0.25f,
                                                 });
        const std::string text = saveText(original, types);
        CHECK(text.find(R"("toneMapping": "Reinhard")") != std::string::npos);
        CHECK(text.find(R"("exposureMode": "Auto")") != std::string::npos);
        // The manual exposure is inactive in Auto mode: not saved, so it loads as its default
        CHECK(text.find(R"("exposure":)") == std::string::npos);
        CHECK(text.find(R"("colorLut": "1a2b3c4d5e6f7081")") != std::string::npos);

        auto scene = parse(text, types);
        REQUIRE(scene.has_value());
        Registry loaded;
        REQUIRE(aegis::serialize::instantiate(loaded, types, *scene).has_value());
        const auto loadedCamera = loaded.find(aegis::StableId{ 0xc0ffee0000000002 });
        REQUIRE(loaded.has<aegis::PostProcess>(loadedCamera));
        const auto& settings = loaded.get<aegis::PostProcess>(loadedCamera);
        CHECK(settings.toneMapping == aegis::ToneMapping::Reinhard);
        CHECK(settings.exposureMode == aegis::ExposureMode::Auto);
        CHECK(settings.exposure == aegis::PostProcess{}.exposure);
        CHECK(settings.exposureCompensation == -1.5f);
        CHECK(settings.minExposure == -4.0f);
        CHECK(settings.maxExposure == 6.0f);
        CHECK(settings.adaptationSpeedUp == 2.0f);
        CHECK(settings.adaptationSpeedDown == 0.5f);
        CHECK(settings.gamma == 2.0f);
        CHECK(settings.bloomIntensity == 0.75f);
        CHECK(settings.bloomThreshold == 1.25f);
        CHECK(settings.bloomSoftThreshold == 0.25f);
        CHECK(settings.temperature == 4200.0f);
        CHECK(settings.tint == -0.25f);
        CHECK(settings.colorFilter == math::Float3{ 1.0f, 0.75f, 0.5f });
        CHECK(settings.contrast == 1.25f);
        CHECK(settings.saturation == 0.5f);
        CHECK(settings.colorLut.id() == aegis::assets::AssetId{ 0x1a2b3c4d5e6f7081 });
        CHECK(settings.colorLutIntensity == 0.6f);
        CHECK(settings.vignetteIntensity == 0.75f);
        CHECK(settings.vignetteSmoothness == 0.25f);
        CHECK(saveText(loaded, types) == text);
    }

    TEST_CASE("round-trips a post-process volume")
    {
        TypeRegistry types;
        registerTypes(types);
        Registry original;
        const auto box = original.createWithId(0xc0ffee0000000003, "Cave", { 1.0f, 2.0f, 3.0f });
        original.get<aegis::Transform>(box).scale = math::Float3{ 4.0f, 6.0f, 2.0f };
        original.add<aegis::PostProcessVolume>(box, aegis::PostProcessVolume{ .unbounded = false, .priority = 2.0f, .blendDistance = 0.5f });
        original.add<aegis::PostProcess>(box, aegis::PostProcess{ .exposure = 0.5f });
        const auto everywhere = original.createWithId(0xc0ffee0000000004, "Outdoors");
        original.add<aegis::PostProcessVolume>(everywhere, aegis::PostProcessVolume{ .unbounded = true });
        const std::string text = saveText(original, types);
        CHECK(text.find(R"("PostProcessVolume")") != std::string::npos);

        auto scene = parse(text, types);
        REQUIRE(scene.has_value());
        Registry loaded;
        REQUIRE(aegis::serialize::instantiate(loaded, types, *scene).has_value());
        const auto loadedBox = loaded.find(aegis::StableId{ 0xc0ffee0000000003 });
        REQUIRE(loaded.has<aegis::PostProcessVolume>(loadedBox));
        const auto& volume = loaded.get<aegis::PostProcessVolume>(loadedBox);
        CHECK_FALSE(volume.unbounded);
        CHECK(volume.priority == 2.0f);
        CHECK(volume.blendDistance == 0.5f);
        REQUIRE(loaded.has<aegis::PostProcess>(loadedBox));
        CHECK(loaded.get<aegis::PostProcess>(loadedBox).exposure == 0.5f);
        const auto loadedEverywhere = loaded.find(aegis::StableId{ 0xc0ffee0000000004 });
        REQUIRE(loaded.has<aegis::PostProcessVolume>(loadedEverywhere));
        CHECK(loaded.get<aegis::PostProcessVolume>(loadedEverywhere).unbounded);
        CHECK_FALSE(loaded.has<aegis::PostProcess>(loadedEverywhere));
        CHECK(saveText(loaded, types) == text);
    }

    TEST_CASE("round-trips a height fog")
    {
        TypeRegistry types;
        registerTypes(types);
        Registry original;
        const auto fog = original.createWithId(0xc0ffee0000000005, "Fog", { 0.0f, 0.0f, -3.0f });
        original.add<aegis::HeightFog>(fog, aegis::HeightFog{
                                                .color = { 0.25f, 0.5f, 0.75f },
                                                .density = 0.125f,
                                                .heightFalloff = 0.5f,
                                                .startDistance = 4.0f,
                                                .maxOpacity = 0.75f,
                                                .sunColor = { 1.0f, 0.75f, 0.5f },
                                                .sunIntensity = 2.0f,
                                                .sunExponent = 16.0f,
                                            });
        const std::string text = saveText(original, types);
        CHECK(text.find(R"("HeightFog")") != std::string::npos);

        auto scene = parse(text, types);
        REQUIRE(scene.has_value());
        Registry loaded;
        REQUIRE(aegis::serialize::instantiate(loaded, types, *scene).has_value());
        const auto loadedFog = loaded.find(aegis::StableId{ 0xc0ffee0000000005 });
        REQUIRE(loaded.has<aegis::HeightFog>(loadedFog));
        const auto& settings = loaded.get<aegis::HeightFog>(loadedFog);
        CHECK(settings.color == math::Float3{ 0.25f, 0.5f, 0.75f });
        CHECK(settings.density == 0.125f);
        CHECK(settings.heightFalloff == 0.5f);
        CHECK(settings.startDistance == 4.0f);
        CHECK(settings.maxOpacity == 0.75f);
        CHECK(settings.sunColor == math::Float3{ 1.0f, 0.75f, 0.5f });
        CHECK(settings.sunIntensity == 2.0f);
        CHECK(settings.sunExponent == 16.0f);
        CHECK(loaded.get<aegis::Transform>(loadedFog).location.z == -3.0f);
        CHECK(saveText(loaded, types) == text);
    }

    TEST_CASE("round-trips a billboard")
    {
        TypeRegistry types;
        registerTypes(types);
        Registry original;
        const auto beam = original.createWithId(0xc0ffee0000000006, "Beam");
        original.add<aegis::Billboard>(beam, aegis::Billboard{
                                                 .texture = aegis::assets::AssetRef<aegis::assets::Texture>{ aegis::assets::AssetId{ 0x1a2b3c4d5e6f7081 } },
                                                 .color = { 1.0f, 0.5f, 0.25f, 0.75f },
                                                 .intensity = 6.0f,
                                                 .size = { 0.125f, 2.0f },
                                                 .facing = aegis::BillboardFacing::Axis,
                                                 .blend = aegis::SpriteBlend::Additive,
                                             });
        const std::string text = saveText(original, types);
        CHECK(text.find(R"("texture": "1a2b3c4d5e6f7081")") != std::string::npos);
        CHECK(text.find(R"("facing": "Axis")") != std::string::npos);
        CHECK(text.find(R"("blend": "Additive")") != std::string::npos);

        auto scene = parse(text, types);
        REQUIRE(scene.has_value());
        Registry loaded;
        REQUIRE(aegis::serialize::instantiate(loaded, types, *scene).has_value());
        const auto loadedBeam = loaded.find(aegis::StableId{ 0xc0ffee0000000006 });
        REQUIRE(loaded.has<aegis::Billboard>(loadedBeam));
        const auto& billboard = loaded.get<aegis::Billboard>(loadedBeam);
        CHECK(billboard.texture.id() == aegis::assets::AssetId{ 0x1a2b3c4d5e6f7081 });
        CHECK(billboard.color == math::Float4{ 1.0f, 0.5f, 0.25f, 0.75f });
        CHECK(billboard.intensity == 6.0f);
        CHECK(billboard.size == math::Float2{ 0.125f, 2.0f });
        CHECK(billboard.facing == aegis::BillboardFacing::Axis);
        CHECK(billboard.blend == aegis::SpriteBlend::Additive);
        CHECK(saveText(loaded, types) == text);
    }

    TEST_CASE("round-trips a decal")
    {
        TypeRegistry types;
        registerTypes(types);
        Registry original;
        const auto hole = original.createWithId(0xc0ffee0000000008, "Hole");
        original.add<aegis::Decal>(hole, aegis::Decal{
                                             .material = aegis::assets::AssetRef<aegis::assets::Material>{ aegis::assets::AssetId{ 0x1a2b3c4d5e6f7082 } },
                                             .opacity = 0.75f,
                                             .angleFade = 0.5f,
                                             .order = -3,
                                         });
        const std::string text = saveText(original, types);
        CHECK(text.find(R"("material": "1a2b3c4d5e6f7082")") != std::string::npos);

        auto scene = parse(text, types);
        REQUIRE(scene.has_value());
        Registry loaded;
        REQUIRE(aegis::serialize::instantiate(loaded, types, *scene).has_value());
        const auto loadedHole = loaded.find(aegis::StableId{ 0xc0ffee0000000008 });
        REQUIRE(loaded.has<aegis::Decal>(loadedHole));
        const auto& decal = loaded.get<aegis::Decal>(loadedHole);
        CHECK(decal.material.id() == aegis::assets::AssetId{ 0x1a2b3c4d5e6f7082 });
        CHECK(decal.opacity == 0.75f);
        CHECK(decal.angleFade == 0.5f);
        CHECK(decal.order == -3);
        CHECK(saveText(loaded, types) == text);
    }

    TEST_CASE("round-trips a view model")
    {
        TypeRegistry types;
        registerTypes(types);
        Registry original;
        const auto weapon = original.createWithId(0xc0ffee0000000007, "Weapon");
        original.add<aegis::ViewModel>(weapon, aegis::ViewModel{ .fov = 0.75f, .depthScale = 0.125f });
        const std::string text = saveText(original, types);

        auto scene = parse(text, types);
        REQUIRE(scene.has_value());
        Registry loaded;
        REQUIRE(aegis::serialize::instantiate(loaded, types, *scene).has_value());
        const auto loadedWeapon = loaded.find(aegis::StableId{ 0xc0ffee0000000007 });
        REQUIRE(loaded.has<aegis::ViewModel>(loadedWeapon));
        CHECK(loaded.get<aegis::ViewModel>(loadedWeapon).fov == 0.75f);
        CHECK(loaded.get<aegis::ViewModel>(loadedWeapon).depthScale == 0.125f);
        CHECK(saveText(loaded, types) == text);
    }

    TEST_CASE("round-trips a hidden entity")
    {
        TypeRegistry types;
        registerTypes(types);
        Registry original;
        const auto ghost = original.createWithId(0xc0ffee0000000009, "Ghost");
        const auto shown = original.createWithId(0xc0ffee000000000a, "Below it");
        REQUIRE(original.setParent(shown, ghost));
        original.add<aegis::Hidden>(ghost);
        const std::string text = saveText(original, types);

        auto scene = parse(text, types);
        REQUIRE(scene.has_value());
        Registry loaded;
        REQUIRE(aegis::serialize::instantiate(loaded, types, *scene).has_value());
        CHECK(loaded.has<aegis::Hidden>(loaded.find(aegis::StableId{ 0xc0ffee0000000009 })));
        CHECK_FALSE(loaded.has<aegis::Hidden>(loaded.find(aegis::StableId{ 0xc0ffee000000000a })));
        CHECK(saveText(loaded, types) == text);
    }

    TEST_CASE("keeps loading the golden scene file unchanged")
    {
        TypeRegistry types;
        registerTypes(types);
        const std::string text = golden();
        auto scene = parse(text, types);
        REQUIRE(scene.has_value());
        CHECK(aegis::serialize::writeScene(*scene).value() == text);

        Registry registry;
        REQUIRE(aegis::serialize::instantiate(registry, types, *scene).has_value());
        CHECK(saveText(registry, types) == text);

        auto camera = registry.find(aegis::StableId{ 0xc0ffee0000000001 });
        REQUIRE(camera);
        CHECK(registry.has<aegis::MainCamera>(camera));
        CHECK(registry.get<aegis::Camera>(camera).far == 1000.0f);
        auto crate = registry.find(aegis::StableId{ 0x3b0f5e2a9c1d4e77 });
        CHECK(registry.get<aegis::MeshRenderer>(crate).mesh.id().value == 0x1f6b2c0d93ae5547);
        CHECK_FALSE(registry.get<aegis::MeshRenderer>(crate).material.id().valid());
    }

    TEST_CASE("writes entities sorted by ID")
    {
        TypeRegistry types;
        registerTypes(types);
        Registry registry;
        registry.createWithId(0x30, "C");
        registry.createWithId(0x10, "A");
        registry.createWithId(0x20, "B");
        const std::string text = saveText(registry, types);
        CHECK(text.find("\"A\"") < text.find("\"B\""));
        CHECK(text.find("\"B\"") < text.find("\"C\""));
    }

    TEST_CASE("accepts any entity order, comments, trailing commas and missing fields")
    {
        TypeRegistry types;
        registerTypes(types);
        const std::string text = sceneText(R"(
    // The child comes first
    { "id": "0000000000000002", "name": "Child", "components": { "Health": { "armor": "Light", }, }, },
    { "id": "0000000000000001", "name": "Parent", "children": ["0000000000000002"] },)");
        auto scene = parse(text, types);
        REQUIRE(scene.has_value());
        Registry registry;
        REQUIRE(aegis::serialize::instantiate(registry, types, *scene).has_value());
        auto child = registry.find(aegis::StableId{ 2 });
        CHECK(registry.get<Health>(child).armor == Armor::Light);
        CHECK(registry.get<Health>(child).value == 100.0f); // Missing: the default
        CHECK(registry.get<aegis::Parent>(child).entity == registry.find(aegis::StableId{ 1 }));
    }

    TEST_CASE("prepares each component before it joins its entity")
    {
        TypeRegistry types;
        registerTypes(types);
        auto scene = parse(sceneText(entityText("0000000000000001", R"(, "components": { "Health": { "value": 5 } })"), R"("Health": 1, "Transform": 1)"), types);
        REQUIRE(scene.has_value());

        Registry registry;
        float seen = 0.0f;
        auto observe = [&seen, &registry](entt::registry&, entt::entity added) { seen = registry.get<Health>(Entity{ added }).value; };
        registry.onConstruct<Health>().connect<&decltype(observe)::operator()>(observe);
        std::vector<std::string> prepared;
        auto prepare = [&prepared](const aegis::reflect::TypeInfo& type, void* component) {
            prepared.push_back(type.name);
            if (type.type == typeid(Health))
                static_cast<Health*>(component)->value *= 2.0f;
        };
        REQUIRE(aegis::serialize::instantiate(registry, types, *scene, prepare).has_value());
        CHECK(prepared == std::vector<std::string>{ "Health" });
        CHECK(seen == 10.0f); // The observer saw the prepared value
    }

    TEST_CASE("prepares each script once its fields are read")
    {
        TypeRegistry types;
        registerTypes(types);
        auto shooter = aegis::scripting::registerScript<Shooter>(types, "Shooter");
        REQUIRE(shooter.has_value());
        REQUIRE(shooter->field("projectile", &Shooter::projectile).status().has_value());
        auto scene = parse(sceneText(entityText("0000000000000001", R"(, "scripts": [{ "Shooter": { "projectile": "00000000000000bb" } }])"),
                               R"("Shooter": 1, "Transform": 1)"),
            types);
        REQUIRE(scene.has_value());

        // Stands in for the asset library, which loads the reference the file gives as an ID
        const auto projectile = aegis::assets::AssetRef<Scene>::ready(aegis::assets::AssetId{ 0xbb }, std::make_shared<Scene>());
        std::vector<std::string> prepared;
        auto prepare = [&prepared, &projectile](const aegis::reflect::TypeInfo& type, void* object) {
            prepared.push_back(type.name);
            if (type.type != typeid(Shooter))
                return;
            auto& ref = static_cast<Shooter*>(object)->projectile;
            if (ref.id() == projectile.id())
                ref = projectile;
        };
        Registry registry;
        REQUIRE(aegis::serialize::instantiate(registry, types, *scene, prepare).has_value());

        CHECK(prepared == std::vector<std::string>{ "Shooter" });
        const auto& entries = registry.get<aegis::scripting::Scripts>(registry.find(aegis::StableId{ 1 })).entries;
        REQUIRE(entries.size() == 1);
        CHECK(static_cast<Shooter*>(entries[0].script.get())->projectile.slot() == projectile.slot());
    }

    TEST_CASE("round-trips entity references of a component and a script")
    {
        TypeRegistry types;
        registerTypes(types);
        auto sensor = aegis::world::registerComponent<Sensor>(types, "Sensor");
        REQUIRE(sensor.has_value());
        REQUIRE(sensor->field("target", &Sensor::target).field("self", &Sensor::self).field("unset", &Sensor::unset).status().has_value());
        auto opener = aegis::scripting::registerScript<Opener>(types, "Opener");
        REQUIRE(opener.has_value());
        REQUIRE(opener->field("gate", &Opener::gate).status().has_value());

        constexpr aegis::StableId gateId{ 0x1c5e09b7f3a8d264 };
        constexpr aegis::StableId zoneId{ 0x3b0f5e2a9c1d4e77 };
        Registry original;
        original.createWithId(gateId.value, "Gate");
        const auto zone = original.createWithId(zoneId.value, "Goal Zone");
        original.add<Sensor>(zone, aegis::EntityRef{ gateId }, aegis::EntityRef{ zoneId }, aegis::EntityRef{});
        auto script = aegis::scripting::attachScript(original, types, zone, "Opener");
        REQUIRE(script.has_value());
        static_cast<Opener*>(*script)->gate = aegis::EntityRef{ gateId };

        const std::string text = saveText(original, types);
        CHECK(text.contains(R"("target": "1c5e09b7f3a8d264")"));
        CHECK(text.contains(R"("self": "3b0f5e2a9c1d4e77")"));
        CHECK(text.contains(R"("unset": null)"));
        CHECK(text.contains(R"("gate": "1c5e09b7f3a8d264")"));

        auto scene = parse(text, types);
        REQUIRE(scene.has_value());
        Registry loaded;
        REQUIRE(aegis::serialize::instantiate(loaded, types, *scene).has_value());
        CHECK(saveText(loaded, types) == text);

        const auto loadedGate = loaded.find(gateId);
        const auto loadedZone = loaded.find(zoneId);
        REQUIRE(loadedGate);
        REQUIRE(loadedZone);
        const auto& loadedSensor = loaded.get<Sensor>(loadedZone);
        CHECK(loaded.find(loadedSensor.target) == loadedGate);
        CHECK(loaded.find(loadedSensor.self) == loadedZone);
        CHECK_FALSE(loadedSensor.unset);
        const auto& entries = loaded.get<aegis::scripting::Scripts>(loadedZone).entries;
        REQUIRE(entries.size() == 1);
        CHECK(loaded.find(static_cast<Opener*>(entries[0].script.get())->gate) == loadedGate);

        // The reference outlives its entity: find gives a null Entity and the field keeps the ID
        loaded.destroyKeepingChildren(loadedGate);
        CHECK(loaded.find(loadedSensor.target) == Entity{});
        CHECK(loadedSensor.target == aegis::EntityRef{ gateId });
    }

    TEST_CASE("leaves the world unchanged when the scene does not fit it")
    {
        TypeRegistry types;
        registerTypes(types);
        Registry registry;
        registry.createWithId(2, "Existing");
        auto scene = parse(sceneText(entityText("0000000000000001") + "\n" + entityText("0000000000000002")), types);
        REQUIRE(scene.has_value());
        auto result = aegis::serialize::instantiate(registry, types, *scene);
        REQUIRE_FALSE(result.has_value());
        CHECK(result.error().code == ErrorCode::DuplicateEntity);
        CHECK(registry.entityCount() == 1);
    }

    TEST_CASE("undoes the entities it made when a value does not fit")
    {
        struct Small
        {
            std::int8_t value{ 0 };
        };
        TypeRegistry types;
        registerTypes(types);
        auto small = aegis::world::registerComponent<Small>(types, "Small");
        REQUIRE(small.has_value());
        REQUIRE(small->field("value", &Small::value).status().has_value());
        auto scene = parse(sceneText(entityText("0000000000000001") + "\n" + entityText("0000000000000002", R"(, "components": { "Small": { "value": 300 } })"),
                               R"("Small": 1)"),
            types);
        REQUIRE(scene.has_value());
        Registry registry;
        auto result = aegis::serialize::instantiate(registry, types, *scene);
        REQUIRE_FALSE(result.has_value());
        CHECK(result.error().code == ErrorCode::InvalidValue);
        CHECK(result.error().line == 8); // The second entity's
        CHECK(registry.entityCount() == 0);
    }
}

TEST_SUITE("serialize::scene versions")
{
    TEST_CASE("upgrades an old component version through its migrations")
    {
        // Health version 1 saved "hp" in hundreds; version 2 renamed it "value"; version 3 scaled it
        TypeRegistry types;
        REQUIRE(aegis::world::registerComponents(types).has_value());
        auto health = aegis::world::registerComponent<Health>(types, "Health");
        REQUIRE(health.has_value());
        health->field("value", &Health::value)
            .version(3)
            .migration(1, [](Node& fields) -> std::expected<void, aegis::reflect::Error> {
                fields.rename("hp", "value");
                return {};
            })
            .migration(2, [](Node& fields) -> std::expected<void, aegis::reflect::Error> {
                if (const Node* value = fields.find("value"); value && value->number())
                    fields.set("value", Node::makeNumber(*value->number() * 100.0));
                return {};
            });
        REQUIRE(health->status().has_value());

        auto scene = parse(sceneText(entityText("0000000000000001", R"(, "components": { "Health": { "hp": 0.5 } })"), R"("Health": 1)"), types);
        REQUIRE(scene.has_value());
        Registry registry;
        REQUIRE(aegis::serialize::instantiate(registry, types, *scene).has_value());
        CHECK(registry.get<Health>(registry.find(aegis::StableId{ 1 })).value == 50.0f);

        const std::string saved = aegis::serialize::writeScene(*scene).value();
        CHECK(saved.contains(R"("Health": 3)"));
        CHECK(saved.contains(R"("value": 50)"));
    }

    TEST_CASE("rejects a component version newer than the engine")
    {
        TypeRegistry types;
        registerTypes(types);
        auto scene = parse(sceneText(entityText("0000000000000001", R"(, "components": { "Health": {} })"), R"("Health": 2)"), types);
        REQUIRE_FALSE(scene.has_value());
        CHECK(scene.error().code == ErrorCode::UnsupportedVersion);
        CHECK(scene.error().line == 7);
    }

    TEST_CASE("rejects a scene layout version newer than the engine")
    {
        TypeRegistry types;
        registerTypes(types);
        std::string text = sceneText(entityText("0000000000000001"));
        text.replace(text.find(R"("version": 1)"), 12, R"("version": 2)");
        auto scene = parse(text, types);
        REQUIRE_FALSE(scene.has_value());
        CHECK(scene.error().code == ErrorCode::UnsupportedVersion);
        CHECK(scene.error().line == 4);
    }

    TEST_CASE("reads earlier type and field names and writes the current ones")
    {
        TypeRegistry types;
        REQUIRE(aegis::world::registerComponents(types).has_value());
        auto health = aegis::world::registerComponent<Health>(types, "Health");
        REQUIRE(health.has_value());
        REQUIRE(health->field("value", &Health::value).alias("Hitpoints").fieldAlias("amount", "value").status().has_value());

        auto scene = parse(sceneText(entityText("0000000000000001", R"(, "components": { "Hitpoints": { "amount": 5 } })"), R"("Hitpoints": 1)"), types);
        REQUIRE(scene.has_value());
        const std::string saved = aegis::serialize::writeScene(*scene).value();
        CHECK(saved.contains(R"("Health": {)"));
        CHECK(saved.contains(R"("value": 5)"));
        CHECK_FALSE(saved.contains("Hitpoints"));
        CHECK_FALSE(saved.contains("amount"));
    }

    TEST_CASE("reads the former name of a field declared with AEGIS_FIELD and writes the current one")
    {
        TypeRegistry types;
        REQUIRE(aegis::world::registerComponents(types).has_value());
        REQUIRE(aegis::world::registerComponent<Shield>(types, "Shield").value().status().has_value());

        auto scene = parse(sceneText(entityText("0000000000000001", R"(, "components": { "Shield": { "amount": 5 } })"), R"("Shield": 1)"), types);
        REQUIRE(scene.has_value());
        Registry registry;
        REQUIRE(aegis::serialize::instantiate(registry, types, *scene).has_value());
        const auto entity = registry.find(aegis::StableId{ 0x0000000000000001 });
        REQUIRE(entity);
        CHECK(registry.get<Shield>(entity).strength == 5.0f);

        registry.get<Shield>(entity).hits = 3;
        auto again = aegis::serialize::saveScene(registry, types, 0x00000000000000aa);
        REQUIRE(again.has_value());
        const std::string saved = aegis::serialize::writeScene(*again).value();
        CHECK(saved.contains(R"("strength": 5)"));
        CHECK_FALSE(saved.contains("amount"));
        CHECK_FALSE(saved.contains("hits"));
    }
}

TEST_SUITE("serialize::scene errors")
{
    // Each case's error is on line 7, the first entity's line (see sceneText).
    struct Case
    {
        std::string_view name;
        std::string entities;
        ErrorCode code;
        std::uint32_t line;
        std::string types{ R"("Health": 1, "Spinner": 1, "Transform": 1)" };
    };

    TEST_CASE("fails with the line of the problem")
    {
        const auto cases = std::to_array<Case>({
            { "an unknown component type", entityText("0000000000000001", R"(, "components": { "Mana": {} })"), ErrorCode::UnknownType, 7 },
            { "an unknown script type", entityText("0000000000000001", R"(, "scripts": [{ "Jumper": {} }])"), ErrorCode::UnknownType, 7 },
            { "an unknown field", entityText("0000000000000001", R"(, "components": { "Health": { "mana": 1 } })"), ErrorCode::UnknownField, 7 },
            { "a value of the wrong kind", entityText("0000000000000001", R"(, "components": { "Health": { "value": "full" } })"), ErrorCode::InvalidValue, 7 },
            { "an enum value that is no enumerator", entityText("0000000000000001", R"(, "components": { "Health": { "armor": "Plate" } })"), ErrorCode::InvalidValue, 7 },
            { "a component missing from the types table", entityText("0000000000000001", R"(, "components": { "PointLight": {} })"), ErrorCode::InvalidData, 7 },
            { "a script listed as a component", entityText("0000000000000001", R"(, "components": { "Spinner": {} })"), ErrorCode::InvalidData, 7 },
            { "an unknown entity key", entityText("0000000000000001", R"(, "parent": "0000000000000002")"), ErrorCode::InvalidData, 7 },
            { "a bad entity ID", entityText("00000000000000XY"), ErrorCode::InvalidData, 7 },
            { "a zero entity ID", entityText("0000000000000000"), ErrorCode::InvalidData, 7 },
            { "an entity listed twice", entityText("0000000000000001") + "\n" + entityText("0000000000000001"), ErrorCode::DuplicateEntity, 8 },
            { "a missing child", entityText("0000000000000001", R"(, "children": ["0000000000000002"])"), ErrorCode::MissingEntity, 7 },
            { "a child listed twice", entityText("0000000000000001", R"(, "children": ["0000000000000002"])") + "\n" + entityText("0000000000000003", R"(, "children": ["0000000000000002"])") + "\n" + entityText("0000000000000002"), ErrorCode::DuplicateEntity, 8 },
            { "an entity that is its own child", entityText("0000000000000001", R"(, "children": ["0000000000000001"])"), ErrorCode::Cycle, 7 },
            { "a cycle of two", entityText("0000000000000001", R"(, "children": ["0000000000000002"])") + "\n" + entityText("0000000000000002", R"(, "children": ["0000000000000001"])"), ErrorCode::Cycle, 7 },
            { "an unknown type in the types table", entityText("0000000000000001"), ErrorCode::UnknownType, 5, R"("Mana": 1)" },
        });

        TypeRegistry types;
        registerTypes(types);
        for (const auto& c : cases)
        {
            CAPTURE(c.name);
            auto scene = parse(sceneText(c.entities, c.types), types);
            REQUIRE_FALSE(scene.has_value());
            CAPTURE(aegis::serialize::describe(scene.error()));
            CHECK(scene.error().code == c.code);
            CHECK(scene.error().line == c.line);
        }
    }

    TEST_CASE("says what a type is that is no component or script")
    {
        // A game's state, kept outside its worlds
        struct RunState
        {
            float seconds{ 0.0f };
        };

        TypeRegistry types;
        registerTypes(types);
        REQUIRE(aegis::scripting::registerGameState<RunState>(types, "RunState"));
        constexpr std::string_view versions{ R"("Health": 1, "RunState": 1, "Transform": 1)" };
        const auto message = [&](std::string_view keys) {
            const auto scene = parse(sceneText(entityText("0000000000000001", keys), versions), types);
            REQUIRE_FALSE(scene.has_value());
            CHECK(scene.error().code == ErrorCode::InvalidData);
            CHECK(scene.error().line == 7);
            return scene.error().message;
        };
        CHECK(message(R"(, "components": { "RunState": {} })") == "'RunState' is game state, not a component");
        CHECK(message(R"(, "scripts": [{ "RunState": {} }])") == "'RunState' is game state, not a script");
        CHECK(message(R"(, "scripts": [{ "Health": {} }])") == "'Health' is a component, not a script; list it under \"components\"");
    }

    TEST_CASE("names the line in the description")
    {
        TypeRegistry types;
        registerTypes(types);
        auto scene = parse(sceneText(entityText("0000000000000001", R"(, "components": { "Mana": {} })")), types);
        REQUIRE_FALSE(scene.has_value());
        CHECK(aegis::serialize::describe(scene.error()).starts_with("line 7: UnknownType"));
    }

    TEST_CASE("rejects a file of another type")
    {
        TypeRegistry types;
        registerTypes(types);
        auto scene = parse(R"({ "type": "Material", "id": "00000000000000aa", "version": 1 })", types);
        REQUIRE_FALSE(scene.has_value());
        CHECK(scene.error().code == ErrorCode::WrongType);
    }

    TEST_CASE("rejects a scene without its header")
    {
        TypeRegistry types;
        registerTypes(types);
        CHECK(parse(R"({ "type": "Scene", "id": "00000000000000aa", "version": 1, "entities": [] })", types).error().code == ErrorCode::InvalidData);
        CHECK(parse(R"({ "type": "Scene", "version": 1, "types": {}, "entities": [] })", types).error().code == ErrorCode::InvalidData);
        CHECK(parse(R"([])", types).error().code == ErrorCode::InvalidData);
    }
}
