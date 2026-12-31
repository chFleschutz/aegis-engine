#include <doctest/doctest.h>

import std;
import aegis.editor.core;
import aegis.math;

namespace
{
using aegis::editor::ImageZoom;
using aegis::math::Float2;

void checkNear(Float2 value, Float2 wanted)
{
    CHECK(value.x == doctest::Approx(wanted.x).epsilon(0.001));
    CHECK(value.y == doctest::Approx(wanted.y).epsilon(0.001));
}

// The image's point under the view's 'point', across its rectangle.
auto under(const ImageZoom& image, Float2 point) -> Float2
{
    const auto rect = image.rect();
    return (point - rect.min) / rect.size;
}
}

TEST_SUITE("editor::ImageZoom")
{
    TEST_CASE("a wide image starts fitted to the view's width, centered")
    {
        ImageZoom image;
        image.update({ 400.0f, 300.0f }, { 800.0f, 200.0f });
        CHECK(image.fitted());
        CHECK(image.zoom() == doctest::Approx(0.5f));
        checkNear(image.rect().min, { 0.0f, 100.0f });
        checkNear(image.rect().size, { 400.0f, 100.0f });
    }

    TEST_CASE("a tall image starts fitted to the view's height, centered")
    {
        ImageZoom image;
        image.update({ 400.0f, 300.0f }, { 50.0f, 100.0f });
        CHECK(image.zoom() == doctest::Approx(3.0f));
        checkNear(image.rect().min, { 125.0f, 0.0f });
        checkNear(image.rect().size, { 150.0f, 300.0f });
    }

    TEST_CASE("a fitted image follows the view's and the image's size")
    {
        ImageZoom image;
        image.update({ 400.0f, 300.0f }, { 100.0f, 100.0f });
        image.update({ 200.0f, 300.0f }, { 100.0f, 100.0f });
        CHECK(image.zoom() == doctest::Approx(2.0f));
        image.update({ 200.0f, 300.0f }, { 400.0f, 100.0f });
        CHECK(image.zoom() == doctest::Approx(0.5f));
        CHECK(image.fitted());
    }

    TEST_CASE("the point under the cursor stays while zooming in and out")
    {
        ImageZoom image;
        image.update({ 400.0f, 300.0f }, { 400.0f, 300.0f });
        const Float2 cursor{ 90.0f, 220.0f };
        const auto held = under(image, cursor);
        for (const float factor : { 1.5f, 2.0f, 1.2f, 0.25f, 0.8f })
        {
            const float before = image.zoom();
            image.zoomAround(cursor, factor);
            CHECK(image.zoom() == doctest::Approx(before * factor));
            checkNear(under(image, cursor), held);
        }
        CHECK_FALSE(image.fitted());
    }

    TEST_CASE("a cursor beside the image zooms around the image's nearest point")
    {
        ImageZoom image;
        image.update({ 400.0f, 300.0f }, { 100.0f, 300.0f }); // From x 150 to 250
        image.zoomAround({ 10.0f, 150.0f }, 2.0f);
        checkNear(image.rect().min, { 150.0f, -150.0f });
    }

    TEST_CASE("zooming stops at its limits and never turns around there")
    {
        ImageZoom image;
        image.update({ 400.0f, 400.0f }, { 4000.0f, 4000.0f });
        for (int i = 0; i < 100; ++i)
            image.zoomAround({ 200.0f, 200.0f }, 1.5f);
        CHECK(image.zoom() == doctest::Approx(64.0f));
        for (int i = 0; i < 100; ++i)
            image.zoomAround({ 200.0f, 200.0f }, 0.5f);
        CHECK(image.zoom() == doctest::Approx(0.0125f)); // An eighth of the fitted 0.1

        // One texel fitted is larger than the limit: zooming in leaves it
        ImageZoom texel;
        texel.update({ 400.0f, 400.0f }, { 1.0f, 1.0f });
        texel.zoomAround({ 200.0f, 200.0f }, 1.5f);
        CHECK(texel.zoom() == doctest::Approx(400.0f));
        CHECK(texel.fitted());
    }

    TEST_CASE("zooming out at the view's edge leaves a part of the image in the view")
    {
        ImageZoom image;
        image.update({ 400.0f, 300.0f }, { 400.0f, 300.0f });
        image.pan({ -5000.0f, 0.0f }); // Its right 32 pixels are left
        for (int i = 0; i < 20; ++i)
            image.zoomAround({ 2.0f, 150.0f }, 0.8f);
        CHECK(image.zoom() == doctest::Approx(0.125f));
        CHECK(image.rect().min.x + image.rect().size.x == doctest::Approx(32.0f));
    }

    TEST_CASE("1:1 shows a texel per pixel in the middle, and Fit goes back")
    {
        ImageZoom image;
        image.update({ 400.0f, 300.0f }, { 1000.0f, 1000.0f });
        image.pan({ 50.0f, 0.0f });
        image.showActualSize();
        CHECK(image.zoom() == 1.0f);
        checkNear(image.rect().min, { -300.0f, -350.0f });
        checkNear(image.rect().size, { 1000.0f, 1000.0f });
        image.update({ 600.0f, 300.0f }, { 1000.0f, 1000.0f });
        CHECK(image.zoom() == 1.0f);
        checkNear(image.rect().min, { -200.0f, -350.0f });

        image.fit();
        CHECK(image.fitted());
        CHECK(image.zoom() == doctest::Approx(0.3f));
        checkNear(image.rect().min, { 150.0f, 0.0f });
    }

    TEST_CASE("a pan moves the image and leaves a part of it in the view")
    {
        ImageZoom image;
        image.update({ 400.0f, 300.0f }, { 400.0f, 300.0f });
        image.pan({ 30.0f, -20.0f });
        CHECK_FALSE(image.fitted());
        checkNear(image.rect().min, { 30.0f, -20.0f });

        image.pan({ 5000.0f, -5000.0f });
        checkNear(image.rect().min, { 368.0f, -268.0f });
        // Also as the view shrinks
        image.update({ 100.0f, 300.0f }, { 400.0f, 300.0f });
        CHECK(image.rect().min.x < 100.0f);
    }
}
