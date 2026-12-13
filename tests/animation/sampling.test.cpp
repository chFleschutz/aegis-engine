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
}
