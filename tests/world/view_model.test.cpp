#include <doctest/doctest.h>

import std;
import aegis.math;
import aegis.world;

namespace math = aegis::math;

namespace
{
using aegis::CameraMatrices;
using aegis::GlobalTransform;
using aegis::ViewModel;
using aegis::world::Entity;
using aegis::world::Registry;

constexpr float cameraFov{ math::radians(90.0f) };
constexpr float aspect{ 1.5f };

// The matrices of a camera that is neither at the origin nor level
auto cameraMatrices() -> CameraMatrices
{
    const math::Float3 location{ 3.0f, -2.0f, 1.5f };
    const auto rotation = math::Quat::fromEuler(math::Float3{ 0.4f, 0.0f, 0.9f });
    return {
        .aspect = aspect,
        .view = math::viewMatrix(location, math::forward(rotation), math::up(rotation)),
        .inverseView = math::inverseViewMatrix(location, math::forward(rotation), math::up(rotation)),
        .projection = math::perspective(cameraFov, aspect, 0.01f, 100.0f),
    };
}

// The point 'modelPoint' in clip space, seen by 'projection' and the camera's view
auto clip(const CameraMatrices& camera, const math::Float4x4& projection, const math::Float4x4& model, const math::Float3& modelPoint) -> math::Float4
{
    return projection * camera.view * model * math::Float4{ modelPoint, 1.0f };
}

// A main camera with cameraMatrices(), as a CameraSystem left it
auto addMainCamera(Registry& registry) -> Entity
{
    const auto camera = registry.create("Camera");
    registry.add<aegis::Camera>(camera).fov = cameraFov;
    registry.get<CameraMatrices>(camera) = cameraMatrices();
    registry.add<aegis::MainCamera>(camera);
    return camera;
}

auto placed(Registry& registry, const math::Float3& location) -> Entity
{
    const auto entity = registry.create();
    registry.get<GlobalTransform>(entity).matrix = math::transformMatrix(location, math::Quat::identity(), math::Float3{ 1.0f });
    return entity;
}
}

TEST_SUITE("world::viewModelMatrix")
{
    TEST_CASE("a point covers the screen as with the view model's field of view, at depthScale times its depth")
    {
        const auto camera = cameraMatrices();
        const ViewModel viewModel{ .fov = math::radians(50.0f), .depthScale = 0.25f };
        // Ahead of the camera, down and to the right, turned
        const auto model = camera.inverseView * math::transformMatrix(math::Float3{ 0.3f, -0.2f, -0.8f }, math::Quat::fromEuler(math::Float3{ 0.2f, 0.5f, -0.3f }), math::Float3{ 0.5f });
        const auto drawn = aegis::viewModelMatrix(model, camera, viewModel);
        const auto ownProjection = math::perspective(viewModel.fov, aspect, 0.01f, 100.0f);

        for (const auto& point : { math::Float3{ 0.0f }, math::Float3{ 0.4f, -0.3f, 0.2f }, math::Float3{ -0.4f, 0.1f, -0.5f } })
        {
            CAPTURE(point.x);
            const auto actual = clip(camera, camera.projection, drawn, point);
            const auto expected = clip(camera, ownProjection, model, point);
            CHECK(actual.x / actual.w == doctest::Approx(expected.x / expected.w).epsilon(1e-4));
            CHECK(actual.y / actual.w == doctest::Approx(expected.y / expected.w).epsilon(1e-4));
            CHECK(actual.w == doctest::Approx(0.25f * expected.w).epsilon(1e-4)); // w is the distance along the view
        }
    }

    TEST_CASE("equal fields of view and a scale of 1 give the model itself")
    {
        const auto model = math::transformMatrix(math::Float3{ 1.0f, 2.0f, 3.0f }, math::Quat::fromEuler(math::Float3{ 0.2f, 0.5f, -0.3f }), math::Float3{ 2.0f });
        const auto drawn = aegis::viewModelMatrix(model, cameraMatrices(), ViewModel{ .fov = cameraFov, .depthScale = 1.0f });
        CHECK(math::nearlyEqual(drawn, model, 1e-5f));
    }
}

TEST_SUITE("world::viewModelTransform")
{
    TEST_CASE("an entity on or below a ViewModel is drawn through it and the main camera")
    {
        Registry registry;
        addMainCamera(registry);
        const auto weapon = placed(registry, { 1.0f, 0.0f, 0.0f });
        const auto part = placed(registry, { 1.0f, 2.0f, 0.0f });
        const auto muzzle = placed(registry, { 1.0f, 2.0f, 3.0f });
        REQUIRE(registry.setParent(part, weapon));
        REQUIRE(registry.setParent(muzzle, part));
        const auto& viewModel = registry.add<ViewModel>(weapon, ViewModel{ .fov = math::radians(40.0f), .depthScale = 0.5f });

        for (const auto entity : { weapon, part, muzzle })
        {
            const auto global = registry.get<GlobalTransform>(entity).matrix;
            const auto drawn = aegis::viewModelTransform(registry, entity).matrix;
            CHECK(drawn == aegis::viewModelMatrix(global, cameraMatrices(), viewModel));
            CHECK_FALSE(math::nearlyEqual(drawn, global, 1e-2f));
            CHECK(registry.get<GlobalTransform>(entity).matrix == global);
        }

        // Another transform than the entity's own, as a skinned renderer's
        const auto elsewhere = GlobalTransform{ math::transformMatrix(math::Float3{ 4.0f }, math::Quat::identity(), math::Float3{ 1.0f }) };
        CHECK(aegis::viewModelTransform(registry, part, elsewhere).matrix == aegis::viewModelMatrix(elsewhere.matrix, cameraMatrices(), viewModel));
    }

    TEST_CASE("a field of view changed since the camera's matrices were written does not count yet")
    {
        Registry registry;
        const auto camera = addMainCamera(registry);
        const auto muzzle = placed(registry, { 1.0f, 2.0f, 3.0f });
        registry.add<ViewModel>(muzzle);
        const auto drawn = aegis::viewModelTransform(registry, muzzle).matrix;
        const auto scale = aegis::viewModelScale(registry, muzzle);

        registry.get<aegis::Camera>(camera).fov = math::radians(40.0f);
        CHECK(aegis::viewModelTransform(registry, muzzle).matrix == drawn);
        CHECK(aegis::viewModelScale(registry, muzzle) == scale);
    }

    TEST_CASE("before a new camera's matrices are written an entity under a ViewModel is drawn where it is")
    {
        Registry registry;
        const auto camera = registry.create("Camera");
        registry.add<aegis::Camera>(camera);
        registry.add<aegis::MainCamera>(camera);
        const auto muzzle = placed(registry, { 100.0f, 50.0f, 2.0f });
        registry.add<ViewModel>(muzzle);
        const auto global = registry.get<GlobalTransform>(muzzle).matrix;
        CHECK(aegis::viewModelTransform(registry, muzzle).matrix == global);
        CHECK(aegis::viewModelScale(registry, muzzle) == math::Float3{ 1.0f });

        registry.get<CameraMatrices>(camera) = cameraMatrices();
        CHECK_FALSE(aegis::viewModelTransform(registry, muzzle).matrix == global);
    }

    TEST_CASE("of two ViewModels above an entity the nearest counts")
    {
        Registry registry;
        addMainCamera(registry);
        const auto hands = placed(registry, { 1.0f, 0.0f, 0.0f });
        const auto weapon = placed(registry, { 1.0f, 2.0f, 0.0f });
        const auto muzzle = placed(registry, { 1.0f, 2.0f, 3.0f });
        REQUIRE(registry.setParent(weapon, hands));
        REQUIRE(registry.setParent(muzzle, weapon));
        registry.add<ViewModel>(hands, ViewModel{ .depthScale = 0.5f });
        registry.add<ViewModel>(weapon, ViewModel{ .depthScale = 0.1f });

        const auto global = registry.get<GlobalTransform>(muzzle).matrix;
        CHECK(aegis::viewModelTransform(registry, muzzle).matrix == aegis::viewModelMatrix(global, cameraMatrices(), ViewModel{ .depthScale = 0.1f }));
    }

    TEST_CASE("without a ViewModel above it an entity is drawn where it is")
    {
        Registry registry;
        addMainCamera(registry);
        const auto entity = placed(registry, { 1.0f, 2.0f, 3.0f });
        const auto global = registry.get<GlobalTransform>(entity).matrix;
        CHECK(aegis::viewModelTransform(registry, entity).matrix == global);

        // Nor through one on a child or on another entity
        const auto child = placed(registry, {});
        REQUIRE(registry.setParent(child, entity));
        registry.add<ViewModel>(child);
        registry.add<ViewModel>(placed(registry, {}));
        CHECK(aegis::viewModelTransform(registry, entity).matrix == global);
    }

    TEST_CASE("without a main camera that has a Camera an entity under a ViewModel is drawn where it is")
    {
        Registry registry;
        const auto camera = addMainCamera(registry);
        const auto entity = placed(registry, { 1.0f, 2.0f, 3.0f });
        registry.add<ViewModel>(entity);
        const auto global = registry.get<GlobalTransform>(entity).matrix;
        REQUIRE_FALSE(aegis::viewModelTransform(registry, entity).matrix == global);

        registry.remove<aegis::Camera>(camera);
        CHECK(aegis::viewModelTransform(registry, entity).matrix == global);
        registry.destroyKeepingChildren(camera);
        CHECK(aegis::viewModelTransform(registry, entity).matrix == global);
    }

    TEST_CASE("applies in a world that began in Play, also while the editor pauses it, and not in one that began in Edit")
    {
        using aegis::world::UpdateMode;
        for (const auto beganIn : { UpdateMode::Play, UpdateMode::Edit })
        {
            aegis::world::World world;
            auto& registry = world.registry();
            addMainCamera(registry);
            const auto entity = placed(registry, { 1.0f, 2.0f, 3.0f });
            registry.add<ViewModel>(entity);
            world.begin(beganIn);
            world.update(0.0f, UpdateMode::Edit);

            const bool changed = !(aegis::viewModelTransform(registry, entity).matrix == registry.get<GlobalTransform>(entity).matrix);
            CHECK(changed == (beganIn == UpdateMode::Play));
        }
    }
}
