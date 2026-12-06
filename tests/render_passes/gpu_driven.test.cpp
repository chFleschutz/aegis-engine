#include <doctest/doctest.h>

import std;
import aegis.math;
import aegis.render_passes;
import aegis.rhi;

TEST_SUITE("render_passes::detail::grownCapacity")
{
    using aegis::render_passes::detail::grownCapacity;

    TEST_CASE("keeps the capacity when the required count fits")
    {
        CHECK(grownCapacity(65536, 0) == 65536);
        CHECK(grownCapacity(65536, 1000) == 65536);
        CHECK(grownCapacity(65536, 65536) == 65536);
    }

    TEST_CASE("grows to the next power of two that fits")
    {
        CHECK(grownCapacity(65536, 65537) == 131072);
        CHECK(grownCapacity(65536, 1'000'001) == 1'048'576);
        CHECK(grownCapacity(4096, 8192) == 8192);
    }

    TEST_CASE("never shrinks")
    {
        CHECK(grownCapacity(1'048'576, 10) == 1'048'576);
    }

    TEST_CASE("grows to the exact count beyond the largest 32-bit power of two")
    {
        constexpr std::uint32_t huge{ (1u << 31) + 1 };
        CHECK(grownCapacity(65536, huge) == huge);
    }
}

TEST_SUITE("render_passes::detail::depthPyramidExtents")
{
    using aegis::render_passes::detail::depthPyramidExtents;
    using Extent = aegis::rhi::Extent2D;

    TEST_CASE("halves an even extent down to one texel")
    {
        CHECK(depthPyramidExtents({ 8, 4 }) == std::vector<Extent>{ { 4, 2 }, { 2, 1 }, { 1, 1 } });
    }

    TEST_CASE("rounds an odd extent down, as the mips of a full chain")
    {
        CHECK(depthPyramidExtents({ 7, 5 }) == std::vector<Extent>{ { 3, 2 }, { 1, 1 } });
        CHECK(depthPyramidExtents({ 1919, 1081 }).front() == Extent{ 959, 540 });
        CHECK(depthPyramidExtents({ 1919, 1081 }).size() == 10);
    }

    TEST_CASE("keeps a dimension of one texel at one while the other halves")
    {
        CHECK(depthPyramidExtents({ 9, 1 }) == std::vector<Extent>{ { 4, 1 }, { 2, 1 }, { 1, 1 } });
        CHECK(depthPyramidExtents({ 2, 6 }) == std::vector<Extent>{ { 1, 3 }, { 1, 1 } });
    }

    TEST_CASE("gives a 1-texel depth a single 1-texel mip")
    {
        CHECK(depthPyramidExtents({ 1, 1 }) == std::vector<Extent>{ { 1, 1 } });
        CHECK(depthPyramidExtents({ 2, 2 }) == std::vector<Extent>{ { 1, 1 } });
        CHECK(depthPyramidExtents({ 3, 3 }) == std::vector<Extent>{ { 1, 1 } });
    }

    TEST_CASE("has as many mips as an image of the first extent with a full chain")
    {
        for (const Extent depth : { Extent{ 1, 1 }, Extent{ 2, 2 }, Extent{ 7, 5 }, Extent{ 9, 1 }, Extent{ 1920, 1080 }, Extent{ 1919, 1081 } })
        {
            const auto extents = depthPyramidExtents(depth);
            CHECK(extents.size() == aegis::rhi::detail::calcMipLevels(aegis::rhi::Extent3D{ extents.front() }));
        }
    }
}

namespace
{
namespace math = aegis::math;

// The camera at the origin, looking down -z, so a projection is the view-projection.
auto testPerspective() -> math::Float4x4
{
    return math::perspective(math::radians(90.0f), 1.0f, 0.1f, 100.0f);
}

auto depthOf(const math::Float4x4& projection, float z) -> float
{
    const auto clip = projection * math::Float4{ 0.0f, 0.0f, z, 1.0f };
    return clip.z / clip.w;
}

auto uvBounds(math::Float2 uvMin, math::Float2 uvMax) -> aegis::render_passes::detail::ScreenBounds
{
    return { .uvMin = uvMin, .uvMax = uvMax, .nearestDepth = 0.5f };
}
}

TEST_SUITE("render_passes::detail::projectSphere")
{
    using aegis::render_passes::detail::projectSphere;

    TEST_CASE("bounds a sphere ahead around its centre, with the depth of its box's nearest face")
    {
        const auto bounds = projectSphere({ 0.0f, 0.0f, -10.0f }, 1.0f, testPerspective());
        REQUIRE(bounds.has_value());
        CHECK(bounds->uvMin.x < 0.5f);
        CHECK(bounds->uvMax.x > 0.5f);
        CHECK(bounds->uvMin.y < 0.5f);
        CHECK(bounds->uvMax.y > 0.5f);
        CHECK(bounds->uvMin.x == doctest::Approx(1.0f - bounds->uvMax.x));
        CHECK(bounds->nearestDepth == doctest::Approx(depthOf(testPerspective(), -9.0f)));
    }

    TEST_CASE("covers the silhouette of the sphere")
    {
        // Seen from the camera the sphere spans asin(r / d) to each side; at 90 degrees, tan 1 is half the view.
        const auto bounds = projectSphere({ 0.0f, 0.0f, -10.0f }, 2.0f, testPerspective());
        REQUIRE(bounds.has_value());
        const float halfWidth = std::tan(std::asin(2.0f / 10.0f)) * 0.5f;
        CHECK(bounds->uvMax.x >= 0.5f + halfWidth);
        CHECK(bounds->uvMin.x <= 0.5f - halfWidth);
    }

    TEST_CASE("places a sphere off the axis on its side of the screen, y down")
    {
        const auto bounds = projectSphere({ 5.0f, 5.0f, -10.0f }, 0.5f, testPerspective());
        REQUIRE(bounds.has_value());
        CHECK(bounds->uvMin.x > 0.5f);
        CHECK(bounds->uvMax.y < 0.5f); // Up is towards uv 0
    }

    TEST_CASE("gives nothing for a sphere that reaches past the near plane or lies behind the camera")
    {
        CHECK_FALSE(projectSphere({ 0.0f, 0.0f, -0.5f }, 1.0f, testPerspective()).has_value());
        CHECK_FALSE(projectSphere({ 0.0f, 0.0f, 5.0f }, 1.0f, testPerspective()).has_value());
    }

    TEST_CASE("bounds a sphere under an orthographic projection by its box")
    {
        const auto orthographic = math::orthographic(10.0f, 10.0f, 0.1f, 100.0f);
        const auto bounds = projectSphere({ 0.0f, 0.0f, -5.0f }, 1.0f, orthographic);
        REQUIRE(bounds.has_value());
        CHECK(bounds->uvMin.x == doctest::Approx(0.45f));
        CHECK(bounds->uvMax.x == doctest::Approx(0.55f));
        CHECK(bounds->uvMin.y == doctest::Approx(0.45f));
        CHECK(bounds->nearestDepth == doctest::Approx(depthOf(orthographic, -4.0f)));
    }
}

TEST_SUITE("render_passes::detail::pyramidTexels")
{
    using aegis::render_passes::detail::PyramidTexels;
    using aegis::render_passes::detail::pyramidTexels;

    TEST_CASE("reads 2x2 texels of mip 0 for a point, grown by a pixel on every side")
    {
        // Pixels 31 to 33 around the centre of a 64-pixel "Depth": texels 15 and 16 of mip 0, 2 pixels each.
        CHECK(pyramidTexels(uvBounds({ 0.5f, 0.5f }, { 0.5f, 0.5f }), { 64, 64 }) == PyramidTexels{ .mip = 0, .first = { 15, 15 }, .last = { 16, 16 } });
    }

    TEST_CASE("picks the first mip where the rectangle spans at most two texels")
    {
        // Pixels 15 to 33 span 18: a texel of mip 3 covers 16 pixels, of mip 4 32.
        CHECK(pyramidTexels(uvBounds({ 0.25f, 0.25f }, { 0.5f, 0.5f }), { 64, 64 }) == PyramidTexels{ .mip = 4, .first = { 0, 0 }, .last = { 1, 1 } });
        // The wider side decides.
        CHECK(pyramidTexels(uvBounds({ 0.5f, 0.5f }, { 0.75f, 0.5f }), { 64, 64 })->mip == 4);
    }

    TEST_CASE("covers the whole view with the last mip")
    {
        CHECK(pyramidTexels(uvBounds({ 0.0f, 0.0f }, { 1.0f, 1.0f }), { 64, 64 }) == PyramidTexels{ .mip = 5, .first = { 0, 0 }, .last = { 0, 0 } });
    }

    TEST_CASE("clamps a pixel an odd extent leaves over to the edge texel that covers it")
    {
        // A 7x5 "Depth" has a 3x2 mip 0: texel 2 covers pixels 4 to 6, row 1 rows 2 to 4.
        CHECK(pyramidTexels(uvBounds({ 0.9f, 0.9f }, { 1.0f, 1.0f }), { 7, 5 }) == PyramidTexels{ .mip = 0, .first = { 2, 1 }, .last = { 2, 1 } });
    }

    TEST_CASE("gives nothing when the rectangle needs a mip past the chain's last")
    {
        // A 66-pixel "Depth" has 6 mips (33, 16, 8, 4, 2, 1 texels); a rectangle of 65 pixels needs a 7th.
        CHECK_FALSE(pyramidTexels(uvBounds({ 0.0f, 0.0f }, { 1.0f, 1.0f }), { 66, 66 }).has_value());
    }
}
