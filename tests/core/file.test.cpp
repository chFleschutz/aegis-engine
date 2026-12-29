#include <doctest/doctest.h>

import std;
import aegis.core;

namespace
{
using aegis::core::readFile;
using aegis::core::readText;
using aegis::core::writeFileAtomically;

// A fresh folder under the temp directory, removed afterwards.
class TempFolder
{
public:
    TempFolder()
    {
        static std::atomic<int> counter{ 0 };
        m_path = std::filesystem::temp_directory_path() / std::format("aegis-core-file-{}-{}", std::chrono::steady_clock::now().time_since_epoch().count(), counter++);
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

auto write(const std::filesystem::path& file, std::string_view text) -> void
{
    std::ofstream{ file, std::ios::binary } << text;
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

auto bytesOf(std::string_view text) -> std::vector<std::byte>
{
    const auto bytes = std::as_bytes(std::span{ text });
    return { bytes.begin(), bytes.end() };
}
}

TEST_SUITE("core::readFile and core::readText")
{
    TEST_CASE("read the whole file unchanged, line endings and zero bytes included")
    {
        TempFolder folder;
        const auto file = folder.path() / "data.bin";
        const std::string text{ "one\r\ntwo\n\0three", 15 };
        write(file, text);

        const auto bytes = readFile(file);
        REQUIRE(bytes.has_value());
        CHECK(*bytes == bytesOf(text));
        const auto read = readText(file);
        REQUIRE(read.has_value());
        CHECK(*read == text);
    }

    TEST_CASE("read an empty file as nothing")
    {
        TempFolder folder;
        const auto file = folder.path() / "empty.txt";
        write(file, "");

        const auto bytes = readFile(file);
        REQUIRE(bytes.has_value());
        CHECK(bytes->empty());
        const auto text = readText(file);
        REQUIRE(text.has_value());
        CHECK(text->empty());
    }

    TEST_CASE("read a file larger than one read step whole")
    {
        TempFolder folder;
        const auto file = folder.path() / "large.bin";
        std::string text(300'000, 'a');
        for (std::size_t i = 0; i < text.size(); i += 7)
            text[i] = static_cast<char>('b' + i % 23);
        write(file, text);

        CHECK(readText(file) == text);
        CHECK(readFile(file) == bytesOf(text));
    }

    TEST_CASE("fail for a missing file with a cause that names the path with forward slashes")
    {
        TempFolder folder;
        const auto file = folder.path() / "missing" / "data.bin";

        const auto bytes = readFile(file);
        REQUIRE_FALSE(bytes.has_value());
        CHECK(bytes.error() == std::format("cannot open '{}'", file.generic_string()));
        const auto text = readText(file);
        REQUIRE_FALSE(text.has_value());
        CHECK(text.error() == std::format("cannot open '{}'", file.generic_string()));
    }

    TEST_CASE("fail for a folder")
    {
        TempFolder folder;
        const auto bytes = readFile(folder.path());
        REQUIRE_FALSE(bytes.has_value());
        CHECK(bytes.error().contains(folder.path().generic_string()));
        CHECK_FALSE(readText(folder.path()).has_value());
    }
}

TEST_SUITE("core::writeFileAtomically")
{
    TEST_CASE("replaces the file and leaves no temporary file")
    {
        TempFolder folder;
        const auto file = folder.path() / "level.scene";
        write(file, "old");

        REQUIRE(writeFileAtomically(file, "new text").has_value());
        CHECK(readText(file) == std::string{ "new text" });
        CHECK(entries(folder.path()) == std::vector<std::string>{ "level.scene" });
    }

    TEST_CASE("creates a file that does not exist yet, from bytes")
    {
        TempFolder folder;
        const auto file = folder.path() / "cache.bin";
        const auto bytes = bytesOf(std::string_view{ "a\0b", 3 });

        REQUIRE(writeFileAtomically(file, std::span<const std::byte>{ bytes }).has_value());
        CHECK(readFile(file) == bytes);
        CHECK(entries(folder.path()) == std::vector<std::string>{ "cache.bin" });
    }

    TEST_CASE("a write that cannot replace its target leaves it unchanged, removes the temporary file and names the target")
    {
        // The target is a folder: the temporary file is written, but it can't replace the target
        TempFolder folder;
        const auto target = folder.path() / "level.scene";
        std::filesystem::create_directories(target);
        write(target / "kept.txt", "old");

        const auto written = writeFileAtomically(target, "new text");
        REQUIRE_FALSE(written.has_value());
        CHECK(written.error().starts_with(std::format("cannot replace '{}': ", target.generic_string())));
        CHECK(std::filesystem::is_directory(target));
        CHECK(readText(target / "kept.txt") == std::string{ "old" });
        CHECK(entries(folder.path()) == std::vector<std::string>{ "level.scene" });
    }

    TEST_CASE("fails for a folder that does not exist, naming the target and creating nothing")
    {
        TempFolder folder;
        const auto file = folder.path() / "missing" / "level.scene";

        const auto written = writeFileAtomically(file, "text");
        REQUIRE_FALSE(written.has_value());
        CHECK(written.error() == std::format("cannot write '{}'", file.generic_string()));
        CHECK_FALSE(std::filesystem::exists(file.parent_path()));
    }
}
