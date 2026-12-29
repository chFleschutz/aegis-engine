#include <doctest/doctest.h>

import std;
import aegis.editor.core;
import aegis.math;
import aegis.reflect;
import aegis.serialize;
import aegis.world;

namespace math = aegis::math;

namespace
{
using aegis::editor::sceneFilePath;
using aegis::editor::sceneText;
using aegis::editor::writeSceneFile;
using aegis::reflect::TypeRegistry;
using aegis::world::World;

// A file in the temp folder, removed at the end of the test.
class TempFile
{
public:
    TempFile() :
        m_path{ std::filesystem::temp_directory_path() / std::format("aegis-scene-{}.scene", std::chrono::steady_clock::now().time_since_epoch().count()) }
    {
    }
    TempFile(const TempFile&) = delete;
    auto operator=(const TempFile&) -> TempFile& = delete;
    ~TempFile()
    {
        std::error_code ignored;
        std::filesystem::remove(m_path, ignored);
    }

    [[nodiscard]] auto path() const -> const std::filesystem::path& { return m_path; }
    [[nodiscard]] auto read() const -> std::string
    {
        std::ifstream stream{ m_path, std::ios::binary };
        return std::string{ std::istreambuf_iterator<char>{ stream }, std::istreambuf_iterator<char>{} };
    }

private:
    std::filesystem::path m_path;
};
}

TEST_SUITE("editor::writeSceneFile")
{
    TEST_CASE("a saved scene reopens unchanged")
    {
        TypeRegistry types;
        REQUIRE(aegis::world::registerComponents(types).has_value());
        World edited;
        const auto parent = edited.registry().create("Room", math::Float3{ 1.0f, 0.0f, 2.0f });
        REQUIRE(edited.registry().setParent(edited.registry().create("Chair"), parent).has_value());

        TempFile file;
        REQUIRE(writeSceneFile(edited.registry(), types, 7, file.path()).has_value());
        const auto text = file.read();

        const auto parsed = aegis::serialize::parseScene(text, types);
        REQUIRE(parsed.has_value());
        CHECK(parsed->id == 7);
        World reopened;
        REQUIRE(aegis::serialize::instantiate(reopened.registry(), types, *parsed).has_value());
        const auto saved = sceneText(reopened.registry(), types, 7);
        REQUIRE(saved.has_value());
        CHECK(*saved == text);
    }

    TEST_CASE("a scene with a name that is not UTF-8 is not saved, and the old file stays")
    {
        TypeRegistry types;
        REQUIRE(aegis::world::registerComponents(types).has_value());
        World edited;
        const auto entity = edited.registry().create("Chair");
        TempFile file;
        REQUIRE(writeSceneFile(edited.registry(), types, 7, file.path()).has_value());
        const auto text = file.read();

        edited.registry().get<aegis::Name>(entity).name = "M\xf6"
                                                          "bel";
        const auto written = writeSceneFile(edited.registry(), types, 7, file.path());
        REQUIRE_FALSE(written.has_value());
        CHECK(written.error().code == aegis::editor::ErrorCode::SerializeFailed);
        REQUIRE(written.error().serialize.has_value());
        CHECK(written.error().serialize->code == aegis::serialize::ErrorCode::InvalidValue);
        CHECK(file.read() == text);
    }

    TEST_CASE("fails for a folder that does not exist")
    {
        TypeRegistry types;
        REQUIRE(aegis::world::registerComponents(types).has_value());
        World edited;
        const auto missing = std::filesystem::temp_directory_path() / "aegis-no-such-folder" / "a.scene";
        const auto written = writeSceneFile(edited.registry(), types, 7, missing);
        REQUIRE_FALSE(written.has_value());
        // The serialize error is the cause, as for a failed capture
        CHECK(written.error().code == aegis::editor::ErrorCode::SerializeFailed);
        REQUIRE(written.error().serialize.has_value());
        CHECK(written.error().serialize->code == aegis::serialize::ErrorCode::FileFailed);
        CHECK_FALSE(std::filesystem::exists(missing.parent_path()));
    }
}

TEST_SUITE("editor::readSceneText")
{
    TEST_CASE("returns the file's bytes unchanged, and readFileVersion their version")
    {
        TempFile file;
        const std::string_view written = "{\r\n  \"id\": 7\r\n}\n";
        std::ofstream{ file.path(), std::ios::binary } << written;

        const auto text = aegis::editor::readSceneText(file.path());
        REQUIRE(text.has_value());
        CHECK(*text == written);
        const auto version = aegis::editor::readFileVersion(file.path());
        REQUIRE(version.has_value());
        CHECK((*version == aegis::editor::fileVersion(written)));
    }

    TEST_CASE("fails with FileFailed for a file that does not exist and for a folder, which have no version")
    {
        const TempFile missing; // Never written
        const auto folder = std::filesystem::temp_directory_path();
        for (const auto& path : { missing.path(), folder })
        {
            CAPTURE(path.string());
            const auto text = aegis::editor::readSceneText(path);
            REQUIRE_FALSE(text.has_value());
            CHECK(text.error().code == aegis::editor::ErrorCode::FileFailed);
            CHECK_FALSE(aegis::editor::readFileVersion(path).has_value());
        }
    }
}

TEST_SUITE("editor::sceneFilePath")
{
    TEST_CASE("appends the scene extension and uses forward slashes")
    {
        CHECK(sceneFilePath("levels\\one") == "levels/one.scene");
        CHECK(sceneFilePath("  two.scene ") == "two.scene");
        CHECK(sceneFilePath("notes.txt") == "notes.txt.scene");
    }

    TEST_CASE("refuses empty, absolute and escaping paths")
    {
        CHECK_FALSE(sceneFilePath("").has_value());
        CHECK_FALSE(sceneFilePath("   ").has_value());
        CHECK_FALSE(sceneFilePath("/abs.scene").has_value());
        CHECK_FALSE(sceneFilePath("C:/abs.scene").has_value());
        CHECK_FALSE(sceneFilePath("levels/a:b.scene").has_value());
        CHECK_FALSE(sceneFilePath("../out.scene").has_value());
        CHECK_FALSE(sceneFilePath("a//b.scene").has_value());
        CHECK_FALSE(sceneFilePath("folder/").has_value());
    }

    TEST_CASE("a refused path is an InvalidPath error")
    {
        const auto path = sceneFilePath("../out.scene");
        REQUIRE_FALSE(path.has_value());
        CHECK(path.error().code == aegis::editor::ErrorCode::InvalidPath);
    }

    TEST_CASE("refuses hidden files and folders")
    {
        CHECK_FALSE(sceneFilePath(".hidden.scene").has_value());
        CHECK_FALSE(sceneFilePath(".aegis/x.scene").has_value());
    }
}
