#include <doctest/doctest.h>

import std;
import aegis.render_passes;

namespace
{
using aegis::render_passes::exposureHistogramBins;
using aegis::render_passes::FrameScene;
using aegis::render_passes::middleGrey;
using Bins = std::array<std::uint32_t, exposureHistogramBins>;

// The centre of 'bin' in EV over the range -8 to 8 (16 EV, 1/16 EV per bin).
auto centre(std::uint32_t bin) -> float
{
    return -8.0f + (static_cast<float>(bin) + 0.5f) / 16.0f;
}
}

TEST_SUITE("render_passes::detail::exposureHistogramBin")
{
    using aegis::render_passes::detail::exposureHistogramBin;

    TEST_CASE("splits the range evenly by log2 luminance")
    {
        // 16 EV over 256 bins: 16 bins per EV.
        CHECK(exposureHistogramBin(1.0f, -8.0f, 8.0f) == 128);
        CHECK(exposureHistogramBin(2.0f, -8.0f, 8.0f) == 144);
        CHECK(exposureHistogramBin(0.5f, -8.0f, 8.0f) == 112);
        CHECK(exposureHistogramBin(std::exp2(-7.99f), -8.0f, 8.0f) == 0);
    }

    TEST_CASE("counts black and anything below the range in the first bin, above it in the last")
    {
        CHECK(exposureHistogramBin(0.0f, -8.0f, 8.0f) == 0);
        CHECK(exposureHistogramBin(-1.0f, -8.0f, 8.0f) == 0);
        CHECK(exposureHistogramBin(1e-6f, -8.0f, 8.0f) == 0);
        CHECK(exposureHistogramBin(256.0f, -8.0f, 8.0f) == 255);
        CHECK(exposureHistogramBin(1e9f, -8.0f, 8.0f) == 255);
    }

    TEST_CASE("an empty range splits what lies above and below its minimum")
    {
        CHECK(exposureHistogramBin(0.5f, 2.0f, 2.0f) == 0);
        CHECK(exposureHistogramBin(8.0f, 2.0f, 2.0f) == 255);
        CHECK(exposureHistogramBin(1.0f, 2.0f, -2.0f) == 0);
    }
}

TEST_SUITE("render_passes::detail::meteredExposure")
{
    using aegis::render_passes::detail::meteredExposure;

    TEST_CASE("pixels in one bin meter at its centre")
    {
        Bins bins{};
        bins[100] = 1000;
        CHECK(meteredExposure(bins, -8.0f, 8.0f) == doctest::Approx(centre(100)));
    }

    TEST_CASE("averages the bins by their counts")
    {
        Bins bins{};
        bins[100] = 500;
        bins[140] = 500;
        CHECK(meteredExposure(bins, -8.0f, 8.0f) == doctest::Approx((centre(100) + centre(140)) / 2.0f));
    }

    TEST_CASE("leaves out the darkest and brightest five percent")
    {
        // A few very dark and very bright pixels (a black corner, the sun) don't move the average.
        Bins bins{};
        bins[0] = 40;
        bins[128] = 920;
        bins[255] = 40;
        CHECK(meteredExposure(bins, -8.0f, 8.0f) == doctest::Approx(centre(128)));
    }

    TEST_CASE("a bin on the edge of the trimmed part counts in part")
    {
        // 100 pixels: the darkest 5 and brightest 5 go. Of bin 10's 10 pixels, 5 count; of bin 20's 90, 85.
        Bins bins{};
        bins[10] = 10;
        bins[20] = 90;
        CHECK(meteredExposure(bins, -8.0f, 8.0f) == doctest::Approx((5.0f * centre(10) + 85.0f * centre(20)) / 90.0f));
    }

    TEST_CASE("an empty histogram meters the middle of the range")
    {
        const Bins bins{};
        CHECK(meteredExposure(bins, -8.0f, 8.0f) == doctest::Approx(0.0f));
        CHECK(meteredExposure(bins, -2.0f, 6.0f) == doctest::Approx(2.0f));
    }
}

TEST_SUITE("render_passes::detail::targetExposure")
{
    using aegis::render_passes::detail::targetExposure;

    TEST_CASE("maps the metered luminance to middle grey")
    {
        const FrameScene::PostProcess settings;
        CHECK(targetExposure(0.0f, settings) == doctest::Approx(middleGrey));
        CHECK(targetExposure(2.0f, settings) == doctest::Approx(middleGrey / 4.0f));
        CHECK(targetExposure(-3.0f, settings) == doctest::Approx(middleGrey * 8.0f));
    }

    TEST_CASE("compensation adds EV")
    {
        CHECK(targetExposure(0.0f, { .exposureCompensation = 1.0f }) == doctest::Approx(middleGrey * 2.0f));
        CHECK(targetExposure(0.0f, { .exposureCompensation = -2.0f }) == doctest::Approx(middleGrey / 4.0f));
    }

    TEST_CASE("clamps the metered luminance to the range")
    {
        const FrameScene::PostProcess settings{ .minExposure = -2.0f, .maxExposure = 3.0f };
        CHECK(targetExposure(-6.0f, settings) == doctest::Approx(middleGrey * 4.0f));
        CHECK(targetExposure(10.0f, settings) == doctest::Approx(middleGrey / 8.0f));
    }
}

TEST_SUITE("render_passes::detail::exposureAdaptation")
{
    using aegis::render_passes::detail::adaptExposure;
    using aegis::render_passes::detail::exposureAdaptation;

    TEST_CASE("steps exponentially by the delta time at each direction's speed")
    {
        const FrameScene::PostProcess settings{ .adaptationSpeedUp = 3.0f, .adaptationSpeedDown = 1.0f };
        const auto step = exposureAdaptation(0.1f, settings, false);
        CHECK(step.brighter == doctest::Approx(1.0f - std::exp(-0.3f)));
        CHECK(step.darker == doctest::Approx(1.0f - std::exp(-0.1f)));
    }

    TEST_CASE("no time or no speed keeps the exposure")
    {
        const auto still = exposureAdaptation(0.0f, {}, false);
        CHECK(still.brighter == 0.0f);
        CHECK(still.darker == 0.0f);
        const auto stopped = exposureAdaptation(0.5f, { .adaptationSpeedUp = 0.0f, .adaptationSpeedDown = -1.0f }, false);
        CHECK(stopped.brighter == 0.0f);
        CHECK(stopped.darker == 0.0f);
    }

    TEST_CASE("snapping steps all the way")
    {
        const auto snapped = exposureAdaptation(0.0f, {}, true);
        CHECK(snapped.brighter == 1.0f);
        CHECK(snapped.darker == 1.0f);
        CHECK(adaptExposure(std::numeric_limits<float>::quiet_NaN(), 0.5f, snapped) == 0.5f);
    }

    TEST_CASE("moves in log2 space, at the brighter speed towards a lower exposure")
    {
        const aegis::render_passes::detail::ExposureAdaptation step{ .brighter = 0.5f, .darker = 0.25f };
        // From 4 down to 1 is two stops; half of it lands on 2.
        CHECK(adaptExposure(4.0f, 1.0f, step) == doctest::Approx(2.0f));
        // From 1 up to 16 is four stops; a quarter of it lands on 2.
        CHECK(adaptExposure(1.0f, 16.0f, step) == doctest::Approx(2.0f));
        CHECK(adaptExposure(1.0f, 1.0f, step) == doctest::Approx(1.0f));
    }

    TEST_CASE("frames converge on the target")
    {
        // Three seconds at 60 frames per second and the default speeds: well past e^-3 of the way left.
        const FrameScene::PostProcess settings;
        float exposure{ 1.0f };
        for (int frame = 0; frame < 180; ++frame)
            exposure = adaptExposure(exposure, 0.125f, exposureAdaptation(1.0f / 60.0f, settings, false));
        CHECK(std::abs(std::log2(exposure / 0.125f)) < 0.01f);
    }
}
