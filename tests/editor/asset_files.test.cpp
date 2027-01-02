#include <doctest/doctest.h>

import std;
import aegis.asset_library;
import aegis.assets;
import aegis.core;
import aegis.editor;
import aegis.paths;
import aegis.reflect;
import test_support;

// createAssetFile on a library without a device over a project in a temporary folder.

namespace
{
using namespace aegis;
using editor::createAssetFile;
using editor::ErrorCode;

// A project with an empty content folder, and a library on its development store.
class Project
{
public:
    Project()
    {
        std::filesystem::create_directories(content());
        auto store = openProjectStore({ .project = m_folder.path(), .engineContent = paths::content(), .indexFile = {}, .importCache = {} }, nullptr);
        REQUIRE_MESSAGE(store, (store ? std::string{} : describe(store.error())));
        auto library = AssetLibrary::create(std::move(*store), m_types, nullptr, {});
        REQUIRE_MESSAGE(library, (library ? std::string{} : describe(library.error())));
        m_library.emplace(std::move(*library));
    }

    [[nodiscard]] auto library() -> AssetLibrary& { return *m_library; }
    [[nodiscard]] auto content() const -> std::filesystem::path { return paths::projectContent(m_folder.path()); }

    // The names in the content folder, sorted.
    [[nodiscard]] auto files() const -> std::vector<std::string>
    {
        std::vector<std::string> names;
        for (const auto& entry : std::filesystem::directory_iterator{ content() })
            names.push_back(entry.path().filename().string());
        std::ranges::sort(names);
        return names;
    }

    // The text of the content folder's file 'name'; empty if it can't be read.
    [[nodiscard]] auto text(std::string_view name) const -> std::string { return core::readText(content() / name).value_or(""); }

private:
    test_support::TempFolder m_folder{ "aegis-asset-files" };
    reflect::TypeRegistry m_types;
    std::optional<AssetLibrary> m_library;
};

constexpr std::string_view sceneText{ R"({ "type": "Scene", "id": "00000000000000a1", "version": 1, "entities": [] })" };
}

TEST_SUITE("createAssetFile")
{
    TEST_CASE("a new asset file is written and added to the database")
    {
        Project project;
        const auto created = createAssetFile(project.library(), "level.scene", sceneText);
        REQUIRE_MESSAGE(created, (created ? std::string{} : describe(created.error())));
        CHECK(*created == assets::AssetId{ 0xa1 });
        CHECK(project.library().find("level.scene") == *created);
        CHECK(project.text("level.scene") == sceneText);
    }

    TEST_CASE("a file the database refuses is removed, so a second try gets the same refusal")
    {
        Project project;
        for (const int attempt : { 1, 2 })
        {
            CAPTURE(attempt);
            const auto created = createAssetFile(project.library(), "notes.txt", "no asset");
            REQUIRE_FALSE(created);
            CHECK(created.error().code == ErrorCode::AssetFailed);
            CHECK(created.error().assets.contains("is no asset file"));
            CHECK(project.files().empty());
        }
    }

    TEST_CASE("a file that is there already is refused and keeps its text")
    {
        Project project;
        REQUIRE(createAssetFile(project.library(), "level.scene", sceneText));
        REQUIRE(core::writeFileAtomically(project.content() / "notes.txt", std::string_view{ "my notes" }));
        for (const std::string_view name : { "level.scene", "notes.txt" })
        {
            CAPTURE(name);
            const auto before = project.text(name);
            const auto created = createAssetFile(project.library(), name, "other text");
            REQUIRE_FALSE(created);
            CHECK(created.error().code == ErrorCode::FileExists);
            CHECK(project.text(name) == before);
        }
        CHECK(project.files() == std::vector<std::string>{ "level.scene", "notes.txt" });
    }
}
