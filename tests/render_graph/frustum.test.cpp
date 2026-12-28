#include <doctest/doctest.h>

import std;
import aegis.render_graph;
import aegis.math;

namespace math = aegis::math;

TEST_SUITE("render_graph::Frustum")
{
    using aegis::render_graph::Frustum;

    // With an identity view-projection the frustum is clip space: x, y in [-1, 1], z in [0, 1].
    const auto clipSpace = Frustum::extractFrom(math::Float4x4::identity());

    TEST_CASE("a sphere inside is visible")
    {
        CHECK(clipSpace.intersects({ 0.0f, 0.0f, 0.5f }, 0.1f));
    }

    TEST_CASE("a sphere entirely outside one plane is culled")
    {
        CHECK(!clipSpace.intersects({ 3.0f, 0.0f, 0.5f }, 1.0f));  // Right of x = 1
        CHECK(!clipSpace.intersects({ 0.0f, 0.0f, -2.0f }, 1.0f)); // Beyond the far plane z = 0
        CHECK(!clipSpace.intersects({ 0.0f, 0.0f, 3.0f }, 1.0f));  // In front of the near plane z = 1
    }

    TEST_CASE("a sphere straddling a plane is visible")
    {
        CHECK(clipSpace.intersects({ 1.5f, 0.0f, 0.5f }, 1.0f));
    }

    TEST_CASE("the near plane comes before the far plane")
    {
        for (const auto& projection : { math::perspective(math::radians(60.0f), 1.5f, 0.5f, 50.0f), math::orthographic(10.0f, 5.0f, 0.5f, 50.0f) })
        {
            const auto frustum = Frustum::extractFrom(projection);
            // How far the point 'distance' along the camera's axis lies inside a plane
            const auto inside = [&](std::size_t plane, float distance) {
                return math::dot(frustum.planes[plane], math::Float4{ 0.0f, 0.0f, -distance, 1.0f });
            };
            CHECK(inside(4, 2.0f) == doctest::Approx(1.5f).epsilon(1e-3));
            CHECK(inside(5, 2.0f) == doctest::Approx(48.0f).epsilon(1e-3));
        }
    }

    TEST_CASE("plane normals are unit length")
    {
        const auto scaled = Frustum::extractFrom(math::Float4x4::identity() * 4.0f);
        for (const auto& plane : scaled.planes)
            CHECK(math::length(math::Float3{ plane }) == doctest::Approx(1.0f));
    }
}
