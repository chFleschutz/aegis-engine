#include <doctest/doctest.h>

import std;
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
