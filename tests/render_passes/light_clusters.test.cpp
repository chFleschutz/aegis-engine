#include <doctest/doctest.h>

import std;
import aegis.math;
import aegis.render_passes;

namespace math = aegis::math;

namespace
{
using namespace aegis::render_passes;
using namespace aegis::render_passes::detail;

// As aegis::CameraSystem builds it, for a view of 800x600 pixels.
const auto projection = math::perspective(math::radians(60.0f), 4.0f / 3.0f, 0.1f, 1000.0f);
const math::Float2 extent{ 800.0f, 600.0f };

// The view-space point at the pixel 'pixel' of the view, 'depth' meters along the camera's axis, from the symmetric
// perspective projection's scale factors: clip x = projection[0, 0] * x and w = depth.
auto viewPoint(const math::Float4x4& projection, const math::Float2& pixel, float depth) -> math::Float3
{
    const float ndcX = pixel.x / extent.x * 2.0f - 1.0f;
    const float ndcY = pixel.y / extent.y * 2.0f - 1.0f;
    return { ndcX * depth / projection[0, 0], ndcY * depth / projection[1, 1], -depth };
}

auto contains(const ClusterBounds& box, const math::Float3& point, float tolerance) -> bool
{
    for (std::size_t i = 0; i < 3; ++i)
    {
        if (point[i] < box.min[i] - tolerance || point[i] > box.max[i] + tolerance)
            return false;
    }
    return true;
}
}

TEST_SUITE("render_passes::lightClusters")
{
    TEST_CASE("the depth slices span the camera's near plane to its far plane, as far as lightClusterFar")
    {
        const auto range = clusterDepthRange(projection);
        CHECK(range.x == doctest::Approx(0.1f));
        CHECK(range.y == doctest::Approx(1000.0f).epsilon(0.001));

        const auto shorter = clusterDepthRange(math::perspective(math::radians(60.0f), 4.0f / 3.0f, 0.5f, 50.0f));
        CHECK(shorter.x == doctest::Approx(0.5f));
        CHECK(shorter.y == doctest::Approx(50.0f).epsilon(0.001));

        const auto longer = clusterDepthRange(math::perspective(math::radians(60.0f), 4.0f / 3.0f, 0.1f, 5000.0f));
        CHECK(longer.y == doctest::Approx(lightClusterFar));
    }

    TEST_CASE("the far distance is the far plane's, past lightClusterFar too")
    {
        CHECK(viewFarDistance(projection) == doctest::Approx(1000.0f).epsilon(0.001));
        CHECK(viewFarDistance(math::perspective(math::radians(60.0f), 4.0f / 3.0f, 0.1f, 5000.0f)) == doctest::Approx(5000.0f).epsilon(0.01));
    }

    TEST_CASE("a projection without a far plane has the largest far distance")
    {
        // An infinite far plane, the near one at 0.1 m: depth reaches farDepth only at infinity
        auto infinite = projection;
        infinite[2, 2] = -math::farDepth;
        infinite[2, 3] = (math::nearDepth - math::farDepth) * 0.1f;
        CHECK(viewFarDistance(infinite) == maxViewFarDistance);
    }

    TEST_CASE("the depth slices are exponential, each the same factor longer than the one before")
    {
        const float near = 0.1f;
        const float far = 1000.0f;
        const float factor = std::pow(far / near, 1.0f / static_cast<float>(lightClusterSlices));
        for (std::uint32_t slice = 0; slice < lightClusterSlices; ++slice)
        {
            CAPTURE(slice);
            const float start = near * std::pow(factor, static_cast<float>(slice));
            CHECK(clusterSlice(start * 1.01f, near, far) == slice);
            CHECK(clusterSlice(start * factor * 0.99f, near, far) == slice);
        }
    }

    TEST_CASE("points before the near plane take the first slice, points past the far end the last")
    {
        CHECK(clusterSlice(0.05f, 0.1f, 1000.0f) == 0);
        CHECK(clusterSlice(-3.0f, 0.1f, 1000.0f) == 0);
        CHECK(clusterSlice(std::numeric_limits<float>::quiet_NaN(), 0.1f, 1000.0f) == 0);
        CHECK(clusterSlice(1000.0f, 0.1f, 1000.0f) == lightClusterSlices - 1);
        CHECK(clusterSlice(5000.0f, 0.1f, 1000.0f) == lightClusterSlices - 1);
        CHECK(clusterSlice(std::numeric_limits<float>::infinity(), 0.1f, 1000.0f) == lightClusterSlices - 1);
    }

    TEST_CASE("a pixel's cluster counts tiles across, then down, then slices")
    {
        CHECK(clusterIndex({ 0.5f, 0.5f }, extent, 0.1f, 0.1f, 1000.0f) == 0);
        CHECK(clusterIndex({ 799.5f, 0.5f }, extent, 0.1f, 0.1f, 1000.0f) == lightClusterTilesX - 1);
        CHECK(clusterIndex({ 0.5f, 599.5f }, extent, 0.1f, 0.1f, 1000.0f) == (lightClusterTilesY - 1) * lightClusterTilesX);
        CHECK(clusterIndex({ 799.5f, 599.5f }, extent, 2000.0f, 0.1f, 1000.0f) == lightClusterCount - 1);
        // 800 / 16 = 50 pixels a tile across, 600 / 9 = 66.7 down.
        CHECK(clusterIndex({ 49.5f, 66.5f }, extent, 0.1f, 0.1f, 1000.0f) == 0);
        CHECK(clusterIndex({ 50.5f, 66.5f }, extent, 0.1f, 0.1f, 1000.0f) == 1);
        CHECK(clusterIndex({ 50.5f, 66.8f }, extent, 0.1f, 0.1f, 1000.0f) == 1 + lightClusterTilesX);
    }

    TEST_CASE("a pixel lies in the box of its cluster")
    {
        const auto inverseProjection = math::inverse(projection);
        const auto range = clusterDepthRange(projection);
        const float near = range.x;
        const float far = range.y;
        // Depths just inside each end of every slice, where a box cut short would miss them.
        const float factor = std::pow(far / near, 1.0f / static_cast<float>(lightClusterSlices));
        std::vector<float> depths{ 0.1f, 999.0f };
        for (std::uint32_t slice = 0; slice < lightClusterSlices; ++slice)
        {
            const float start = near * std::pow(factor, static_cast<float>(slice));
            depths.push_back(start * 1.001f);
            depths.push_back(start * factor * 0.999f);
        }

        std::uint32_t checked = 0;
        for (float y = 0.5f; y < extent.y; y += 47.0f)
        {
            for (float x = 0.5f; x < extent.x; x += 61.0f)
            {
                for (const float depth : depths)
                {
                    const math::Float2 pixel{ x, y };
                    const auto cluster = clusterIndex(pixel, extent, depth, near, far);
                    const auto box = clusterBounds(inverseProjection, cluster, near, far);
                    const auto point = viewPoint(projection, pixel, depth);
                    CAPTURE(x);
                    CAPTURE(y);
                    CAPTURE(depth);
                    REQUIRE(contains(box, point, depth * 1e-4f)); // One failure says it; thousands would bury it
                    ++checked;
                }
            }
        }
        CHECK(checked > 1000);
    }

    TEST_CASE("a cluster's box spans its tile and its slice, and no more")
    {
        const auto inverseProjection = math::inverse(projection);
        const auto range = clusterDepthRange(projection);
        const float near = range.x;
        const float far = range.y;
        const float factor = std::pow(far / near, 1.0f / static_cast<float>(lightClusterSlices));

        // The tile at the top left, in the tenth slice: z from the slice's start to its end, x and y out to the tile's
        // edges at the far end.
        const std::uint32_t slice = 10;
        const auto box = clusterBounds(inverseProjection, slice * lightClusterTilesX * lightClusterTilesY, near, far);
        const float start = near * std::pow(factor, static_cast<float>(slice));
        const float end = start * factor;
        CHECK(box.max.z == doctest::Approx(-start).epsilon(1e-4));
        CHECK(box.min.z == doctest::Approx(-end).epsilon(1e-4));
        const auto corner = viewPoint(projection, { 0.0f, 0.0f }, end);
        const auto inner = viewPoint(projection, { extent.x / lightClusterTilesX, extent.y / lightClusterTilesY }, start);
        CHECK(box.min.x == doctest::Approx(corner.x).epsilon(1e-4));
        CHECK(box.max.x == doctest::Approx(inner.x).epsilon(1e-4));
        CHECK(std::min(box.min.y, box.max.y) == doctest::Approx(std::min(corner.y, inner.y)).epsilon(1e-4));
        CHECK(std::max(box.min.y, box.max.y) == doctest::Approx(std::max(corner.y, inner.y)).epsilon(1e-4));
    }

    TEST_CASE("the first slice starts at the near plane and the last ends at the far plane")
    {
        // A far plane past lightClusterFar: the last slice reaches it all the same.
        const auto distant = math::perspective(math::radians(60.0f), 4.0f / 3.0f, 0.1f, 5000.0f);
        const auto inverseProjection = math::inverse(distant);
        const auto range = clusterDepthRange(distant);
        const float near = range.x;
        const float far = range.y;
        CHECK(clusterBounds(inverseProjection, 0, near, far).max.z == doctest::Approx(-0.1f));
        CHECK(clusterBounds(inverseProjection, lightClusterCount - 1, near, far).min.z == doctest::Approx(-5000.0f).epsilon(0.01));
    }

    TEST_CASE("a sphere touches a box it reaches into, by its closest point")
    {
        const ClusterBounds box{ .min = math::Float3{ 0.0f }, .max = math::Float3{ 1.0f } };
        CHECK(sphereTouchesBox({ 0.5f, 0.5f, 0.5f }, 0.1f, box)); // Inside
        CHECK(sphereTouchesBox({ 1.5f, 0.5f, 0.5f }, 0.6f, box)); // Over a face
        CHECK_FALSE(sphereTouchesBox({ 1.5f, 0.5f, 0.5f }, 0.4f, box));
        CHECK(sphereTouchesBox({ 1.5f, 0.5f, 0.5f }, 0.5f, box));       // Just touching the face
        CHECK_FALSE(sphereTouchesBox({ 2.0f, 2.0f, 2.0f }, 1.5f, box)); // Past the corner: sqrt(3) away
        CHECK(sphereTouchesBox({ 2.0f, 2.0f, 2.0f }, 1.8f, box));
        CHECK(sphereTouchesBox({ -5.0f, 0.5f, 0.5f }, 5.0f, box));
    }
}
