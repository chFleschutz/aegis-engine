#include <doctest/doctest.h>

#include <cstddef>

import std;
import aegis.ui.render;

// The expected numbers are the byte layout of the Slang twins in shaders/ui/canvas.slang (scalar layout: every member
// aligned to its component type, a pointer 8 aligned to 8), written out by hand, so a reordered or retyped member on
// either side fails here instead of drawing wrong data without a validation error.

TEST_SUITE("ui_render::gpu_types")
{
    TEST_CASE("CanvasQuad matches canvas.slang's CanvasQuad")
    {
        CHECK(offsetof(aegis::ui::CanvasQuad, position) == 0);
        CHECK(offsetof(aegis::ui::CanvasQuad, size) == 8);
        CHECK(offsetof(aegis::ui::CanvasQuad, color) == 16);
        CHECK(offsetof(aegis::ui::CanvasQuad, secondColor) == 32);
        CHECK(offsetof(aegis::ui::CanvasQuad, shadowColor) == 48);
        CHECK(offsetof(aegis::ui::CanvasQuad, corners) == 64);
        CHECK(offsetof(aegis::ui::CanvasQuad, uv) == 80);
        CHECK(offsetof(aegis::ui::CanvasQuad, shadowOffset) == 96);
        CHECK(offsetof(aegis::ui::CanvasQuad, borderWidth) == 104);
        CHECK(offsetof(aegis::ui::CanvasQuad, shadowSize) == 108);
        CHECK(offsetof(aegis::ui::CanvasQuad, kind) == 112);
        CHECK(offsetof(aegis::ui::CanvasQuad, image) == 116);
        CHECK(sizeof(aegis::ui::CanvasQuad) == 120);
    }

    TEST_CASE("CanvasConstants matches canvas.slang's PushConstants")
    {
        CHECK(offsetof(aegis::ui::CanvasConstants, quads) == 0);
        CHECK(offsetof(aegis::ui::CanvasConstants, viewSize) == 8);
        CHECK(offsetof(aegis::ui::CanvasConstants, sampler) == 16);
        CHECK(offsetof(aegis::ui::CanvasConstants, encodeSrgb) == 20);
        CHECK(sizeof(aegis::ui::CanvasConstants) == 24);
    }
}
