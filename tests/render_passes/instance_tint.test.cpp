#include <doctest/doctest.h>

import std;
import aegis.math;
import aegis.render_passes.scene;

TEST_SUITE("render_passes::InstanceTint")
{
    namespace math = aegis::math;
    using aegis::render_passes::InstanceTint;
    using aegis::render_passes::maxTintEmissive;
    using aegis::render_passes::tintColor;
    using aegis::render_passes::tintEmissive;
    using aegis::render_passes::toInstanceTint;

    const math::Float3 white{ 1.0f };
    const math::Float3 dark{ 0.0f };

    TEST_CASE("the neutral color and emissive pack to the default and unpack exactly")
    {
        CHECK(toInstanceTint(white, dark) == InstanceTint{});
        CHECK(tintColor(InstanceTint{}) == white);
        CHECK(tintEmissive(InstanceTint{}) == dark);
    }

    TEST_CASE("the color has red in the lowest of its 10 bits per channel")
    {
        CHECK(toInstanceTint({ 1.0f, 0.0f, 0.0f }, dark).color == 0x3ffu);
        CHECK(toInstanceTint({ 0.0f, 1.0f, 0.0f }, dark).color == 0x3ffu << 10);
        CHECK(toInstanceTint({ 0.0f, 0.0f, 1.0f }, dark).color == 0x3ffu << 20);
        CHECK(tintColor(toInstanceTint({ 1.0f, 0.0f, 1.0f }, dark)) == math::Float3{ 1.0f, 0.0f, 1.0f });
    }

    TEST_CASE("the color unpacks to the nearest of its 1024 steps")
    {
        for (int i = 0; i <= 5000; ++i)
        {
            const float value = static_cast<float>(i) / 5000.0f;
            const auto color = tintColor(toInstanceTint({ value, 1.0f - value, 0.5f }, dark));
            CHECK(std::abs(color.x - value) <= 0.5f / 1023.0f + 1e-6f);
            CHECK(std::abs(color.y - (1.0f - value)) <= 0.5f / 1023.0f + 1e-6f);
            CHECK(toInstanceTint(color, dark).color == toInstanceTint({ value, 1.0f - value, 0.5f }, dark).color);
        }
    }

    TEST_CASE("the emissive has red in the lowest of its 9 bits per channel, below the shared exponent")
    {
        // 1 is 256 / 2^8, the exponent biased by 24
        constexpr std::uint32_t exponent = 16u << 27;
        CHECK(toInstanceTint(white, { 1.0f, 0.0f, 0.0f }).emissive == (256u | exponent));
        CHECK(toInstanceTint(white, { 0.0f, 1.0f, 0.0f }).emissive == (256u << 9 | exponent));
        CHECK(toInstanceTint(white, { 0.0f, 0.0f, 1.0f }).emissive == (256u << 18 | exponent));
        CHECK(tintEmissive(toInstanceTint(white, { 4.0f, 0.5f, 0.25f })) == math::Float3{ 4.0f, 0.5f, 0.25f });
    }

    TEST_CASE("the emissive keeps 9 bits of its brightest channel over its whole range, the others as exact as that one")
    {
        for (float value = 1e-3f; value < maxTintEmissive; value *= 1.013f)
        {
            CAPTURE(value);
            const auto emissive = tintEmissive(toInstanceTint(white, { value * 0.1f, value, value * 0.7f }));
            const float error = value / 512.0f;
            CHECK(std::abs(emissive.x - value * 0.1f) <= error);
            CHECK(std::abs(emissive.y - value) <= error);
            CHECK(std::abs(emissive.z - value * 0.7f) <= error);
        }
        // Rounded up to 512 of its 9 bits, it takes the next exponent
        CHECK(tintEmissive(toInstanceTint(white, { 0.9999f, 0.0f, 0.0f })) == math::Float3{ 1.0f, 0.0f, 0.0f });
        // Too dark for the smallest exponent: nothing is added, and nothing but that differs from the default
        CHECK(toInstanceTint(white, math::Float3{ 1e-9f }) == InstanceTint{});
    }

    TEST_CASE("a channel out of range is clamped and the others stay")
    {
        CHECK(tintColor(toInstanceTint({ 2.0f, -1.0f, 1.0f }, dark)) == math::Float3{ 1.0f, 0.0f, 1.0f });
        CHECK(tintEmissive(toInstanceTint(white, { 1e9f, -3.0f, 0.0f })) == math::Float3{ maxTintEmissive, 0.0f, 0.0f });
    }

    TEST_CASE("a channel that is not finite is the neutral one and the others stay")
    {
        for (const float bad : { std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity() })
        {
            CAPTURE(bad);
            CHECK(toInstanceTint(math::Float3{ bad }, math::Float3{ bad }) == InstanceTint{});
            CHECK(tintColor(toInstanceTint({ 0.0f, bad, 0.0f }, dark)) == math::Float3{ 0.0f, 1.0f, 0.0f });
            CHECK(tintEmissive(toInstanceTint(white, { 2.0f, bad, 1.0f })) == math::Float3{ 2.0f, 0.0f, 1.0f });
        }
    }
}
