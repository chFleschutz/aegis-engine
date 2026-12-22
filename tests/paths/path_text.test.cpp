#include <doctest/doctest.h>

import std;

// On Windows a path gives and takes text in the process's ANSI code page, which the manifest that
// cmake/AegisBuildTypes.cmake links into every executable makes UTF-8. These cases fail without it.
TEST_SUITE("std::filesystem::path")
{
    TEST_CASE("a path gives its text in UTF-8, also for characters no ANSI code page has")
    {
        const std::filesystem::path path{ u8"folder/\u00e4\u6728\U0001f332.txt" };
        CHECK(path.string() == "folder/\u00e4\u6728\U0001f332.txt");
        CHECK(path.generic_string() == "folder/\u00e4\u6728\U0001f332.txt");
    }

    TEST_CASE("a path takes UTF-8 text")
    {
        CHECK(std::filesystem::path{ "\u00e4\u6728\U0001f332.txt" } == std::filesystem::path{ u8"\u00e4\u6728\U0001f332.txt" });
    }
}
