#include <doctest/doctest.h>

import std;
import aegis.rhi;

TEST_SUITE("rhi::planImageUpload")
{
    using aegis::rhi::ErrorCode;
    using aegis::rhi::Extent3D;
    using aegis::rhi::Format;
    using aegis::rhi::detail::planImageUpload;

    TEST_CASE("rejects data whose size does not match the mip chain")
    {
        // 4x4 RGBA8 with 3 mips: 64 + 16 + 4 bytes.
        CHECK(planImageUpload(Extent3D{ 4, 4, 1 }, Format::RGBA8_UNORM, 3, 1, false, 84).has_value());

        for (const std::size_t size : { std::size_t{ 0 }, std::size_t{ 64 }, std::size_t{ 83 }, std::size_t{ 85 } })
        {
            CAPTURE(size);
            const auto plan = planImageUpload(Extent3D{ 4, 4, 1 }, Format::RGBA8_UNORM, 3, 1, false, size);
            REQUIRE(!plan.has_value());
            CHECK(plan.error().code == ErrorCode::InvalidArgument);
        }
    }

    TEST_CASE("expects mip 0 only when the rest are generated")
    {
        const auto plan = planImageUpload(Extent3D{ 4, 4, 1 }, Format::RGBA8_UNORM, 3, 1, true, 64);
        REQUIRE(plan.has_value());
        CHECK(plan->footprints.size() == 1);
        CHECK(plan->regions.size() == 1);
        CHECK(plan->generateMips);

        const auto fullChain = planImageUpload(Extent3D{ 4, 4, 1 }, Format::RGBA8_UNORM, 3, 1, true, 84);
        REQUIRE(!fullChain.has_value());
        CHECK(fullChain.error().code == ErrorCode::InvalidArgument);
    }

    TEST_CASE("an image with one mip has nothing to generate")
    {
        const auto plan = planImageUpload(Extent3D{ 4, 4, 1 }, Format::RGBA8_UNORM, 1, 1, true, 64);
        REQUIRE(plan.has_value());
        CHECK(!plan->generateMips);
    }

    TEST_CASE("copies every array layer of a mip in one region, at its padded staging offset")
    {
        // 3x1 R8, 2 mips, 2 layers: mip 0 is 6 bytes, mip 1 is 2 bytes and starts at staging
        // offset 8 (the copy alignment is 4), but right after mip 0 in the caller's data.
        const auto plan = planImageUpload(Extent3D{ 3, 1, 1 }, Format::R8_UNORM, 2, 2, false, 8);
        REQUIRE(plan.has_value());
        REQUIRE(plan->regions.size() == 2);
        CHECK(plan->stagingAlignment == 4);
        CHECK(plan->stagingSize == 10);
        CHECK(plan->footprints[1].sourceOffset == 6);
        CHECK(plan->regions[0].bufferOffset == 0);
        CHECK(plan->regions[1].bufferOffset == 8);
        CHECK(plan->regions[1].mipLevel == 1);
        CHECK(plan->regions[1].arrayLayerCount == 2);
        CHECK(plan->regions[1].extent.x == 1);
    }

    TEST_CASE("rejects a format that cannot be copied from a buffer")
    {
        const auto plan = planImageUpload(Extent3D{ 4, 4, 1 }, Format::D24_UNORM_S8_UINT, 1, 1, false, 64);
        REQUIRE(!plan.has_value());
        CHECK(plan.error().code == ErrorCode::FormatNotSupported);
    }

    TEST_CASE("rejects an image without mips or array layers")
    {
        const auto noMips = planImageUpload(Extent3D{ 4, 4, 1 }, Format::RGBA8_UNORM, 0, 1, false, 0);
        REQUIRE(!noMips.has_value());
        CHECK(noMips.error().code == ErrorCode::InvalidArgument);

        const auto noLayers = planImageUpload(Extent3D{ 4, 4, 1 }, Format::RGBA8_UNORM, 1, 0, false, 0);
        REQUIRE(!noLayers.has_value());
        CHECK(noLayers.error().code == ErrorCode::InvalidArgument);
    }
}

TEST_SUITE("rhi::planRegionUpload")
{
    using aegis::rhi::ErrorCode;
    using aegis::rhi::Extent3D;
    using aegis::rhi::Format;
    using aegis::rhi::ImageRegion;
    using aegis::rhi::Offset3D;
    using aegis::rhi::detail::planRegionUpload;

    TEST_CASE("copies the region at its offset, in its mip and layer")
    {
        // A 3x2 box at (4, 5) in mip 1 (8x8) of layer 2 of a 16x16 RGBA8 image: 24 bytes.
        const ImageRegion region{ .offset = { 4, 5, 0 }, .extent = { 3, 2, 1 }, .mip = 1, .layer = 2 };
        const auto copy = planRegionUpload(Extent3D{ 16, 16, 1 }, Format::RGBA8_UNORM, 2, 3, region, 24);
        REQUIRE(copy.has_value());
        CHECK(copy->bufferOffset == 0);
        CHECK(copy->imageOffset == Offset3D{ 4, 5, 0 });
        CHECK(copy->extent == Extent3D{ 3, 2, 1 });
        CHECK(copy->mipLevel == 1);
        CHECK(copy->baseArrayLayer == 2);
        CHECK(copy->arrayLayerCount == 1);
    }

    TEST_CASE("takes a region that reaches the mip's far corner")
    {
        const ImageRegion region{ .offset = { 6, 7, 0 }, .extent = { 2, 1, 1 }, .mip = 1 };
        CHECK(planRegionUpload(Extent3D{ 16, 16, 1 }, Format::R8_UNORM, 2, 1, region, 2).has_value());
    }

    TEST_CASE("rejects a region outside the image")
    {
        // 8x8 R8 with 2 mips (mip 1 is 4x4) and 1 layer.
        const ImageRegion regions[]{
            { .offset = { 7, 0, 0 }, .extent = { 2, 1, 1 } },             // Past the right edge
            { .offset = { 0, 8, 0 }, .extent = { 1, 1, 1 } },             // Starts below the bottom edge
            { .offset = { 0, 0, 1 }, .extent = { 1, 1, 1 } },             // Past the one slice
            { .offset = { 2, 2, 0 }, .extent = { 3, 1, 1 }, .mip = 1 },   // Fits mip 0, not mip 1
            { .offset = { 0xFFFFFFFFu, 0, 0 }, .extent = { 2, 1, 1 } },   // offset + extent wraps around
            { .offset = { 0, 0, 0 }, .extent = { 0, 1, 1 } },             // Empty
            { .offset = { 0, 0, 0 }, .extent = { 1, 1, 1 }, .mip = 2 },   // A mip it doesn't have
            { .offset = { 0, 0, 0 }, .extent = { 1, 1, 1 }, .layer = 1 }, // A layer it doesn't have
        };
        for (const auto& region : regions)
        {
            CAPTURE(region.offset.x);
            CAPTURE(region.extent.x);
            CAPTURE(region.mip);
            CAPTURE(region.layer);
            const std::size_t size = std::size_t{ region.extent.x } * region.extent.y * region.extent.z;
            const auto copy = planRegionUpload(Extent3D{ 8, 8, 1 }, Format::R8_UNORM, 2, 1, region, size);
            REQUIRE(!copy.has_value());
            CHECK(copy.error().code == ErrorCode::InvalidArgument);
        }
    }

    TEST_CASE("rejects data whose size does not match the region")
    {
        // A 2x2 RG8 region: 8 bytes.
        const ImageRegion region{ .extent = { 2, 2, 1 } };
        CHECK(planRegionUpload(Extent3D{ 4, 4, 1 }, Format::RG8_UNORM, 1, 1, region, 8).has_value());
        for (const std::size_t size : { std::size_t{ 0 }, std::size_t{ 4 }, std::size_t{ 7 }, std::size_t{ 9 }, std::size_t{ 32 } })
        {
            CAPTURE(size);
            const auto copy = planRegionUpload(Extent3D{ 4, 4, 1 }, Format::RG8_UNORM, 1, 1, region, size);
            REQUIRE(!copy.has_value());
            CHECK(copy.error().code == ErrorCode::InvalidArgument);
        }
    }

    TEST_CASE("rejects a format that cannot be copied from a buffer")
    {
        const auto copy = planRegionUpload(Extent3D{ 4, 4, 1 }, Format::D24_UNORM_S8_UINT, 1, 1, ImageRegion{}, 4);
        REQUIRE(!copy.has_value());
        CHECK(copy.error().code == ErrorCode::FormatNotSupported);
    }
}
