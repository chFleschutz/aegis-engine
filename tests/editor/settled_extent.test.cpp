#include <doctest/doctest.h>

import std;
import aegis.editor.core;

namespace
{
using aegis::editor::PixelSize;
using aegis::editor::SettledExtent;

constexpr PixelSize small{ 640, 480 };
constexpr PixelSize large{ 800, 600 };
}

TEST_SUITE("editor::SettledExtent")
{
    TEST_CASE("applies the first size at once")
    {
        SettledExtent extent;
        CHECK_FALSE(extent.current());
        CHECK(extent.update(small) == small);
        CHECK(extent.current() == small);
    }

    TEST_CASE("applies a new size once it has stayed for the settle frames")
    {
        SettledExtent extent;
        extent.update(small);
        for (std::uint32_t frame = 1; frame < SettledExtent::settleFrames; ++frame)
            CHECK(extent.update(large) == small);
        CHECK(extent.update(large) == large);
    }

    TEST_CASE("keeps the old size while the panel is being dragged")
    {
        SettledExtent extent;
        extent.update(small);
        for (std::uint32_t frame = 0; frame < 3 * SettledExtent::settleFrames; ++frame)
            CHECK(extent.update(PixelSize{ 700 + frame, 500 }) == small);
    }

    TEST_CASE("going back to the current size cancels a pending one")
    {
        SettledExtent extent;
        extent.update(small);
        for (std::uint32_t frame = 1; frame < SettledExtent::settleFrames; ++frame)
            extent.update(large);
        extent.update(small);
        CHECK(extent.update(large) == small);
    }

    TEST_CASE("is at least 1x1")
    {
        SettledExtent extent;
        CHECK(extent.update(PixelSize{ 0, 0 }) == PixelSize{ 1, 1 });
    }

    TEST_CASE("applies at once again after a reset")
    {
        SettledExtent extent;
        extent.update(small);
        extent.reset();
        CHECK_FALSE(extent.current());
        CHECK(extent.update(large) == large);
    }

    TEST_CASE("a started size stays until another settles")
    {
        SettledExtent extent;
        extent.start(large);
        CHECK(extent.current() == large);
        CHECK(extent.update(small) == large); // The first panel size, before the layout docks it
        CHECK(extent.update(large) == large);
        for (std::uint32_t frame = 1; frame < SettledExtent::settleFrames; ++frame)
            CHECK(extent.update(small) == large);
        CHECK(extent.update(small) == small);
    }

    TEST_CASE("keeps the current size in the layout file, else the saved one")
    {
        SettledExtent none;
        CHECK(none.settingsLine() == "Extent=");

        SettledExtent current;
        current.update(PixelSize{ 1558, 1024 });
        CHECK(current.settingsLine() == "Extent=1558,1024");

        SettledExtent read;
        read.readSettingsLine(current.settingsLine());
        CHECK(read.saved() == PixelSize{ 1558, 1024 });
        CHECK_FALSE(read.current()); // Saved, not applied
        CHECK(read.settingsLine() == "Extent=1558,1024");
        read.update(small);
        CHECK(read.settingsLine() == "Extent=640,480");
    }

    TEST_CASE("ignores a settings line that isn't a size")
    {
        SettledExtent extent;
        for (const auto* line : { "", "Extent=", "Extent=640", "Extent=0,480", "Extent=640,x", "Extent=640,480,1", "Folded=1", "Extent=-640,480" })
        {
            CAPTURE(line);
            extent.readSettingsLine(line);
            CHECK_FALSE(extent.saved());
        }
    }
}
