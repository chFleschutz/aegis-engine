#include <doctest/doctest.h>

import std;
import aegis.math;
import aegis.reflect;
import aegis.render_bridge;
import aegis.render_passes.scene;
import aegis.world;

namespace math = aegis::math;

namespace
{
using aegis::render_passes::FrameScene;
using aegis::render_passes::InstanceStore;
using aegis::world::Entity;

// A world whose main camera has 'base' as its PostProcess (none: no PostProcess)
struct VolumeWorld
{
    aegis::world::World world;
    InstanceStore instances;

    explicit VolumeWorld(std::optional<aegis::PostProcess> base = std::nullopt)
    {
        auto& registry = world.registry();
        const auto camera = registry.create("Camera");
        registry.add<aegis::Camera>(camera);
        if (base)
            registry.add<aegis::PostProcess>(camera, *base);
        world.setMainCamera(camera);
    }

    // A volume with 'settings' (none: no PostProcess), its GlobalTransform made of 'location', 'rotation' and 'scale'
    auto addVolume(aegis::PostProcessVolume volume, std::optional<aegis::PostProcess> settings,
        math::Float3 location = math::Float3{ 0.0f }, math::Quat rotation = math::Quat::identity(),
        math::Float3 scale = math::Float3{ 1.0f }, std::optional<std::uint64_t> id = std::nullopt) -> Entity
    {
        auto& registry = world.registry();
        const auto entity = id ? registry.createWithId(*id, "Volume") : registry.create("Volume");
        registry.add<aegis::PostProcessVolume>(entity, volume);
        if (settings)
            registry.add<aegis::PostProcess>(entity, *settings);
        registry.get<aegis::GlobalTransform>(entity).matrix = math::transformMatrix(location, rotation, scale);
        return entity;
    }

    // The settings of one main view with its camera at each of 'positions'
    auto resolve(std::initializer_list<math::Float3> positions) -> std::vector<FrameScene::PostProcess>
    {
        FrameScene scene{ .instances = instances };
        for (const auto position : positions)
            scene.views.push_back({ .name = "View", .camera = FrameScene::Camera{ .position = position } });
        aegis::resolvePostProcess(world, scene);
        std::vector<FrameScene::PostProcess> settings;
        for (const auto& view : scene.views)
            settings.push_back(view.postProcess);
        return settings;
    }

    auto resolveAt(math::Float3 position) -> FrameScene::PostProcess { return resolve({ position })[0]; }
};

const aegis::PostProcess baseSettings{ .exposure = 1.0f, .bloomIntensity = 0.2f };
const aegis::PostProcess volumeSettings{ .toneMapping = aegis::ToneMapping::Reinhard, .exposure = 3.0f, .bloomIntensity = 1.0f };

// A different value than 'value' for a field of kind 'field'
auto otherValue(const aegis::reflect::FieldInfo& field, const aegis::reflect::Value& value) -> aegis::reflect::Value
{
    switch (field.kind)
    {
    case aegis::reflect::FieldKind::Float: return std::get<float>(value) + 1.5f;
    case aegis::reflect::FieldKind::Vec3: return std::get<math::Float3>(value) + math::Float3{ 1.5f, 2.5f, 3.5f };
    case aegis::reflect::FieldKind::Vec4: return std::get<math::Float4>(value) + math::Float4{ 1.5f, 2.5f, 3.5f, 4.5f };
    case aegis::reflect::FieldKind::Enum:
        for (const auto& entry : field.enumEntries)
        {
            if (entry.value != std::get<std::int64_t>(value))
                return entry.value;
        }
        break;
    default: break;
    }
    FAIL("PostProcess has a field of a kind the test cannot change: ", field.name);
    return value;
}
}

TEST_SUITE("render_bridge::resolvePostProcess")
{
    TEST_CASE("a camera inside a box volume gets the volume's settings")
    {
        VolumeWorld scene{ baseSettings };
        scene.addVolume({}, volumeSettings, math::Float3{ 0.0f }, math::Quat::identity(), math::Float3{ 4.0f });
        const auto settings = scene.resolveAt(math::Float3{ 1.0f, 1.5f, -1.9f });
        CHECK(settings.toneMapping == aegis::render_passes::ToneMapping::Reinhard);
        CHECK(settings.exposure == 3.0f);
        CHECK(settings.bloomIntensity == 1.0f);
    }

    TEST_CASE("half the blend distance outside a box is halfway between the base and the volume")
    {
        VolumeWorld scene{ baseSettings };
        scene.addVolume({ .blendDistance = 2.0f }, volumeSettings, math::Float3{ 0.0f }, math::Quat::identity(), math::Float3{ 2.0f });
        const auto settings = scene.resolveAt(math::Float3{ 2.0f, 0.0f, 0.0f });
        CHECK(settings.exposure == doctest::Approx(2.0f));
        CHECK(settings.bloomIntensity == doctest::Approx(0.6f));
        CHECK(settings.toneMapping == aegis::render_passes::ToneMapping::Reinhard); // The enums switch at half weight
    }

    TEST_CASE("past the blend distance outside a box is the base")
    {
        VolumeWorld scene{ baseSettings };
        scene.addVolume({ .blendDistance = 2.0f }, volumeSettings, math::Float3{ 0.0f }, math::Quat::identity(), math::Float3{ 2.0f });
        const auto settings = scene.resolveAt(math::Float3{ 3.5f, 0.0f, 0.0f });
        CHECK(settings.toneMapping == aegis::render_passes::ToneMapping::Aces);
        CHECK(settings.exposure == 1.0f);
        CHECK(settings.bloomIntensity == 0.2f);
    }

    TEST_CASE("a box without a blend distance blends in only inside it")
    {
        VolumeWorld scene{ baseSettings };
        scene.addVolume({ .blendDistance = 0.0f }, volumeSettings);
        const auto settings = scene.resolve({ math::Float3{ 0.5f, 0.0f, 0.0f }, math::Float3{ 0.51f, 0.0f, 0.0f } });
        CHECK(settings[0].exposure == 3.0f);
        CHECK(settings[1].exposure == 1.0f);
    }

    TEST_CASE("the distance to a rotated box scaled unevenly is in meters")
    {
        VolumeWorld scene{ baseSettings };
        // Turned a quarter about up: its local y (6 m long) lies along the world's x, so its face is 3 m from the
        // center there; the camera, 4 m along x, is 1 m out, half the blend distance
        scene.addVolume({ .blendDistance = 2.0f }, volumeSettings, math::Float3{ 10.0f, 0.0f, 0.0f },
            math::Quat::fromAxisAngle(math::world::up<float>, math::radians(90.0f)), math::Float3{ 2.0f, 6.0f, 4.0f });
        const auto settings = scene.resolve({ math::Float3{ 14.0f, 0.0f, 0.0f }, math::Float3{ 10.0f, 1.5f, 0.0f } });
        CHECK(settings[0].exposure == doctest::Approx(2.0f));
        // 1.5 m along y meets its local x (2 m long): 0.5 m out, a quarter of the blend distance
        CHECK(settings[1].exposure == doctest::Approx(2.5f));
    }

    TEST_CASE("a negative scale counts by its absolute value")
    {
        VolumeWorld scene{ baseSettings };
        scene.addVolume({ .blendDistance = 2.0f }, volumeSettings, math::Float3{ 0.0f }, math::Quat::identity(), math::Float3{ -2.0f, 2.0f, -2.0f });
        CHECK(scene.resolveAt(math::Float3{ 0.9f, 0.0f, 0.0f }).exposure == 3.0f);
        CHECK(scene.resolveAt(math::Float3{ 2.0f, 0.0f, 0.0f }).exposure == doctest::Approx(2.0f));
    }

    TEST_CASE("an unbounded volume covers everywhere, whatever its transform")
    {
        VolumeWorld scene{ baseSettings };
        scene.addVolume({ .unbounded = true, .blendDistance = 0.0f }, volumeSettings, math::Float3{ 100.0f }, math::Quat::identity(), math::Float3{ 0.0f });
        CHECK(scene.resolveAt(math::Float3{ -50.0f, 20.0f, 3.0f }).exposure == 3.0f);
    }

    TEST_CASE("overlapping volumes blend in by priority, equal priorities by StableId")
    {
        VolumeWorld scene{ baseSettings };
        // Created highest priority first, so the order is not the registry's
        scene.addVolume({ .unbounded = true, .priority = 2.0f }, aegis::PostProcess{ .exposure = 5.0f });
        scene.addVolume({ .unbounded = true, .priority = 1.0f }, aegis::PostProcess{ .exposure = 4.0f });
        CHECK(scene.resolveAt(math::Float3{ 0.0f }).exposure == 5.0f);

        VolumeWorld tied{ baseSettings };
        tied.addVolume({ .unbounded = true, .priority = 1.0f }, aegis::PostProcess{ .exposure = 7.0f }, math::Float3{ 0.0f }, math::Quat::identity(), math::Float3{ 1.0f }, 0x20);
        tied.addVolume({ .unbounded = true, .priority = 1.0f }, aegis::PostProcess{ .exposure = 6.0f }, math::Float3{ 0.0f }, math::Quat::identity(), math::Float3{ 1.0f }, 0x10);
        CHECK(tied.resolveAt(math::Float3{ 0.0f }).exposure == 7.0f);
    }

    TEST_CASE("a lower priority volume shows through a higher one's partial weight")
    {
        VolumeWorld scene{ baseSettings };
        scene.addVolume({ .unbounded = true }, aegis::PostProcess{ .exposure = 5.0f });
        scene.addVolume({ .priority = 1.0f, .blendDistance = 2.0f }, aegis::PostProcess{ .exposure = 3.0f }, math::Float3{ 0.0f }, math::Quat::identity(), math::Float3{ 2.0f });
        CHECK(scene.resolveAt(math::Float3{ 2.0f, 0.0f, 0.0f }).exposure == doctest::Approx(4.0f));
    }

    TEST_CASE("main views at different cameras each get their own settings")
    {
        VolumeWorld scene{ baseSettings };
        scene.addVolume({}, volumeSettings, math::Float3{ 0.0f }, math::Quat::identity(), math::Float3{ 2.0f });
        FrameScene frame{
            .instances = scene.instances,
            .views = {
                { .name = "Inside", .camera = FrameScene::Camera{ .position = math::Float3{ 0.0f } } },
                { .name = "Outside", .camera = FrameScene::Camera{ .position = math::Float3{ 5.0f, 0.0f, 0.0f } } },
                { .name = "No camera" },
                { .name = "Shadow", .camera = FrameScene::Camera{}, .kind = aegis::render_passes::ViewKind::Shadow },
            },
        };
        aegis::resolvePostProcess(scene.world, frame);
        CHECK(frame.views[0].postProcess.exposure == 3.0f);
        CHECK(frame.views[1].postProcess.exposure == 1.0f);
        CHECK(frame.views[1].postProcess.bloomIntensity == 0.2f);
        CHECK(frame.views[2].postProcess.bloomIntensity == 0.2f); // The base alone
        CHECK(frame.views[3].postProcess.bloomIntensity == FrameScene::PostProcess{}.bloomIntensity);
    }

    TEST_CASE("the main camera with a PostProcessVolume is a volume over the defaults")
    {
        VolumeWorld scene{ volumeSettings };
        const auto camera = scene.world.mainCamera();
        scene.world.registry().add<aegis::PostProcessVolume>(camera, aegis::PostProcessVolume{ .blendDistance = 0.0f });
        const auto settings = scene.resolve({ math::Float3{ 0.0f }, math::Float3{ 5.0f, 0.0f, 0.0f } });
        CHECK(settings[0].exposure == 3.0f);
        CHECK(settings[0].toneMapping == aegis::render_passes::ToneMapping::Reinhard);
        CHECK(settings[1].exposure == aegis::PostProcess{}.exposure);
        CHECK(settings[1].bloomIntensity == aegis::PostProcess{}.bloomIntensity);
        CHECK(settings[1].toneMapping == aegis::render_passes::ToneMapping::Aces);
    }

    TEST_CASE("a volume without a PostProcess blends towards the defaults")
    {
        VolumeWorld scene{ volumeSettings };
        scene.addVolume({ .unbounded = true }, std::nullopt);
        const auto settings = scene.resolveAt(math::Float3{ 0.0f });
        CHECK(settings.exposure == aegis::PostProcess{}.exposure);
        CHECK(settings.bloomIntensity == aegis::PostProcess{}.bloomIntensity);
        CHECK(settings.toneMapping == aegis::render_passes::ToneMapping::Aces);
    }
}

TEST_SUITE("render_bridge::blendPostProcess")
{
    TEST_CASE("at 1 every registered field of PostProcess is the target's")
    {
        aegis::reflect::TypeRegistry types;
        REQUIRE(aegis::world::registerComponents(types));
        const auto* info = types.find<aegis::PostProcess>();
        REQUIRE(info != nullptr);
        REQUIRE_FALSE(info->fields.empty());

        const aegis::PostProcess from;
        aegis::PostProcess to;
        for (const auto& field : info->fields)
        {
            const auto value = info->get(&to, field.name);
            REQUIRE(value.has_value());
            REQUIRE(info->set(&to, field.name, otherValue(field, *value)));
        }

        const auto blended = aegis::blendPostProcess(from, to, 1.0f);
        for (const auto& field : info->fields)
        {
            CAPTURE(field.name);
            const auto blendedValue = info->get(&blended, field.name);
            REQUIRE(blendedValue.has_value());
            CHECK(*blendedValue == *info->get(&to, field.name));
            CHECK(*blendedValue != *info->get(&from, field.name));
        }
    }

    TEST_CASE("the enums switch at half weight and the floats lerp")
    {
        const aegis::PostProcess from{ .exposure = 1.0f };
        const aegis::PostProcess to{ .toneMapping = aegis::ToneMapping::Reinhard, .exposureMode = aegis::ExposureMode::Auto, .exposure = 3.0f };
        const auto below = aegis::blendPostProcess(from, to, 0.49f);
        CHECK(below.toneMapping == aegis::ToneMapping::Aces);
        CHECK(below.exposureMode == aegis::ExposureMode::Manual);
        const auto half = aegis::blendPostProcess(from, to, 0.5f);
        CHECK(half.toneMapping == aegis::ToneMapping::Reinhard);
        CHECK(half.exposureMode == aegis::ExposureMode::Auto);
        CHECK(half.exposure == 2.0f);
        CHECK(aegis::blendPostProcess(from, to, 0.0f).exposure == 1.0f);
    }
}
