#include <doctest/doctest.h>

import std;
import aegis.math;
import aegis.render_passes;
import aegis.rhi;

namespace math = aegis::math;

TEST_SUITE("render_passes::depth")
{
    using aegis::render_passes::nearerDepth;
    using aegis::render_passes::nearerOrEqualDepth;
    using aegis::render_passes::detail::isNearerDepth;
    using aegis::render_passes::detail::nearPlaneDistance;

    TEST_CASE("the names agree on which end of the depth range is near")
    {
        CHECK(isNearerDepth(math::nearDepth, math::farDepth));
        CHECK_FALSE(isNearerDepth(math::farDepth, math::nearDepth));
        CHECK_FALSE(isNearerDepth(math::nearDepth, math::nearDepth));

        using aegis::rhi::CompareOp;
        const bool less = math::nearDepth < math::farDepth;
        CHECK(nearerDepth == (less ? CompareOp::Less : CompareOp::Greater));
        CHECK(nearerOrEqualDepth == (less ? CompareOp::LessOrEqual : CompareOp::GreaterOrEqual));
    }

    TEST_CASE("a projected point is nearer the closer it is, and in front of the near plane past the near distance")
    {
        for (const auto& projection : { math::perspective(math::radians(60.0f), 1.5f, 0.5f, 50.0f), math::orthographic(10.0f, 5.0f, 0.5f, 50.0f) })
        {
            const auto project = [&](float distance) { return projection * math::Float4{ 0.0f, 0.0f, -distance, 1.0f }; };
            const auto depth = [&](float distance) { return project(distance).z / project(distance).w; };
            CHECK(depth(0.5f) == doctest::Approx(math::nearDepth));
            CHECK(depth(50.0f) == doctest::Approx(math::farDepth));
            CHECK(isNearerDepth(depth(1.0f), depth(2.0f)));

            CHECK(nearPlaneDistance(project(0.4f)) < 0.0f);
            CHECK(nearPlaneDistance(project(0.5f)) == doctest::Approx(0.0f));
            CHECK(nearPlaneDistance(project(0.6f)) > 0.0f);
            CHECK(nearPlaneDistance(project(50.0f)) > 0.0f);
        }
    }
}
