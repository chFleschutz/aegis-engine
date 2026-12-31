#include <doctest/doctest.h>

import std;
import test_support;

TEST_SUITE("test_support::createNewFolder")
{
    TEST_CASE("skips a name that is taken and leaves the taken folder's files alone")
    {
        const test_support::TempFolder parent{ "aegis-temp-folder" };
        const auto taken = parent.path() / "0";
        REQUIRE(std::filesystem::create_directory(taken));
        std::ofstream{ taken / "file.txt" } << "theirs";

        int next{ 0 };
        const auto created = test_support::createNewFolder([&] { return parent.path() / std::to_string(next++); });
        CHECK(created == parent.path() / "1");
        CHECK(std::filesystem::is_directory(created));
        CHECK(std::filesystem::is_empty(created));

        std::string text;
        std::getline(std::ifstream{ taken / "file.txt" }, text);
        CHECK(text == "theirs");
    }

    TEST_CASE("throws the last error after 100 tries")
    {
        const test_support::TempFolder taken{ "aegis-temp-folder" };
        int tries{ 0 };
        std::string message;
        try
        {
            std::ignore = test_support::createNewFolder([&] {
                ++tries;
                return taken.path();
            });
        }
        catch (const std::filesystem::filesystem_error& error)
        {
            message = error.what();
        }
        CHECK(message.contains(std::make_error_code(std::errc::file_exists).message()));
        CHECK(tries == 100);
        CHECK(std::filesystem::is_directory(taken.path()));
    }
}

TEST_SUITE("test_support::TempFolder")
{
    TEST_CASE("is a folder of its own, removed with its files")
    {
        std::filesystem::path path;
        {
            const test_support::TempFolder folder{ "aegis-temp-folder" };
            const test_support::TempFolder other{ "aegis-temp-folder" };
            path = folder.path();
            CHECK(path != other.path());
            CHECK(path.filename().string().starts_with("aegis-temp-folder-"));
            CHECK(std::filesystem::is_empty(path));
            std::ofstream{ path / "file.txt" } << "ours";
        }
        CHECK_FALSE(std::filesystem::exists(path));
    }
}
