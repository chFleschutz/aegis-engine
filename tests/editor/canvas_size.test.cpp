#include <doctest/doctest.h>

import std;
import aegis.editor.core;
import aegis.math;

namespace
{
using aegis::editor::fitInside;
using aegis::editor::PixelSize;
using aegis::editor::typedCanvasSize;
using aegis::math::Float2;
}

TEST_SUITE("editor::typedCanvasSize")
{
    TEST_CASE("a size within the limits is taken as typed")
    {
        CHECK(typedCanvasSize(800, 600) == PixelSize{ 800, 600 });
        CHECK(typedCanvasSize(16, 4096) == PixelSize{ 16, 4096 });
    }

    TEST_CASE("each side is brought within the limits by itself")
    {
        CHECK(typedCanvasSize(0, 600) == PixelSize{ 16, 600 });
        CHECK(typedCanvasSize(800, 100000) == PixelSize{ 800, 4096 });
        CHECK(typedCanvasSize(-1920, 15) == PixelSize{ 16, 16 });
    }
}

TEST_SUITE("editor::fitInside")
{
    TEST_CASE("the image fills the area's width or height, whichever it reaches first")
    {
        CHECK(fitInside({ 1920, 1080 }, Float2{ 320.0f, 600.0f }) == Float2{ 320.0f, 180.0f });
        CHECK(fitInside({ 1080, 1920 }, Float2{ 600.0f, 320.0f }) == Float2{ 180.0f, 320.0f });
    }

    TEST_CASE("a small image grows to the area")
    {
        CHECK(fitInside({ 16, 16 }, Float2{ 300.0f, 200.0f }) == Float2{ 200.0f, 200.0f });
    }

    TEST_CASE("no area still gives a pixel")
    {
        CHECK(fitInside({ 1920, 1080 }, Float2{ 0.0f, -4.0f }) == Float2{ 1.0f, 1.0f });
    }
}
