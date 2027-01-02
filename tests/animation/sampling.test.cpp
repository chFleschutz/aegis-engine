#include <doctest/doctest.h>

import std;
import aegis.animation;
import aegis.assets.data;
import aegis.math;

namespace
{
using namespace aegis;
using assets::AnimationChannel;
using assets::AnimationInterpolation;
using assets::AnimationProperty;

auto near(const math::Float3& a, const math::Float3& b, float tolerance = 1e-5f) -> bool
{
    return math::length(a - b) <= tolerance;
}

// Equal rotations, whichever sign the quaternions have
auto near(const math::Quat& a, const math::Quat& b, float tolerance = 1e-5f) -> bool
{
    return std::abs(std::abs(math::dot(a, b)) - 1.0f) <= tolerance;
}

auto vectorChannel(AnimationInterpolation interpolation, std::vector<float> times, std::vector<math::Float3> values) -> AnimationChannel
{
    return AnimationChannel{ .target = "node", .property = AnimationProperty::Translation, .interpolation = interpolation, .times = std::move(times), .vectors = std::move(values), .rotations = {} };
}

auto rotationChannel(AnimationInterpolation interpolation, std::vector<float> times, std::vector<math::Quat> values) -> AnimationChannel
{
    return AnimationChannel{ .target = "node", .property = AnimationProperty::Rotation, .interpolation = interpolation, .times = std::move(times), .vectors = {}, .rotations = std::move(values) };
}

auto aroundZ(float degrees) -> math::Quat
{
    return math::Quat::fromAxisAngle(math::Float3{ 0.0f, 0.0f, 1.0f }, math::radians(degrees));
}

// Whether the stretch a step covered holds 'seconds' (ClipStep's rule)
auto passes(const animation::ClipStep& step, bool forwards, float seconds) -> bool
{
    const bool afterFrom = forwards ? seconds > step.from : seconds < step.from;
    const bool upToTime = forwards ? seconds <= step.time : seconds >= step.time;
    return step.wrapped ? afterFrom || upToTime : afterFrom && upToTime;
}
}

TEST_SUITE("animation")
{
    TEST_CASE("Animation sampling of a step channel holds each key until the next")
    {
        const auto channel = vectorChannel(AnimationInterpolation::Step, { 0.0f, 1.0f, 2.0f }, { { 1.0f, 0.0f, 0.0f }, { 2.0f, 0.0f, 0.0f }, { 3.0f, 0.0f, 0.0f } });
        CHECK(near(animation::sampleVector(channel, 0.0f), { 1.0f, 0.0f, 0.0f }));
        CHECK(near(animation::sampleVector(channel, 0.99f), { 1.0f, 0.0f, 0.0f }));
        CHECK(near(animation::sampleVector(channel, 1.0f), { 2.0f, 0.0f, 0.0f }));
        CHECK(near(animation::sampleVector(channel, 1.5f), { 2.0f, 0.0f, 0.0f }));
        CHECK(near(animation::sampleVector(channel, 2.0f), { 3.0f, 0.0f, 0.0f }));
    }

    TEST_CASE("Animation sampling of a linear channel interpolates between keys and holds the ends")
    {
        const auto channel = vectorChannel(AnimationInterpolation::Linear, { 1.0f, 3.0f }, { { 0.0f, 0.0f, 0.0f }, { 4.0f, 2.0f, 0.0f } });
        CHECK(near(animation::sampleVector(channel, 1.0f), { 0.0f, 0.0f, 0.0f }));
        CHECK(near(animation::sampleVector(channel, 2.0f), { 2.0f, 1.0f, 0.0f }));
        CHECK(near(animation::sampleVector(channel, 2.5f), { 3.0f, 1.5f, 0.0f }));
        CHECK(near(animation::sampleVector(channel, 3.0f), { 4.0f, 2.0f, 0.0f }));
        // Before the first key the first value, after the last the last
        CHECK(near(animation::sampleVector(channel, 0.0f), { 0.0f, 0.0f, 0.0f }));
        CHECK(near(animation::sampleVector(channel, 9.0f), { 4.0f, 2.0f, 0.0f }));
    }

    TEST_CASE("Animation sampling of a linear rotation channel slerps")
    {
        const auto channel = rotationChannel(AnimationInterpolation::Linear, { 0.0f, 1.0f }, { aroundZ(0.0f), aroundZ(90.0f) });
        CHECK(near(animation::sampleRotation(channel, 0.0f), aroundZ(0.0f)));
        CHECK(near(animation::sampleRotation(channel, 0.5f), aroundZ(45.0f)));
        CHECK(near(animation::sampleRotation(channel, 0.25f), aroundZ(22.5f)));
        CHECK(near(animation::sampleRotation(channel, 1.0f), aroundZ(90.0f)));
    }

    TEST_CASE("Animation sampling of a step rotation channel holds each key")
    {
        const auto channel = rotationChannel(AnimationInterpolation::Step, { 0.0f, 1.0f }, { aroundZ(10.0f), aroundZ(80.0f) });
        CHECK(near(animation::sampleRotation(channel, 0.7f), aroundZ(10.0f)));
        CHECK(near(animation::sampleRotation(channel, 1.2f), aroundZ(80.0f)));
    }

    TEST_CASE("Animation sampling of a cubic spline channel uses Hermite with the stored tangents")
    {
        // Keys at 0 and 2 seconds with values 0 and 1 (in x); in-tangent, value, out-tangent per key
        const math::Float3 zero{ 0.0f };
        const math::Float3 slope{ 0.5f, 0.0f, 0.0f };
        SUBCASE("at the keys it is the keys' values")
        {
            const auto channel = vectorChannel(AnimationInterpolation::CubicSpline, { 0.0f, 2.0f }, { zero, zero, slope, slope, { 1.0f, 0.0f, 0.0f }, zero });
            CHECK(near(animation::sampleVector(channel, 0.0f), zero));
            CHECK(near(animation::sampleVector(channel, 2.0f), { 1.0f, 0.0f, 0.0f }));
        }
        SUBCASE("zero tangents ease in and out")
        {
            const auto channel = vectorChannel(AnimationInterpolation::CubicSpline, { 0.0f, 2.0f }, { zero, zero, zero, zero, { 1.0f, 0.0f, 0.0f }, zero });
            // s = 0.25: 3s² - 2s³
            CHECK(near(animation::sampleVector(channel, 0.5f), { 0.15625f, 0.0f, 0.0f }));
            CHECK(near(animation::sampleVector(channel, 1.0f), { 0.5f, 0.0f, 0.0f }));
        }
        SUBCASE("tangents of the straight line's slope give the straight line")
        {
            // The tangents are per second, scaled by the segment's 2 seconds
            const auto channel = vectorChannel(AnimationInterpolation::CubicSpline, { 0.0f, 2.0f }, { slope, zero, slope, slope, { 1.0f, 0.0f, 0.0f }, slope });
            CHECK(near(animation::sampleVector(channel, 0.5f), { 0.25f, 0.0f, 0.0f }));
            CHECK(near(animation::sampleVector(channel, 1.5f), { 0.75f, 0.0f, 0.0f }));
        }
    }

    TEST_CASE("Animation sampling of a cubic spline rotation channel normalizes")
    {
        const auto zero = math::Quat::fromXyzw(0.0f, 0.0f, 0.0f, 0.0f);
        const auto channel = rotationChannel(AnimationInterpolation::CubicSpline, { 0.0f, 1.0f }, { zero, aroundZ(0.0f), zero, zero, aroundZ(90.0f), zero });
        const auto middle = animation::sampleRotation(channel, 0.5f);
        CHECK(math::length(middle) == doctest::Approx(1.0f));
        // Symmetric keys and zero tangents: halfway between the two rotations
        CHECK(near(middle, aroundZ(45.0f), 1e-4f));
        CHECK(near(animation::sampleRotation(channel, 1.0f), aroundZ(90.0f)));
    }

    TEST_CASE("Animation sampling at equal key times takes the later key")
    {
        const auto channel = vectorChannel(AnimationInterpolation::Linear, { 0.0f, 1.0f, 1.0f, 2.0f }, { { 0.0f, 0.0f, 0.0f }, { 1.0f, 0.0f, 0.0f }, { 5.0f, 0.0f, 0.0f }, { 6.0f, 0.0f, 0.0f } });
        CHECK(near(animation::sampleVector(channel, 0.5f), { 0.5f, 0.0f, 0.0f }));
        CHECK(near(animation::sampleVector(channel, 1.0f), { 5.0f, 0.0f, 0.0f }));
        CHECK(near(animation::sampleVector(channel, 1.5f), { 5.5f, 0.0f, 0.0f }));
    }

    TEST_CASE("Animation channels whose values don't fit their keys are not valid")
    {
        CHECK(animation::isValid(vectorChannel(AnimationInterpolation::Linear, { 0.0f, 1.0f }, { {}, {} })));
        CHECK_FALSE(animation::isValid(vectorChannel(AnimationInterpolation::Linear, { 0.0f, 1.0f }, { {} })));
        CHECK_FALSE(animation::isValid(vectorChannel(AnimationInterpolation::CubicSpline, { 0.0f, 1.0f }, { {}, {} })));
        CHECK_FALSE(animation::isValid(vectorChannel(AnimationInterpolation::Linear, {}, {})));
        // A rotation's keys are in rotations
        CHECK_FALSE(animation::isValid(rotationChannel(AnimationInterpolation::Linear, { 0.0f }, {})));
        CHECK(animation::isValid(rotationChannel(AnimationInterpolation::Linear, { 0.0f }, { aroundZ(0.0f) })));
    }

    TEST_CASE("Animation clip time wraps when looping and clamps when not")
    {
        CHECK(animation::clipTime(0.5f, 2.0f, true) == doctest::Approx(0.5f));
        CHECK(animation::clipTime(2.5f, 2.0f, true) == doctest::Approx(0.5f));
        CHECK(animation::clipTime(6.25f, 2.0f, true) == doctest::Approx(0.25f));
        CHECK(animation::clipTime(-0.5f, 2.0f, true) == doctest::Approx(1.5f));
        CHECK(animation::clipTime(2.5f, 2.0f, false) == doctest::Approx(2.0f));
        CHECK(animation::clipTime(-1.0f, 2.0f, false) == doctest::Approx(0.0f));
        CHECK(animation::clipTime(3.0f, 0.0f, true) == doctest::Approx(0.0f));
    }

    TEST_CASE("Animation clip step that wraps covers the clip's end and goes on from its start")
    {
        const auto inside = animation::advanceClip(0.5f, 0.25f, 2.0f, 2.0f, true);
        CHECK(inside.time == doctest::Approx(1.0f));
        CHECK(inside.from == doctest::Approx(0.5f));
        CHECK_FALSE(inside.wrapped);
        CHECK_FALSE(inside.ended);

        const auto over = animation::advanceClip(1.75f, 0.5f, 1.0f, 2.0f, true);
        CHECK(over.time == doctest::Approx(0.25f));
        CHECK(over.from == doctest::Approx(1.75f));
        CHECK(over.wrapped);
        CHECK_FALSE(over.ended);

        // Onto the end: the clip's start, which it passes with the end
        const auto onto = animation::advanceClip(1.5f, 0.5f, 1.0f, 2.0f, true);
        CHECK(onto.time == doctest::Approx(0.0f));
        CHECK(onto.wrapped);
        CHECK(passes(onto, true, 2.0f));
        CHECK(passes(onto, true, 0.0f));
        CHECK_FALSE(passes(onto, true, 1.5f));
    }

    TEST_CASE("Animation clip step that reaches the end of a clip that doesn't loop stops there")
    {
        const auto before = animation::advanceClip(1.0f, 0.5f, 1.0f, 2.0f, false);
        CHECK(before.time == doctest::Approx(1.5f));
        CHECK_FALSE(before.ended);

        const auto past = animation::advanceClip(1.5f, 1.0f, 1.0f, 2.0f, false);
        CHECK(past.time == doctest::Approx(2.0f));
        CHECK(past.from == doctest::Approx(1.5f));
        CHECK(past.ended);
        CHECK_FALSE(past.wrapped);

        CHECK(animation::advanceClip(1.5f, 0.5f, 1.0f, 2.0f, false).ended);
        // A clip of no duration is at its end at once
        CHECK(animation::advanceClip(0.0f, 0.5f, 1.0f, 0.0f, false).ended);
    }

    TEST_CASE("Animation clip step backwards covers the clip towards its start")
    {
        const auto inside = animation::advanceClip(1.5f, 0.5f, -1.0f, 2.0f, true);
        CHECK(inside.time == doctest::Approx(1.0f));
        CHECK(inside.from == doctest::Approx(1.5f));
        CHECK_FALSE(inside.wrapped);

        const auto over = animation::advanceClip(0.25f, 0.5f, -1.0f, 2.0f, true);
        CHECK(over.time == doctest::Approx(1.75f));
        CHECK(over.from == doctest::Approx(0.25f));
        CHECK(over.wrapped);

        // It starts at the duration, looping too
        const auto first = animation::advanceClip(2.0f, 0.5f, -1.0f, 2.0f, true);
        CHECK(first.time == doctest::Approx(1.5f));
        CHECK(first.from == doctest::Approx(2.0f));
        CHECK_FALSE(first.wrapped);

        const auto past = animation::advanceClip(0.25f, 0.5f, -1.0f, 2.0f, false);
        CHECK(past.time == doctest::Approx(0.0f));
        CHECK(past.from == doctest::Approx(0.25f));
        CHECK(past.ended);
        CHECK_FALSE(animation::advanceClip(2.0f, 0.5f, -1.0f, 2.0f, false).ended);
    }

    TEST_CASE("Animation clip step longer than the clip covers it once")
    {
        const auto looping = animation::advanceClip(0.5f, 3.0f, 1.5f, 1.0f, true);
        CHECK(looping.time == doctest::Approx(0.0f));
        const auto backwards = animation::advanceClip(0.5f, 2.75f, -1.0f, 1.0f, true);
        CHECK(backwards.time == doctest::Approx(0.75f));
        for (const float seconds : { 0.0f, 0.25f, 0.5f, 0.6f, 0.75f, 1.0f })
        {
            CAPTURE(seconds);
            CHECK(passes(looping, true, seconds));
            CHECK(passes(backwards, false, seconds));
        }

        // So does one exactly as long, from any start
        for (const float start : { 0.0f, 0.5f, 1.0f })
        {
            for (const float speed : { 1.0f, -1.0f })
            {
                CAPTURE(start);
                CAPTURE(speed);
                const auto exact = animation::advanceClip(start, 1.0f, speed, 1.0f, true);
                for (const float seconds : { 0.0f, 0.25f, 0.5f, 1.0f })
                    CHECK(passes(exact, speed > 0.0f, seconds));
            }
        }

        const auto once = animation::advanceClip(0.5f, 3.0f, 1.0f, 1.0f, false);
        CHECK(once.time == doctest::Approx(1.0f));
        CHECK(once.from == doctest::Approx(0.5f));
        CHECK(once.ended);
    }

    TEST_CASE("Animation clip step of no seconds covers nothing and knows which end it plays towards")
    {
        for (const float start : { 0.0f, 0.5f, 1.0f })
        {
            for (const float speed : { 1.0f, -1.0f })
            {
                CAPTURE(start);
                CAPTURE(speed);
                const auto step = animation::advanceClip(start, 0.0f, speed, 1.0f, true);
                for (const float seconds : { 0.0f, 0.5f, 1.0f })
                    CHECK_FALSE(passes(step, speed > 0.0f, seconds));
            }
        }
        // A clip played backwards starts at its duration, which is not the end it plays towards
        CHECK_FALSE(animation::advanceClip(1.0f, 0.0f, -1.0f, 1.0f, false).ended);
        CHECK(animation::advanceClip(1.0f, 0.0f, 1.0f, 1.0f, false).ended);
        // Nor does a looping clip of no duration move
        CHECK_FALSE(passes(animation::advanceClip(0.0f, 0.5f, 1.0f, 0.0f, true), true, 0.0f));
    }

    TEST_CASE("Animation clip steps pass each time once per loop")
    {
        constexpr float DURATION{ 0.7f };
        constexpr int LOOPS{ 50 };
        for (const float framesPerSecond : { 30.0f, 60.0f, 144.0f })
        {
            for (const float speed : { 1.0f, -1.0f })
            {
                CAPTURE(framesPerSecond);
                CAPTURE(speed);
                float time = speed > 0.0f ? 0.0f : DURATION;
                int wraps = 0;
                std::array<int, 3> passed{};
                for (int frame = 0; frame < 10000 && wraps < LOOPS; ++frame)
                {
                    const auto step = animation::advanceClip(time, 1.0f / framesPerSecond, speed, DURATION, true);
                    CHECK(step.from == time);
                    time = step.time;
                    // Count whole loops only, up to the wrap
                    const std::array times{ 0.1f, 0.35f, 0.6f };
                    for (std::size_t index = 0; index < times.size(); ++index)
                        passed[index] += passes(step, speed > 0.0f, times[index]) ? 1 : 0;
                    wraps += step.wrapped ? 1 : 0;
                }
                CHECK(passed == std::array{ LOOPS, LOOPS, LOOPS });
            }
        }
    }
}
