#include <doctest/doctest.h>

import std;
import aegis.editor.core;
import aegis.math;
import aegis.world;

namespace math = aegis::math;

namespace
{
using aegis::StableId;
using aegis::editor::PickIcon;
using aegis::editor::PickTarget;
using aegis::editor::Ray;
using aegis::editor::Sphere;

constexpr StableId a{ 1 };
constexpr StableId b{ 2 };

// From the origin along +Y
constexpr Ray alongY{ .origin = { 0.0f, 0.0f, 0.0f }, .direction = { 0.0f, 1.0f, 0.0f } };
}

TEST_SUITE("editor::intersect")
{
    TEST_CASE("returns the distance to the sphere's near side")
    {
        const auto distance = intersect(alongY, Sphere{ .center = { 0.0f, 5.0f, 0.0f }, .radius = 1.0f });
        REQUIRE(distance);
        CHECK(*distance == doctest::Approx(4.0f));
    }

    TEST_CASE("misses a sphere beside the ray")
    {
        CHECK_FALSE(intersect(alongY, Sphere{ .center = { 2.0f, 5.0f, 0.0f }, .radius = 1.0f }));
    }

    TEST_CASE("misses a sphere behind the origin")
    {
        CHECK_FALSE(intersect(alongY, Sphere{ .center = { 0.0f, -5.0f, 0.0f }, .radius = 1.0f }));
    }

    TEST_CASE("returns where the ray leaves a sphere it starts inside")
    {
        const auto distance = intersect(alongY, Sphere{ .center = { 0.0f, 0.5f, 0.0f }, .radius = 1.0f });
        REQUIRE(distance);
        CHECK(*distance == doctest::Approx(1.5f));
    }

    TEST_CASE("hits a sphere the ray only grazes")
    {
        CHECK(intersect(alongY, Sphere{ .center = { 1.0f, 5.0f, 0.0f }, .radius = 1.0f }));
    }
}

TEST_SUITE("editor::pickNearest")
{
    TEST_CASE("picks the sphere the ray enters first")
    {
        const std::array targets{
            PickTarget{ .id = a, .bounds = { .center = { 0.0f, 10.0f, 0.0f }, .radius = 1.0f } },
            PickTarget{ .id = b, .bounds = { .center = { 0.0f, 5.0f, 0.0f }, .radius = 1.0f } },
        };
        CHECK(pickNearest(alongY, targets) == b);
    }

    TEST_CASE("a large sphere behind a small one can be nearer")
    {
        const std::array targets{
            PickTarget{ .id = a, .bounds = { .center = { 0.0f, 5.0f, 0.0f }, .radius = 0.5f } },
            PickTarget{ .id = b, .bounds = { .center = { 0.0f, 8.0f, 0.0f }, .radius = 4.0f } },
        };
        CHECK(pickNearest(alongY, targets) == b);
    }

    TEST_CASE("picks a small sphere in front of the camera inside a large one")
    {
        const std::array targets{
            PickTarget{ .id = a, .bounds = { .center = { 0.0f, 0.0f, 0.0f }, .radius = 20.0f } },
            PickTarget{ .id = b, .bounds = { .center = { 0.0f, 5.0f, 0.0f }, .radius = 1.0f } },
        };
        CHECK(pickNearest(alongY, targets) == b);
    }

    TEST_CASE("picks the smaller sphere at an equal distance")
    {
        // Both near sides at 4
        const PickTarget large{ .id = a, .bounds = { .center = { 0.0f, 6.0f, 0.0f }, .radius = 2.0f } };
        const PickTarget small{ .id = b, .bounds = { .center = { 0.0f, 5.0f, 0.0f }, .radius = 1.0f } };
        CHECK(pickNearest(alongY, std::array{ large, small }) == b);
        CHECK(pickNearest(alongY, std::array{ small, large }) == b);
    }

    TEST_CASE("picks a single sphere the ray starts inside")
    {
        const std::array targets{
            PickTarget{ .id = a, .bounds = { .center = { 0.0f, 0.5f, 0.0f }, .radius = 1.0f } },
        };
        CHECK(pickNearest(alongY, targets) == a);
    }

    TEST_CASE("picks nothing when the ray misses every sphere")
    {
        const std::array targets{
            PickTarget{ .id = a, .bounds = { .center = { 3.0f, 5.0f, 0.0f }, .radius = 1.0f } },
        };
        CHECK_FALSE(pickNearest(alongY, targets));
        CHECK_FALSE(pickNearest(alongY, {}));
    }
}

TEST_SUITE("editor::pickIcon")
{
    TEST_CASE("picks the icon closest to the cursor")
    {
        const std::array icons{
            PickIcon{ .id = a, .position = { 100.0f, 100.0f }, .radius = 10.0f },
            PickIcon{ .id = b, .position = { 106.0f, 100.0f }, .radius = 10.0f },
        };
        CHECK(pickIcon({ 104.0f, 100.0f }, icons) == b);
    }

    TEST_CASE("picks nothing beyond the radius")
    {
        const std::array icons{ PickIcon{ .id = a, .position = { 100.0f, 100.0f }, .radius = 10.0f } };
        CHECK_FALSE(pickIcon({ 120.0f, 100.0f }, icons));
        CHECK_FALSE(aegis::editor::pickIcon({ 100.0f, 100.0f }, {}));
    }

    TEST_CASE("measures each icon by its own radius")
    {
        const std::array icons{
            PickIcon{ .id = a, .position = { 100.0f, 100.0f }, .radius = 4.0f },
            PickIcon{ .id = b, .position = { 112.0f, 100.0f }, .radius = 10.0f },
        };
        CHECK(pickIcon({ 105.0f, 100.0f }, icons) == b); // Nearer a, but outside its small radius
        CHECK(pickIcon({ 103.0f, 100.0f }, icons) == a);
        CHECK_FALSE(pickIcon({ 100.0f, 106.0f }, icons));
    }

    TEST_CASE("picks the nearer center where two icons overlap")
    {
        const std::array icons{
            PickIcon{ .id = a, .position = { 100.0f, 100.0f }, .radius = 20.0f },
            PickIcon{ .id = b, .position = { 108.0f, 100.0f }, .radius = 4.0f },
        };
        CHECK(pickIcon({ 107.0f, 100.0f }, icons) == b);
        CHECK(pickIcon({ 103.0f, 100.0f }, icons) == a);
    }
}

TEST_SUITE("editor::transformSphere")
{
    TEST_CASE("moves the center and scales the radius by the largest axis")
    {
        const math::Float4x4 transform = aegis::math::transformMatrix(math::Float3{ 1.0f, 2.0f, 3.0f }, math::Quat::identity(), math::Float3{ 1.0f, 3.0f, 2.0f });
        const Sphere sphere = transformSphere(Sphere{ .center = { 1.0f, 1.0f, 0.0f }, .radius = 2.0f }, transform);
        CHECK(sphere.center.x == doctest::Approx(2.0f));
        CHECK(sphere.center.y == doctest::Approx(5.0f));
        CHECK(sphere.center.z == doctest::Approx(3.0f));
        CHECK(sphere.radius == doctest::Approx(6.0f));
    }

    TEST_CASE("keeps the radius under a rotation")
    {
        const math::Quat rotation = math::Quat::fromAxisAngle(math::Float3{ 0.0f, 0.0f, 1.0f }, math::radians(90.0f));
        const math::Float4x4 transform = aegis::math::transformMatrix(math::Float3{ 0.0f }, rotation, math::Float3{ 1.0f });
        const Sphere sphere = transformSphere(Sphere{ .center = { 1.0f, 0.0f, 0.0f }, .radius = 1.5f }, transform);
        CHECK(sphere.center.y == doctest::Approx(1.0f));
        CHECK(sphere.radius == doctest::Approx(1.5f));
    }
}

TEST_SUITE("editor::enclose")
{
    TEST_CASE("spans two separate spheres from far side to far side")
    {
        const auto both = enclose(Sphere{ .center = { 0.0f, 0.0f, 0.0f }, .radius = 1.0f }, Sphere{ .center = { 10.0f, 0.0f, 0.0f }, .radius = 2.0f });
        CHECK(both.radius == doctest::Approx(6.5f));
        CHECK(both.center.x == doctest::Approx(5.5f));
        CHECK(both.center.y == doctest::Approx(0.0f));
    }

    TEST_CASE("is the larger sphere when it holds the other")
    {
        const Sphere large{ .center = { 1.0f, 0.0f, 0.0f }, .radius = 5.0f };
        const Sphere small{ .center = { 2.0f, 0.0f, 0.0f }, .radius = 1.0f };
        CHECK(enclose(large, small).radius == doctest::Approx(5.0f));
        CHECK(enclose(small, large).center.x == doctest::Approx(1.0f));
        CHECK(enclose(large, large).radius == doctest::Approx(5.0f));
    }
}

TEST_SUITE("editor::cursorInView")
{
    using aegis::editor::cursorInView;

    TEST_CASE("maps the image's corner to the view's origin")
    {
        const auto cursor = cursorInView({ 100.0f, 50.0f }, { 100.0f, 50.0f }, { 400.0f, 300.0f }, { 400.0f, 300.0f });
        REQUIRE(cursor);
        CHECK(cursor->x == doctest::Approx(0.0f));
        CHECK(cursor->y == doctest::Approx(0.0f));
    }

    TEST_CASE("scales the offset by the view's size over the image's")
    {
        // The view renders at twice the image's size, as while a new panel size settles
        const auto cursor = cursorInView({ 300.0f, 200.0f }, { 100.0f, 50.0f }, { 400.0f, 300.0f }, { 800.0f, 600.0f });
        REQUIRE(cursor);
        CHECK(cursor->x == doctest::Approx(400.0f));
        CHECK(cursor->y == doctest::Approx(300.0f));
    }

    TEST_CASE("is none left of, above, right of and below the image")
    {
        const math::Float2 min{ 100.0f, 50.0f };
        const math::Float2 size{ 400.0f, 300.0f };
        CHECK_FALSE(cursorInView({ 99.0f, 100.0f }, min, size, size));
        CHECK_FALSE(cursorInView({ 200.0f, 49.0f }, min, size, size));
        CHECK_FALSE(cursorInView({ 500.0f, 100.0f }, min, size, size));
        CHECK_FALSE(cursorInView({ 200.0f, 350.0f }, min, size, size));
    }

    TEST_CASE("is none on an empty image")
    {
        CHECK_FALSE(cursorInView({ 0.0f, 0.0f }, { 0.0f, 0.0f }, { 0.0f, 0.0f }, { 400.0f, 300.0f }));
    }
}
