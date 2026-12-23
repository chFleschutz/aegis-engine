#include <doctest/doctest.h>

import std;
import aegis.engine;

TEST_SUITE("engine::frameLimitWait")
{
    using aegis::frameLimitWait;
    using namespace std::chrono_literals;

    TEST_CASE("a frame doesn't wait without a limit")
    {
        CHECK(frameLimitWait(0, 0ns) == 0ns);
        CHECK(frameLimitWait(0, 5ms) == 0ns);
    }

    TEST_CASE("a short frame waits for the rest of its interval")
    {
        CHECK(frameLimitWait(50, 5ms) == 15ms);
        CHECK(frameLimitWait(50, 0ns) == 20ms);
        CHECK(frameLimitWait(30, 10ms) == 33'333'333ns - 10ms);
    }

    TEST_CASE("a frame that took its interval or longer doesn't wait")
    {
        CHECK(frameLimitWait(50, 20ms) == 0ns);
        CHECK(frameLimitWait(50, 45ms) == 0ns);
    }
}
