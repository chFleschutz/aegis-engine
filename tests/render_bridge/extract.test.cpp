#include <doctest/doctest.h>

import std;
import aegis.assets;
import aegis.math;
import aegis.particles;
import aegis.render_bridge;
import aegis.render_passes.scene;
import aegis.world;

namespace math = aegis::math;

namespace
{
using aegis::render_passes::InstanceStore;

auto equal(const math::Float3& a, const math::Float3& b) -> bool
{
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

auto equal(const math::Float4& a, const math::Float4& b) -> bool
{
    return a.x == b.x && a.y == b.y && a.z == b.z && a.w == b.w;
}

auto equal(const math::Float4x4& a, const math::Float4x4& b) -> bool
{
    return a == b;
}

// A loaded material of its own
auto decalMaterial(std::uint64_t id) -> aegis::assets::AssetRef<aegis::assets::Material>
{
    using namespace aegis::assets;
    return AssetRef<Material>::ready(AssetId{ id }, Material::create(std::make_shared<const MaterialTemplate>()));
}
}

TEST_SUITE("render_bridge::extractFrameScene")
{
    TEST_CASE("an empty world has the main view without a camera, and no lights or environment")
    {
        aegis::world::World world;
        const InstanceStore instances;
        const auto scene = aegis::extractFrameScene(world, instances, 0.0f);
        REQUIRE(scene.views.size() == 1);
        CHECK(scene.views[0].name == "Main");
        CHECK(scene.views[0].kind == aegis::render_passes::ViewKind::Main);
        CHECK_FALSE(scene.views[0].extent.has_value());
        CHECK_FALSE(scene.views[0].camera.has_value());
        CHECK_FALSE(scene.ambientLight.has_value());
        CHECK_FALSE(scene.directionalLight.has_value());
        CHECK(scene.pointLights.empty());
        CHECK(scene.sprites.empty());
        CHECK(scene.decals.empty());
        CHECK_FALSE(scene.environment.irradiance.has_value());
        CHECK_FALSE(scene.environment.prefiltered.has_value());
        CHECK_FALSE(scene.environment.skybox.has_value());
        CHECK_FALSE(scene.fog.has_value());
    }

    TEST_CASE("copies the main camera's matrices and position")
    {
        aegis::world::World world;
        const InstanceStore instances;
        auto& registry = world.registry();
        const auto camera = registry.create("Camera");
        registry.add<aegis::Camera>(camera);
        auto& matrices = registry.get<aegis::CameraMatrices>(camera);
        matrices.view = math::Float4x4::fromRows(
            math::Float4{ 1.0f, 0.0f, 0.0f, 1.0f },
            math::Float4{ 0.0f, 1.0f, 0.0f, 2.0f },
            math::Float4{ 0.0f, 0.0f, 1.0f, 3.0f },
            math::Float4{ 0.0f, 0.0f, 0.0f, 1.0f });
        matrices.projection[0, 0] = 2.0f;
        matrices.aspect = 1.5f;
        registry.get<aegis::GlobalTransform>(camera).matrix = math::transformMatrix(math::Float3{ 5.0f, 6.0f, 7.0f }, math::Quat::identity(), math::Float3{ 1.0f });
        world.setMainCamera(camera);

        const auto scene = aegis::extractFrameScene(world, instances, 0.0f);
        const auto mainCamera = scene.camera(0);
        REQUIRE(mainCamera.has_value());
        CHECK(equal(mainCamera->view, matrices.view));
        CHECK(equal(mainCamera->projection, matrices.projection));
        CHECK(equal(mainCamera->position, math::Float3{ 5.0f, 6.0f, 7.0f }));
        CHECK(matrices.aspect == 1.5f); // Read, not written
    }

    TEST_CASE("without a PostProcess on the main camera the main view has the default settings")
    {
        aegis::world::World world;
        const InstanceStore instances;
        auto& registry = world.registry();
        const auto camera = registry.create("Camera");
        registry.add<aegis::Camera>(camera);
        registry.add<aegis::PostProcess>(registry.create("Other"), aegis::PostProcess{ .exposure = 3.0f });
        world.setMainCamera(camera);

        const auto settings = aegis::extractFrameScene(world, instances, 0.0f).views[0].postProcess;
        // The component's defaults are the view's
        const aegis::PostProcess component;
        CHECK(settings.toneMapping == aegis::render_passes::ToneMapping::Aces);
        CHECK(component.toneMapping == aegis::ToneMapping::Aces);
        CHECK(settings.exposureMode == aegis::render_passes::ExposureMode::Manual);
        CHECK(component.exposureMode == aegis::ExposureMode::Manual);
        CHECK(settings.exposure == component.exposure);
        CHECK(settings.exposureCompensation == component.exposureCompensation);
        CHECK(settings.minExposure == component.minExposure);
        CHECK(settings.maxExposure == component.maxExposure);
        CHECK(settings.adaptationSpeedUp == component.adaptationSpeedUp);
        CHECK(settings.adaptationSpeedDown == component.adaptationSpeedDown);
        CHECK(settings.gamma == component.gamma);
        CHECK(settings.bloomIntensity == component.bloomIntensity);
        CHECK(settings.bloomThreshold == component.bloomThreshold);
        CHECK(settings.bloomSoftThreshold == component.bloomSoftThreshold);
    }

    TEST_CASE("copies the main camera's post-processing settings")
    {
        aegis::world::World world;
        const InstanceStore instances;
        auto& registry = world.registry();
        const auto camera = registry.create("Camera");
        registry.add<aegis::Camera>(camera);
        registry.add<aegis::PostProcess>(camera, aegis::PostProcess{
                                                     .toneMapping = aegis::ToneMapping::Reinhard,
                                                     .exposureMode = aegis::ExposureMode::Auto,
                                                     .exposure = 2.0f,
                                                     .exposureCompensation = 1.5f,
                                                     .minExposure = -3.0f,
                                                     .maxExposure = 7.0f,
                                                     .adaptationSpeedUp = 4.0f,
                                                     .adaptationSpeedDown = 0.5f,
                                                     .gamma = 1.8f,
                                                     .bloomIntensity = 0.5f,
                                                     .bloomThreshold = 1.0f,
                                                     .bloomSoftThreshold = 0.25f,
                                                 });
        world.setMainCamera(camera);

        const auto settings = aegis::extractFrameScene(world, instances, 0.0f).views[0].postProcess;
        CHECK(settings.toneMapping == aegis::render_passes::ToneMapping::Reinhard);
        CHECK(settings.exposureMode == aegis::render_passes::ExposureMode::Auto);
        CHECK(settings.exposure == 2.0f);
        CHECK(settings.exposureCompensation == 1.5f);
        CHECK(settings.minExposure == -3.0f);
        CHECK(settings.maxExposure == 7.0f);
        CHECK(settings.adaptationSpeedUp == 4.0f);
        CHECK(settings.adaptationSpeedDown == 0.5f);
        CHECK(settings.gamma == 1.8f);
        CHECK(settings.bloomIntensity == 0.5f);
        CHECK(settings.bloomThreshold == 1.0f);
        CHECK(settings.bloomSoftThreshold == 0.25f);
    }

    TEST_CASE("resolvePostProcess gives every main view the main camera's settings and leaves a shadow view's")
    {
        using aegis::render_passes::FrameScene;
        using aegis::render_passes::ViewKind;
        aegis::world::World world;
        const InstanceStore instances;
        auto& registry = world.registry();
        const auto camera = registry.create("Camera");
        registry.add<aegis::Camera>(camera);
        registry.add<aegis::PostProcess>(camera, aegis::PostProcess{ .toneMapping = aegis::ToneMapping::Reinhard, .exposure = 2.0f, .bloomIntensity = 0.5f });
        world.setMainCamera(camera);

        FrameScene scene{
            .instances = instances,
            .views = {
                { .name = "Main" },
                { .name = "Side" },
                { .name = "Shadow", .kind = ViewKind::Shadow },
            },
        };
        aegis::resolvePostProcess(world, scene);
        for (const auto index : { 0u, 1u })
        {
            CAPTURE(index);
            const auto& settings = scene.views[index].postProcess;
            CHECK(settings.toneMapping == aegis::render_passes::ToneMapping::Reinhard);
            CHECK(settings.exposure == 2.0f);
            CHECK(settings.bloomIntensity == 0.5f);
        }
        const FrameScene::PostProcess defaults;
        const auto& shadow = scene.views[2].postProcess;
        CHECK(shadow.toneMapping == defaults.toneMapping);
        CHECK(shadow.exposure == defaults.exposure);
        CHECK(shadow.bloomIntensity == defaults.bloomIntensity);
    }

    TEST_CASE("carries the frame's delta time")
    {
        aegis::world::World world;
        const InstanceStore instances;
        CHECK(aegis::extractFrameScene(world, instances, 0.025f).deltaSeconds == 0.025f);
    }

    TEST_CASE("copies ambient and directional light with the direction normalized")
    {
        aegis::world::World world;
        const InstanceStore instances;
        auto& registry = world.registry();
        const auto ambient = registry.create("Ambient");
        registry.add<aegis::AmbientLight>(ambient, math::Float3{ 0.1f, 0.2f, 0.3f }, 0.5f);
        const auto sun = registry.create("Sun");
        registry.add<aegis::DirectionalLight>(sun, math::Float3{ 1.0f, 0.5f, 0.25f }, 2.0f);
        const auto rotation = aegis::math::Quat::fromEuler(math::radians(math::Float3{ 60.0f, 0.0f, 45.0f }));
        registry.get<aegis::GlobalTransform>(sun).matrix = math::transformMatrix(math::Float3{}, rotation, math::Float3{ 1.0f });

        const auto scene = aegis::extractFrameScene(world, instances, 0.0f);
        REQUIRE(scene.ambientLight.has_value());
        CHECK(equal(scene.ambientLight->color, math::Float3{ 0.1f, 0.2f, 0.3f }));
        CHECK(scene.ambientLight->intensity == 0.5f);
        REQUIRE(scene.directionalLight.has_value());
        CHECK(equal(scene.directionalLight->color, math::Float3{ 1.0f, 0.5f, 0.25f }));
        CHECK(scene.directionalLight->intensity == 2.0f);
        const auto expected = math::forward(rotation);
        CHECK(math::length(scene.directionalLight->direction) == doctest::Approx(1.0f));
        CHECK(scene.directionalLight->direction.x == doctest::Approx(expected.x));
        CHECK(scene.directionalLight->direction.y == doctest::Approx(expected.y));
        CHECK(scene.directionalLight->direction.z == doctest::Approx(expected.z));
    }

    TEST_CASE("copies every point light with its position and range")
    {
        aegis::world::World world;
        const InstanceStore instances;
        auto& registry = world.registry();
        const std::uint32_t count{ 1024 };
        for (std::uint32_t i = 0; i < count; ++i)
        {
            const auto light = registry.create("Light");
            registry.add<aegis::PointLight>(light, math::Float3{ 1.0f, 0.0f, 0.0f }, 3.0f, 12.0f, true, 1.5f);
            auto& transform = registry.get<aegis::GlobalTransform>(light);
            transform.matrix = math::transformMatrix(math::Float3{ static_cast<float>(i), 0.0f, 0.0f }, math::Quat::identity(), math::Float3{ 2.0f, 4.0f, 8.0f });
        }

        const auto scene = aegis::extractFrameScene(world, instances, 0.0f);
        REQUIRE(scene.pointLights.size() == count);
        CHECK(equal(scene.pointLights[0].color, math::Float3{ 1.0f, 0.0f, 0.0f }));
        CHECK(scene.pointLights[0].intensity == 3.0f);
        CHECK(scene.pointLights[0].range == 12.0f);
        CHECK(scene.pointLights[0].castsShadows);
        CHECK(scene.pointLights[0].shadowBias == 1.5f);
    }

    TEST_CASE("copies a spot light with its position, cone and the direction of its transform's forward")
    {
        aegis::world::World world;
        const InstanceStore instances;
        auto& registry = world.registry();
        const auto light = registry.create("Spot");
        registry.add<aegis::SpotLight>(light, math::Float3{ 0.0f, 1.0f, 0.0f }, 50.0f, 8.0f, 0.25f, 0.5f, true, 2.5f);
        auto& transform = registry.get<aegis::GlobalTransform>(light);
        const auto rotation = aegis::math::Quat::fromEuler(math::Float3{ 0.3f, 0.0f, 1.2f });
        transform.matrix = math::transformMatrix(math::Float3{ 1.0f, 2.0f, 3.0f }, rotation, math::Float3{ 1.0f });

        const auto scene = aegis::extractFrameScene(world, instances, 0.0f);
        REQUIRE(scene.spotLights.size() == 1);
        const auto& spot = scene.spotLights[0];
        CHECK(equal(spot.position, math::Float3{ 1.0f, 2.0f, 3.0f }));
        CHECK(equal(spot.color, math::Float3{ 0.0f, 1.0f, 0.0f }));
        CHECK(spot.intensity == 50.0f);
        CHECK(spot.range == 8.0f);
        CHECK(spot.innerConeAngle == 0.25f);
        CHECK(spot.outerConeAngle == 0.5f);
        CHECK(spot.castsShadows);
        CHECK(spot.shadowBias == 2.5f);
        const auto expected = math::forward(rotation);
        CHECK(math::length(spot.direction) == doctest::Approx(1.0f));
        CHECK(spot.direction.x == doctest::Approx(expected.x));
        CHECK(spot.direction.y == doctest::Approx(expected.y));
        CHECK(spot.direction.z == doctest::Approx(expected.z));
        CHECK(scene.pointLights.empty());
    }

    TEST_CASE("draws a billboard without a texture as a plain sprite facing the camera, sized by its scale")
    {
        aegis::world::World world;
        const InstanceStore instances;
        auto& registry = world.registry();
        const auto billboard = registry.create("Flash");
        registry.add<aegis::Billboard>(billboard, aegis::Billboard{
                                                      .color = { 1.0f, 0.5f, 0.25f, 0.75f },
                                                      .intensity = 6.0f,
                                                      .size = { 0.5f, 2.0f },
                                                      .blend = aegis::SpriteBlend::Additive,
                                                  });
        registry.get<aegis::GlobalTransform>(billboard).matrix = math::transformMatrix(math::Float3{ 1.0f, 2.0f, 3.0f }, math::Quat::identity(), math::Float3{ 2.0f, 4.0f, 8.0f });

        const auto scene = aegis::extractFrameScene(world, instances, 0.0f);
        REQUIRE(scene.sprites.size() == 1);
        const auto& sprite = scene.sprites[0];
        CHECK(equal(sprite.position, math::Float3{ 1.0f, 2.0f, 3.0f }));
        CHECK(equal(sprite.axis, math::Float3{ 0.0f }));
        CHECK(sprite.size == math::Float2{ 1.0f, 16.0f }); // The right and up axes' lengths
        CHECK(equal(sprite.color, math::Float4{ 6.0f, 3.0f, 1.5f, 0.75f }));
        CHECK(equal(sprite.uvRect, math::Float4{ 0.0f, 0.0f, 1.0f, 1.0f }));
        CHECK_FALSE(sprite.texture.has_value());
        CHECK(sprite.blend == aegis::render_passes::SpriteBlend::Additive);
    }

    TEST_CASE("runs an axis-facing billboard along its entity's forward axis, stretched by that axis' scale")
    {
        aegis::world::World world;
        const InstanceStore instances;
        auto& registry = world.registry();
        const auto beam = registry.create("Beam");
        registry.add<aegis::Billboard>(beam, aegis::Billboard{ .size = { 0.5f, 2.0f }, .facing = aegis::BillboardFacing::Axis });
        const auto rotation = math::Quat::fromEuler(math::Float3{ 0.3f, 0.0f, 1.2f });
        registry.get<aegis::GlobalTransform>(beam).matrix = math::transformMatrix(math::Float3{}, rotation, math::Float3{ 2.0f, 4.0f, 8.0f });

        const auto scene = aegis::extractFrameScene(world, instances, 0.0f);
        REQUIRE(scene.sprites.size() == 1);
        const auto& sprite = scene.sprites[0];
        CHECK(math::length(sprite.axis - math::forward(rotation)) < 1e-5f);
        CHECK(sprite.size.x == doctest::Approx(1.0f));
        CHECK(sprite.size.y == doctest::Approx(8.0f));
        CHECK(sprite.blend == aegis::render_passes::SpriteBlend::Alpha);
    }

    TEST_CASE("places and sizes a billboard under a ViewModel as it is drawn through it, however it is turned")
    {
        aegis::world::World world;
        const InstanceStore instances;
        auto& registry = world.registry();
        const auto camera = registry.create("Camera");
        registry.add<aegis::Camera>(camera).fov = math::radians(90.0f);
        auto& matrices = registry.get<aegis::CameraMatrices>(camera);
        matrices.view = math::viewMatrix(math::Float3{ 0.0f, -3.0f, 0.0f }, math::worldForward);
        matrices.inverseView = math::inverse(matrices.view);
        matrices.projection = math::perspective(math::radians(90.0f), 1.0f, 0.1f, 100.0f);
        world.setMainCamera(camera);

        const auto weapon = registry.create("Weapon");
        // tan(45 degrees) over tan(fov / 2) is 2, so half the distance keeps the width
        registry.add<aegis::ViewModel>(weapon, aegis::ViewModel{ .fov = 2.0f * std::atan(0.5f), .depthScale = 0.5f });
        const auto flash = registry.create("Flash");
        const auto tracer = registry.create("Tracer");
        REQUIRE(registry.setParent(flash, weapon));
        REQUIRE(registry.setParent(tracer, weapon));
        registry.add<aegis::Billboard>(flash, aegis::Billboard{ .size = { 0.5f, 2.0f } });
        registry.add<aegis::Billboard>(tracer, aegis::Billboard{ .size = { 0.5f, 2.0f }, .facing = aegis::BillboardFacing::Axis });
        // 2 m ahead of the camera, 0.25 m to its right
        const auto place = math::transformMatrix(math::Float3{ 0.25f, -1.0f, 0.0f }, math::Quat::identity(), math::Float3{ 1.0f });
        // Its right axis along the view: the quad faces the camera all the same
        const auto turned = place * math::transformMatrix(math::Float3{ 0.0f }, math::Quat::fromAxisAngle(math::worldUp, math::radians(90.0f)), math::Float3{ 1.0f });
        registry.get<aegis::GlobalTransform>(flash).matrix = turned;
        registry.get<aegis::GlobalTransform>(tracer).matrix = place;

        const auto scene = aegis::extractFrameScene(world, instances, 0.0f);
        REQUIRE(scene.sprites.size() == 2);
        for (const auto& sprite : scene.sprites)
        {
            const bool beam = math::length(sprite.axis) > 0.0f;
            CAPTURE(beam);
            CHECK(math::length(sprite.position - math::Float3{ 0.25f, -2.0f, 0.0f }) < 1e-5f); // 1 m ahead
            CHECK(sprite.size.x == doctest::Approx(0.5f));
            CHECK(sprite.size.y == doctest::Approx(beam ? 1.0f : 2.0f)); // The beam runs along the view
        }
        CHECK(registry.get<aegis::GlobalTransform>(flash).matrix == turned);
    }

    TEST_CASE("counts a billboard's intensity below 0 as 0")
    {
        aegis::world::World world;
        const InstanceStore instances;
        world.registry().add<aegis::Billboard>(world.registry().create("Dark"), aegis::Billboard{ .intensity = -2.0f });

        const auto scene = aegis::extractFrameScene(world, instances, 0.0f);
        REQUIRE(scene.sprites.size() == 1);
        CHECK(equal(scene.sprites[0].color, math::Float4{ 0.0f, 0.0f, 0.0f, 1.0f }));
    }

    TEST_CASE("leaves out a billboard whose texture has not loaded yet")
    {
        using aegis::assets::AssetId;
        using aegis::assets::Texture;
        using TextureRef = aegis::assets::AssetRef<Texture>;
        aegis::world::World world;
        const InstanceStore instances;
        auto& registry = world.registry();
        registry.add<aegis::Billboard>(registry.create("Unresolved"), aegis::Billboard{ .texture = TextureRef{ AssetId{ 0x5359 } } });
        registry.add<aegis::Billboard>(registry.create("Pending"), aegis::Billboard{ .texture = TextureRef{ AssetId{ 0x535a }, std::make_shared<aegis::assets::AssetSlot<Texture>>() } });

        CHECK(aegis::extractFrameScene(world, instances, 0.0f).sprites.empty());
    }

    TEST_CASE("draws a sprite per live particle, its color and size by how much of its life is over")
    {
        aegis::world::World world;
        world.addSystem<aegis::particles::ParticleSystem>();
        const InstanceStore instances;
        auto& registry = world.registry();
        const auto smoke = registry.create("Smoke");
        registry.add<aegis::particles::ParticleEmitter>(smoke, aegis::particles::ParticleEmitter{
                                                                   .rate = 0.0f,
                                                                   .burst = 3,
                                                                   .lifetime = 1.0f,
                                                                   .blend = aegis::SpriteBlend::Premultiplied,
                                                                   .startColor = { 1.0f, 0.5f, 0.0f, 1.0f },
                                                                   .endColor = { 0.0f, 0.5f, 1.0f, 0.0f },
                                                                   .intensity = 2.0f,
                                                                   .startSize = 0.5f,
                                                                   .endSize = 1.5f,
                                                                   .flipbookColumns = 4,
                                                                   .flipbookRows = 2,
                                                                   .seed = 1,
                                                               });
        world.begin();
        CHECK(aegis::extractFrameScene(world, instances, 0.0f).sprites.empty());
        world.update(0.5f);

        const auto scene = aegis::extractFrameScene(world, instances, 0.0f);
        const auto live = registry.get<aegis::particles::EmitterState>(smoke).simulation.particles();
        REQUIRE(live.size() == 3);
        REQUIRE(scene.sprites.size() == 3);
        for (std::size_t i = 0; i < 3; ++i)
        {
            CAPTURE(i);
            const auto& sprite = scene.sprites[i];
            CHECK(equal(sprite.position, live[i].position));
            CHECK(equal(sprite.axis, math::Float3{ 0.0f }));
            CHECK(sprite.size == math::Float2{ 1.0f, 1.0f });
            CHECK(equal(sprite.color, math::Float4{ 1.0f, 1.0f, 1.0f, 0.5f }));
            const auto column = static_cast<float>(live[i].frame % 4);
            const auto row = static_cast<float>(live[i].frame / 4);
            CHECK(equal(sprite.uvRect, math::Float4{ column * 0.25f, row * 0.5f, 0.25f, 0.5f }));
            CHECK_FALSE(sprite.texture.has_value());
            CHECK(sprite.blend == aegis::render_passes::SpriteBlend::Premultiplied);
        }
    }

    TEST_CASE("places the particles of an emitter with worldSpace off by its global transform, and stretches them along their velocity")
    {
        aegis::world::World world;
        world.addSystem<aegis::particles::ParticleSystem>();
        const InstanceStore instances;
        auto& registry = world.registry();
        const auto sparks = registry.create("Sparks");
        registry.add<aegis::particles::ParticleEmitter>(sparks, aegis::particles::ParticleEmitter{
                                                                    .rate = 0.0f,
                                                                    .burst = 1,
                                                                    .lifetime = 10.0f,
                                                                    .speed = 4.0f,
                                                                    .coneAngle = 0.0f,
                                                                    .startSize = 0.5f,
                                                                    .endSize = 0.5f,
                                                                    .stretch = 0.25f,
                                                                    .worldSpace = false,
                                                                    .seed = 1,
                                                                });
        world.begin();
        world.update(0.5f); // 2 m along the emitter's forward axis

        // Turns the forward axis (y) to -x; the scale doesn't count
        const auto turned = math::Quat::fromAxisAngle(math::Float3{ 0.0f, 0.0f, 1.0f }, math::radians(90.0f));
        registry.get<aegis::GlobalTransform>(sparks).matrix = math::transformMatrix(math::Float3{ 1.0f, 2.0f, 3.0f }, turned, math::Float3{ 5.0f });
        const auto scene = aegis::extractFrameScene(world, instances, 0.0f);
        REQUIRE(scene.sprites.size() == 1);
        const auto& sprite = scene.sprites[0];
        CHECK(math::length(sprite.position - math::Float3{ -1.0f, 2.0f, 3.0f }) < 1e-5f);
        CHECK(math::length(sprite.axis - math::Float3{ -1.0f, 0.0f, 0.0f }) < 1e-5f);
        CHECK(sprite.size.x == doctest::Approx(0.5f));
        CHECK(sprite.size.y == doctest::Approx(1.5f)); // Its size and 0.25 s at 4 m/s
    }

    TEST_CASE("copies a decal with its box, material and settings")
    {
        aegis::world::World world;
        const InstanceStore instances;
        auto& registry = world.registry();
        const auto decal = registry.create("Decal");
        const auto placed = math::transformMatrix({ 1.0f, 2.0f, 3.0f }, math::Quat::fromAxisAngle({ 0.0f, 0.0f, 1.0f }, 0.5f), { 2.0f, -0.5f, 1.0f });
        registry.get<aegis::GlobalTransform>(decal).matrix = placed;
        const auto material = decalMaterial(1);
        registry.add<aegis::Decal>(decal, aegis::Decal{ .material = material, .opacity = 0.5f, .angleFade = 0.25f, .order = 7 });

        const auto scene = aegis::extractFrameScene(world, instances, 0.0f);
        REQUIRE(scene.decals.size() == 1);
        CHECK(scene.decals[0].model == placed);
        const auto unit = scene.decals[0].inverseModel * placed;
        for (int row = 0; row < 4; ++row)
        {
            for (int column = 0; column < 4; ++column)
                CHECK(unit[row, column] == doctest::Approx(row == column ? 1.0f : 0.0f).epsilon(1e-5));
        }
        CHECK(scene.decals[0].material.get() == material.get());
        CHECK(scene.decals[0].opacity == 0.5f);
        CHECK(scene.decals[0].angleFade == 0.25f);
        CHECK(scene.decals[0].order == 7);
    }

    TEST_CASE("sorts decals by their order, equal orders by entity")
    {
        aegis::world::World world;
        const InstanceStore instances;
        auto& registry = world.registry();
        const std::array orders{ 2, 0, -1, 0, 2 };
        std::vector<aegis::assets::AssetRef<aegis::assets::Material>> materials;
        std::vector<aegis::world::Entity> entities;
        for (std::size_t i = 0; i < orders.size(); ++i)
        {
            materials.push_back(decalMaterial(i + 1));
            entities.push_back(registry.create("Decal"));
        }
        // Added against the entities' order, which the component's storage keeps
        for (std::size_t i = orders.size(); i-- > 0;)
            registry.add<aegis::Decal>(entities[i], aegis::Decal{ .material = materials[i], .order = orders[i] });

        const auto scene = aegis::extractFrameScene(world, instances, 0.0f);
        const std::array expected{ 2, 1, 3, 0, 4 };
        REQUIRE(scene.decals.size() == expected.size());
        for (std::size_t i = 0; i < expected.size(); ++i)
        {
            CAPTURE(i);
            CHECK(scene.decals[i].material.get() == materials[static_cast<std::size_t>(expected[i])].get());
        }
    }

    TEST_CASE("leaves out a decal without a loaded material or without a volume")
    {
        using aegis::assets::AssetId;
        using MaterialRef = aegis::assets::AssetRef<aegis::assets::Material>;
        aegis::world::World world;
        const InstanceStore instances;
        auto& registry = world.registry();
        registry.add<aegis::Decal>(registry.create("None"));
        registry.add<aegis::Decal>(registry.create("Unresolved"), aegis::Decal{ .material = MaterialRef{ AssetId{ 0x5361 } } });
        registry.add<aegis::Decal>(registry.create("Pending"), aegis::Decal{ .material = MaterialRef{ AssetId{ 0x5362 }, std::make_shared<aegis::assets::AssetSlot<aegis::assets::Material>>() } });
        const auto flat = registry.create("Flat");
        registry.get<aegis::GlobalTransform>(flat).matrix = math::transformMatrix(math::Float3{ 0.0f }, math::Quat::identity(), { 1.0f, 0.0f, 1.0f });
        registry.add<aegis::Decal>(flat, aegis::Decal{ .material = decalMaterial(1) });
        CHECK(aegis::extractFrameScene(world, instances, 0.0f).decals.empty());
    }

    TEST_CASE("leaves out the lights, sprites and decals below a hidden entity in a world that began in Play")
    {
        enum class Kind : std::uint8_t
        {
            Static,
            Dynamic,
            ViewModel,
        };
        using aegis::world::UpdateMode;
        for (const auto kind : { Kind::Static, Kind::Dynamic, Kind::ViewModel })
        {
            for (const auto beganIn : { UpdateMode::Play, UpdateMode::Edit })
            {
                CAPTURE(static_cast<int>(kind));
                CAPTURE(static_cast<int>(beganIn));
                aegis::world::World world;
                world.addSystem<aegis::particles::ParticleSystem>();
                const InstanceStore instances;
                auto& registry = world.registry();
                const auto top = registry.create("Top");
                const auto add = [&]<typename T>(std::string_view name, T component) {
                    const auto entity = registry.create(std::string{ name });
                    REQUIRE(registry.setParent(entity, top));
                    registry.add<T>(entity, std::move(component));
                    if (kind == Kind::Dynamic)
                        registry.add<aegis::DynamicTag>(entity);
                    return entity;
                };
                if (kind == Kind::ViewModel)
                    registry.add<aegis::ViewModel>(top);
                add("Point", aegis::PointLight{});
                add("Spot", aegis::SpotLight{});
                add("Flash", aegis::Billboard{});
                add("Hole", aegis::Decal{ .material = decalMaterial(1) });
                const auto smoke = add("Smoke", aegis::particles::ParticleEmitter{ .rate = 0.0f, .burst = 3, .lifetime = 10.0f, .seed = 1 });
                // What belongs to the whole picture
                add("Sun", aegis::DirectionalLight{});
                add("Ambient", aegis::AmbientLight{});
                add("Fog", aegis::HeightFog{});
                registry.add<aegis::Billboard>(registry.create("Elsewhere"));

                world.begin(beganIn);
                world.update(0.5f, beganIn);
                const auto live = [&] { return registry.get<aegis::particles::EmitterState>(smoke).simulation.particles().size(); };
                const auto shows = [&](bool shown) {
                    const auto scene = aegis::extractFrameScene(world, instances, 0.0f);
                    const std::size_t each = shown ? 1 : 0;
                    CHECK(scene.pointLights.size() == each);
                    CHECK(scene.spotLights.size() == each);
                    CHECK(scene.decals.size() == each);
                    CHECK(scene.sprites.size() == 1 + (shown ? 1 + live() : 0));
                    CHECK(scene.directionalLight.has_value());
                    CHECK(scene.ambientLight.has_value());
                    CHECK(scene.fog.has_value());
                };
                REQUIRE(live() == 3);
                shows(true);

                aegis::Entity{ registry, top }.setHidden(true);
                shows(beganIn == UpdateMode::Edit);
                world.update(0.5f, beganIn);
                CHECK(live() == 3); // Simulated all the same
                shows(beganIn == UpdateMode::Edit);
                aegis::Entity{ registry, top }.setHidden(false);
                shows(true);
            }
        }
    }

    TEST_CASE("takes the first height fog with its height from its entity's Z")
    {
        aegis::world::World world;
        const InstanceStore instances;
        auto& registry = world.registry();
        const auto fog = registry.create("Fog");
        registry.add<aegis::HeightFog>(fog, aegis::HeightFog{
                                                .color = { 0.1f, 0.2f, 0.3f },
                                                .density = 0.05f,
                                                .heightFalloff = 0.5f,
                                                .startDistance = 10.0f,
                                                .maxOpacity = 0.75f,
                                                .sunColor = { 1.0f, 0.5f, 0.25f },
                                                .sunIntensity = 3.0f,
                                                .sunExponent = 16.0f,
                                            });
        registry.get<aegis::GlobalTransform>(fog).matrix = math::transformMatrix(math::Float3{ 4.0f, 5.0f, -6.0f }, math::Quat::identity(), math::Float3{ 1.0f });

        const auto scene = aegis::extractFrameScene(world, instances, 0.0f);
        REQUIRE(scene.fog.has_value());
        CHECK(equal(scene.fog->color, math::Float3{ 0.1f, 0.2f, 0.3f }));
        CHECK(scene.fog->density == 0.05f);
        CHECK(scene.fog->height == -6.0f);
        CHECK(scene.fog->heightFalloff == 0.5f);
        CHECK(scene.fog->startDistance == 10.0f);
        CHECK(scene.fog->maxOpacity == 0.75f);
        CHECK(equal(scene.fog->sunColor, math::Float3{ 1.0f, 0.5f, 0.25f }));
        CHECK(scene.fog->sunIntensity == 3.0f);
        CHECK(scene.fog->sunExponent == 16.0f);
    }

    TEST_CASE("of two height fogs only the registry's first is used")
    {
        aegis::world::World world;
        const InstanceStore instances;
        auto& registry = world.registry();
        registry.add<aegis::HeightFog>(registry.create("Fog"), aegis::HeightFog{ .density = 0.25f });
        registry.add<aegis::HeightFog>(registry.create("Second fog"), aegis::HeightFog{ .density = 0.5f });
        const auto first = registry.first<aegis::HeightFog, aegis::GlobalTransform>();

        const auto scene = aegis::extractFrameScene(world, instances, 0.0f);
        REQUIRE(scene.fog.has_value());
        CHECK(scene.fog->density == registry.get<aegis::HeightFog>(first).density);
    }

    TEST_CASE("a sky without an environment leaves the environment empty")
    {
        aegis::world::World world;
        const InstanceStore instances;
        auto& registry = world.registry();
        registry.add<aegis::Sky>(registry.create("Sky"));

        const auto scene = aegis::extractFrameScene(world, instances, 0.0f);
        CHECK_FALSE(scene.environment.irradiance.has_value());
        CHECK_FALSE(scene.environment.prefiltered.has_value());
        CHECK_FALSE(scene.environment.skybox.has_value());
    }
}

TEST_SUITE("render_bridge::skyEnvironment")
{
    using aegis::assets::AssetId;
    using aegis::assets::AssetRef;
    using aegis::assets::AssetSlot;
    using aegis::assets::Environment;

    constexpr AssetId environmentId{ 0x5359 };

    TEST_CASE("a sky that names no environment is drawn with the fallback")
    {
        const Environment fallback;
        const aegis::Sky sky;
        CHECK(aegis::skyEnvironment(sky, &fallback) == &fallback);
        CHECK(aegis::skyEnvironment(sky, nullptr) == nullptr);
    }

    TEST_CASE("a sky whose environment is pending is drawn with the fallback")
    {
        const Environment fallback;
        const aegis::Sky sky{ .environment = AssetRef<Environment>{ environmentId, std::make_shared<AssetSlot<Environment>>() } };
        CHECK(aegis::skyEnvironment(sky, &fallback) == &fallback);
        CHECK(aegis::skyEnvironment(sky, nullptr) == nullptr);
    }

    TEST_CASE("a sky whose environment is ready is drawn with it")
    {
        const Environment fallback;
        const auto environment = std::make_shared<Environment>();
        const aegis::Sky sky{ .environment = AssetRef<Environment>::ready(environmentId, environment) };
        CHECK(aegis::skyEnvironment(sky, &fallback) == environment.get());
    }

    TEST_CASE("a sky that names an environment without a slot draws none")
    {
        const Environment fallback;
        const aegis::Sky sky{ .environment = AssetRef<Environment>{ environmentId } };
        CHECK(aegis::skyEnvironment(sky, &fallback) == nullptr);
    }
}

TEST_SUITE("render_bridge::extractFrameScene")
{
    TEST_CASE("the frame scene names the store it was given")
    {
        aegis::world::World world;
        const InstanceStore instances;
        const auto scene = aegis::extractFrameScene(world, instances, 0.0f);
        CHECK(&scene.instances == &instances);
    }
}
