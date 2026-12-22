#include <doctest/doctest.h>

import std;
import aegis.math;
import aegis.world;

namespace math = aegis::math;

namespace
{
using aegis::CameraMatrices;
using aegis::world::Entity;
using aegis::world::Registry;

auto pitched(float degrees) -> math::Quat
{
    return math::Quat::fromAxisAngle(math::world::right<float>, math::radians(degrees));
}

// The camera's matrices after its global transform and then the CameraSystem's were computed.
auto matricesOf(Registry& registry, Entity camera) -> CameraMatrices
{
    aegis::world::TransformSystem{}.onBegin(registry);
    aegis::world::CameraSystem{}.onUpdate(registry, 0.0f);
    return registry.get<CameraMatrices>(camera);
}

auto near(const math::Float3& a, const math::Float3& b) -> bool
{
    return math::length(a - b) <= 1e-4f; // False for NaN
}

auto axis(const math::Float4x4& matrix, std::size_t column) -> math::Float3
{
    return math::Float3{ matrix.column(column) };
}
}

TEST_SUITE("world::CameraSystem")
{
    TEST_CASE("a camera that looks straight up or down keeps its own right and up")
    {
        for (const float degrees : { -90.0f, 90.0f })
        {
            CAPTURE(degrees);
            Registry registry;
            const auto camera = registry.create("Camera", { 1.0f, 2.0f, 3.0f }, pitched(degrees));
            registry.add<aegis::Camera>(camera);

            const auto matrices = matricesOf(registry, camera);
            const float side = degrees < 0.0f ? 1.0f : -1.0f;
            CHECK(near(axis(matrices.inverseView, 0), math::world::right<float>));
            CHECK(near(axis(matrices.inverseView, 1), side * math::world::forward<float>));
            CHECK(near(axis(matrices.inverseView, 2), side * math::world::up<float>)); // Against the view
            CHECK(near(axis(matrices.inverseView, 3), { 1.0f, 2.0f, 3.0f }));
            CHECK(math::nearlyEqual(matrices.view * matrices.inverseView, math::Float4x4::identity(), 1e-5f));
        }
    }

    TEST_CASE("a camera rolled around its view shows the roll")
    {
        Registry registry;
        const auto camera = registry.create("Camera", {}, math::Quat::fromAxisAngle(math::world::forward<float>, math::radians(90.0f)));
        registry.add<aegis::Camera>(camera);

        const auto matrices = matricesOf(registry, camera);
        CHECK(near(axis(matrices.inverseView, 0), -math::world::up<float>));
        CHECK(near(axis(matrices.inverseView, 1), math::world::right<float>));
        CHECK(near(axis(matrices.inverseView, 2), -math::world::forward<float>));
    }

    TEST_CASE("a camera sheared by its parent's scale keeps perpendicular axes and its view direction")
    {
        Registry registry;
        const auto parent = registry.create("Parent", {}, math::Quat::identity(), { 1.0f, 3.0f, 1.0f });
        const auto camera = registry.create("Camera", {}, pitched(-40.0f));
        registry.add<aegis::Camera>(camera);
        REQUIRE(registry.setParent(camera, parent).has_value());

        const auto matrices = matricesOf(registry, camera);
        const auto& global = registry.get<aegis::GlobalTransform>(camera);
        REQUIRE(std::abs(math::dot(global.forward(), global.up())) > 0.1f);
        CHECK(near(-axis(matrices.inverseView, 2), global.forward()));
        CHECK(std::abs(math::dot(axis(matrices.inverseView, 0), axis(matrices.inverseView, 1))) < 1e-5f);
        CHECK(std::abs(math::dot(axis(matrices.inverseView, 1), axis(matrices.inverseView, 2))) < 1e-5f);
        CHECK(math::nearlyEqual(matrices.view * matrices.inverseView, math::Float4x4::identity(), 1e-5f));
    }
}
