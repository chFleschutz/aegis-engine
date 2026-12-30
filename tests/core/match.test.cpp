#include <doctest/doctest.h>

import std;
import aegis.core;

TEST_SUITE("core::match")
{
    using aegis::core::match;

    TEST_CASE("calls the callable of the active alternative")
    {
        const std::variant<bool, int, float> value{ 42 };
        const auto name = match(
            value,
            [](bool) { return std::string_view{ "bool" }; },
            [](int) { return std::string_view{ "int" }; },
            [](auto) { return std::string_view{ "other" }; });
        CHECK(name == "int");
        CHECK(match(std::variant<bool, int, float>{ 1.5f }, [](float v) { return v * 2.0f; }, [](auto) { return 0.0f; }) == 3.0f);
    }

    TEST_CASE("is usable in a constant expression")
    {
        // rhi's constexpr conversions call it (toVulkan(ClearValue))
        static constexpr std::variant<int, float> value{ 7 };
        static_assert(match(value, [](int v) { return v + 1; }, [](float) { return 0; }) == 8);
        CHECK(match(value, [](int v) { return v + 1; }, [](float) { return 0; }) == 8);
    }
}
