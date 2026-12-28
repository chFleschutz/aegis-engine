#include <doctest/doctest.h>

import std;
import aegis.particles;

using aegis::particles::detail::Random;

TEST_SUITE("particles::detail::Random")
{
    TEST_CASE("gives the numbers of PCG's reference implementation")
    {
        // The first round of pcg32-demo, seeded with (42, 54)
        Random random{ 42 };
        for (const std::uint32_t expected : { 0xa15c02b7u, 0x7b47f409u, 0xba1d3330u, 0x83d2f293u, 0xbfa4784bu, 0xcbed606eu })
            CHECK(random.next() == expected);
    }

    TEST_CASE("keeps its floats and its indices in range")
    {
        Random random{ 7 };
        std::array<int, 3> hits{};
        bool inRange = true;
        for (int i = 0; i < 3000; ++i)
        {
            const float unit = random.unit();
            const float signedUnit = random.signedUnit();
            const std::uint32_t index = random.below(3);
            inRange = inRange && unit >= 0.0f && unit < 1.0f && signedUnit >= -1.0f && signedUnit < 1.0f && index < 3;
            if (index < 3)
                ++hits[index];
        }
        CHECK(inRange);
        for (const int count : hits)
            CHECK(count > 850);
        CHECK(random.below(0) == 0);
    }
}
