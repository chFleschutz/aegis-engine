#include <doctest/doctest.h>

import std;
import aegis.core;
import aegis.math;
import aegis.render_passes;
import aegis.render_passes.scene;
import aegis.rhi;

namespace math = aegis::math;

namespace
{
using aegis::render_passes::ColorGradingSteps;
using aegis::render_passes::colorGradingSteps;
using aegis::render_passes::colorLutSize;
using aegis::render_passes::FrameScene;
using aegis::render_passes::whiteBalance;

// The color white (1, 1, 1) takes on under 'temperature' and 'tint'
auto whiteUnder(float temperature, float tint) -> math::Float3
{
    return whiteBalance(temperature, tint) * math::Float3{ 1.0f };
}
}

TEST_SUITE("render_passes::whiteBalance")
{
    TEST_CASE("6500 K with no tint is the identity")
    {
        CHECK(math::nearlyEqual(whiteBalance(6500.0f, 0.0f), math::Float3x3::identity(), 1e-3f));
    }

    TEST_CASE("a lower temperature raises red over blue")
    {
        for (const float temperature : { 1500.0f, 3000.0f, 5000.0f })
        {
            CAPTURE(temperature);
            const auto white = whiteUnder(temperature, 0.0f);
            CHECK(white.x > white.z);
        }
        // Further from 6500 K, warmer
        CHECK(whiteUnder(3000.0f, 0.0f).x / whiteUnder(3000.0f, 0.0f).z > whiteUnder(5000.0f, 0.0f).x / whiteUnder(5000.0f, 0.0f).z);
    }

    TEST_CASE("a higher temperature raises blue over red")
    {
        for (const float temperature : { 8000.0f, 10000.0f, 15000.0f })
        {
            CAPTURE(temperature);
            const auto white = whiteUnder(temperature, 0.0f);
            CHECK(white.z > white.x);
        }
    }

    TEST_CASE("a positive tint lowers green and a negative one raises it")
    {
        const auto magenta = whiteUnder(6500.0f, 1.0f);
        CHECK(magenta.y < magenta.x);
        CHECK(magenta.y < magenta.z);
        const auto green = whiteUnder(6500.0f, -1.0f);
        CHECK(green.y > green.x);
        CHECK(green.y > green.z);
    }

    TEST_CASE("keeps white's luminance")
    {
        // The adapted white has a Y of 1, as D65 has: only its color changes
        for (const float temperature : { 2000.0f, 6500.0f, 12000.0f })
        {
            CAPTURE(temperature);
            const auto white = whiteUnder(temperature, 0.5f);
            CHECK(math::dot(white, math::Float3{ 0.2126f, 0.7152f, 0.0722f }) == doctest::Approx(1.0f).epsilon(1e-3));
        }
    }
}

TEST_SUITE("render_passes::colorGradingSteps")
{
    TEST_CASE("the defaults run no step")
    {
        CHECK(colorGradingSteps(FrameScene::PostProcess{}) == ColorGradingSteps::None);
    }

    TEST_CASE("each setting off its neutral value runs its step only")
    {
        const auto steps = [](FrameScene::PostProcess settings) { return colorGradingSteps(settings); };
        CHECK(steps({ .temperature = 5000.0f }) == ColorGradingSteps::WhiteBalance);
        CHECK(steps({ .tint = 0.2f }) == ColorGradingSteps::WhiteBalance);
        CHECK(steps({ .colorFilter = math::Float3{ 1.0f, 0.9f, 1.0f } }) == ColorGradingSteps::WhiteBalance);
        CHECK(steps({ .contrast = 1.2f }) == ColorGradingSteps::Contrast);
        CHECK(steps({ .saturation = 0.5f }) == ColorGradingSteps::Saturation);
        CHECK(steps({ .vignetteIntensity = 0.3f }) == ColorGradingSteps::Vignette);
        // The smoothness shapes a vignette, and alone makes none
        CHECK(steps({ .vignetteSmoothness = 0.2f }) == ColorGradingSteps::None);
    }

    TEST_CASE("a color lookup table runs its step unless its intensity is 0")
    {
        const auto steps = [](FrameScene::PostProcess settings) { return colorGradingSteps(settings); };
        const aegis::rhi::TextureDescriptor table{};
        CHECK(steps({ .colorLut = table, .colorLutSize = 32 }) == ColorGradingSteps::ColorLut);
        CHECK(steps({ .colorLut = table, .colorLutSize = 32, .colorLutIntensity = 0.0f }) == ColorGradingSteps::None);
        // A size or an intensity alone names no table
        CHECK(steps({ .colorLutSize = 32 }) == ColorGradingSteps::None);
        CHECK(steps({ .colorLutIntensity = 0.5f }) == ColorGradingSteps::None);
    }

    TEST_CASE("runs every step whose setting is off neutral")
    {
        const auto steps = colorGradingSteps({ .temperature = 4000.0f, .saturation = 0.8f, .vignetteIntensity = 0.5f });
        CHECK(aegis::core::hasFlag(steps, ColorGradingSteps::WhiteBalance));
        CHECK_FALSE(aegis::core::hasFlag(steps, ColorGradingSteps::Contrast));
        CHECK(aegis::core::hasFlag(steps, ColorGradingSteps::Saturation));
        CHECK(aegis::core::hasFlag(steps, ColorGradingSteps::Vignette));
    }
}

TEST_SUITE("render_passes::colorLutSize")
{
    TEST_CASE("is N for an N squared by N image")
    {
        CHECK(colorLutSize({ 1024, 32 }) == 32u);
        CHECK(colorLutSize({ 256, 16 }) == 16u);
        CHECK(colorLutSize({ 4, 2 }) == 2u);
        CHECK(colorLutSize({ 4096, 64 }) == 64u);
    }

    TEST_CASE("is none for any other extent")
    {
        CHECK_FALSE(colorLutSize({ 1024, 1024 }).has_value());
        CHECK_FALSE(colorLutSize({ 100, 12 }).has_value());
        CHECK_FALSE(colorLutSize({ 32, 1024 }).has_value());
        CHECK_FALSE(colorLutSize({ 1, 1 }).has_value());
        CHECK_FALSE(colorLutSize({ 0, 0 }).has_value());
        CHECK_FALSE(colorLutSize({ 16641, 129 }).has_value()); // Past 64
        CHECK_FALSE(colorLutSize({ 9025, 95 }).has_value());
    }
}
