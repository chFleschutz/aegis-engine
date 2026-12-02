#include <doctest/doctest.h>

import std;
import aegis.core;

TEST_SUITE("core::ThreadCheck")
{
    TEST_CASE("passes on the thread that constructed it")
    {
        const aegis::core::ThreadCheck check;
        CHECK(check.isSameThread());
    }

    TEST_CASE("detects another thread in a checking build")
    {
        const aegis::core::ThreadCheck check;
        bool sameThread{ true };
        std::jthread{ [&] { sameThread = check.isSameThread(); } }.join();
        // A Release build doesn't check: every thread passes
        CHECK(sameThread == !aegis::core::ThreadCheck::enabled);
    }

    TEST_CASE("a check made on another thread belongs to that thread")
    {
        std::optional<aegis::core::ThreadCheck> check;
        std::jthread{ [&] { check.emplace(); } }.join();
        CHECK(check->isSameThread() == !aegis::core::ThreadCheck::enabled);
    }
}
