#include <doctest/doctest.h>

import std;
import aegis.serialize;

namespace
{
using aegis::serialize::ErrorCode;
using aegis::serialize::writeFileAtomically;

// A fresh folder under the temp directory, removed afterwards.
class TempFolder
{
public:
    TempFolder() :
        m_path{ std::filesystem::temp_directory_path() / std::format("aegis-atomic-{}", std::chrono::steady_clock::now().time_since_epoch().count()) }
    {
        std::filesystem::create_directories(m_path);
    }
    TempFolder(const TempFolder&) = delete;
    auto operator=(const TempFolder&) -> TempFolder& = delete;
    ~TempFolder()
    {
        std::error_code ignored;
        std::filesystem::remove_all(m_path, ignored);
    }

    [[nodiscard]] auto path() const -> const std::filesystem::path& { return m_path; }

private:
    std::filesystem::path m_path;
};

auto read(const std::filesystem::path& file) -> std::string
{
    std::ifstream stream{ file, std::ios::binary };
    return std::string{ std::istreambuf_iterator<char>{ stream }, std::istreambuf_iterator<char>{} };
}

// The names in 'folder', sorted: what a write left there.
auto entries(const std::filesystem::path& folder) -> std::vector<std::string>
{
    std::vector<std::string> names;
    for (const auto& entry : std::filesystem::directory_iterator{ folder })
        names.push_back(entry.path().filename().string());
    std::ranges::sort(names);
    return names;
}
}

TEST_SUITE("serialize::writeFileAtomically")
{
    TEST_CASE("replaces the file and leaves no temp file")
    {
        TempFolder folder;
        const auto file = folder.path() / "level.scene";
        std::ofstream{ file, std::ios::binary } << "old";

        REQUIRE(writeFileAtomically(file, "new text").has_value());
        CHECK(read(file) == "new text");
        CHECK(entries(folder.path()) == std::vector<std::string>{ "level.scene" });
    }

    TEST_CASE("creates a file that does not exist yet")
    {
        TempFolder folder;
        const auto file = folder.path() / "level.scene";
        REQUIRE(writeFileAtomically(file, "text").has_value());
        CHECK(read(file) == "text");
        CHECK(entries(folder.path()) == std::vector<std::string>{ "level.scene" });
    }

    TEST_CASE("a write that fails leaves the old file unchanged and no temp file")
    {
        // The target is a folder: the temp file is written, but it can't replace the target
        TempFolder folder;
        const auto target = folder.path() / "level.scene";
        std::filesystem::create_directories(target);
        std::ofstream{ target / "kept.txt", std::ios::binary } << "old";

        const auto written = writeFileAtomically(target, "new text");
        REQUIRE_FALSE(written.has_value());
        CHECK(written.error().code == ErrorCode::FileFailed);
        CHECK(std::filesystem::is_directory(target));
        CHECK(read(target / "kept.txt") == "old");
        CHECK(entries(folder.path()) == std::vector<std::string>{ "level.scene" });
    }

    TEST_CASE("a writer's error is returned and leaves the old file unchanged")
    {
        TempFolder folder;
        const auto file = folder.path() / "level.scene";
        std::ofstream{ file, std::ios::binary } << "old";

        std::expected<std::string, aegis::serialize::Error> text = aegis::serialize::makeError(ErrorCode::InvalidValue, "not UTF-8");
        const auto failed = writeFileAtomically(file, text);
        REQUIRE_FALSE(failed.has_value());
        CHECK(failed.error().code == ErrorCode::InvalidValue);
        CHECK(read(file) == "old");

        text = "new text";
        REQUIRE(writeFileAtomically(file, text).has_value());
        CHECK(read(file) == "new text");
        CHECK(entries(folder.path()) == std::vector<std::string>{ "level.scene" });
    }

    TEST_CASE("fails with FileFailed for a folder that does not exist")
    {
        TempFolder folder;
        const auto file = folder.path() / "missing" / "level.scene";
        const auto written = writeFileAtomically(file, "text");
        REQUIRE_FALSE(written.has_value());
        CHECK(written.error().code == ErrorCode::FileFailed);
        CHECK_FALSE(std::filesystem::exists(file.parent_path()));
    }
}
