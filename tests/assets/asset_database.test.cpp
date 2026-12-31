#include <doctest/doctest.h>

import std;
import aegis.assets.data;
import aegis.assets.store;

using namespace aegis::assets;

namespace
{
// A scratch asset root that removes itself.
struct TempRoot
{
    std::filesystem::path path;

    TempRoot()
    {
        static std::atomic<int> counter{ 0 };
        path = std::filesystem::temp_directory_path() / std::format("aegis-db-test-{}-{}", AssetId::generate().toString(), counter++);
        std::filesystem::create_directories(path);
    }
    ~TempRoot()
    {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }

    void write(const std::string& relative, const std::string& text) const
    {
        const auto file = path / relative;
        std::filesystem::create_directories(file.parent_path());
        std::ofstream{ file, std::ios::binary } << text;
    }

    void writeSidecarFor(const std::string& source, const Sidecar& sidecar) const
    {
        write(source, "source");
        write(source + ".meta", writeSidecar(sidecar));
    }
};

auto sidecarOf(AssetId id, std::initializer_list<std::pair<std::string, AssetId>> parts = {}, std::string importer = "model") -> Sidecar
{
    Sidecar sidecar;
    sidecar.id = id;
    sidecar.importer = std::move(importer);
    for (const auto& [key, part] : parts)
        sidecar.subAssets.emplace(key, part);
    return sidecar;
}
}

TEST_SUITE("assets::AssetDatabase")
{
    TEST_CASE("an ID finds its source and a source finds its ID")
    {
        TempRoot root;
        const AssetId main{ 1 }, part{ 2 };
        root.writeSidecarFor("models/Helmet.gltf", sidecarOf(main, { { "Material/Mat", part } }));

        const auto database = AssetDatabase::scan({ .roots = { { root.path } } });
        REQUIRE(database);
        CHECK(database->size() == 2);

        const auto* entry = database->find(part);
        REQUIRE(entry);
        CHECK(entry->path == "models/Helmet.gltf");
        CHECK(entry->key == "Material/Mat");
        CHECK(database->find(0, "models/Helmet.gltf") == main);
        CHECK(database->find(0, "models/Helmet.gltf", "Material/Mat") == part);
        CHECK_FALSE(database->find(0, "models/Other.gltf"));
        CHECK(database->find(AssetId{ 99 }) == nullptr);
        CHECK(database->absolutePath(*entry) == root.path / "models/Helmet.gltf");
    }

    TEST_CASE("a file whose name no ANSI code page has is found by its UTF-8 path")
    {
        TempRoot root;
        const AssetId id{ 1 };
        const auto folder = root.path / std::filesystem::path{ u8"models/\u00e4\u6728" };
        const auto file = folder / std::filesystem::path{ u8"\u6728\U0001f332.gltf" };
        std::filesystem::create_directories(folder);
        std::ofstream{ file, std::ios::binary } << "source";
        std::ofstream{ folder / std::filesystem::path{ u8"\u6728\U0001f332.gltf.meta" }, std::ios::binary } << writeSidecar(sidecarOf(id));

        const auto database = AssetDatabase::scan({ .roots = { { root.path } } });
        REQUIRE(database);
        const auto* entry = database->find(id);
        REQUIRE(entry);
        CHECK(entry->path == "models/\u00e4\u6728/\u6728\U0001f332.gltf");
        CHECK(database->find(0, "models/\u00e4\u6728/\u6728\U0001f332.gltf") == id);
        CHECK(database->absolutePath(*entry) == file);
    }

    TEST_CASE("a model's entity IDs in its sidecar are no assets")
    {
        TempRoot root;
        const AssetId main{ 1 }, part{ 2 }, entity{ 3 };
        root.writeSidecarFor("models/Helmet.gltf", sidecarOf(main, { { "Material/Mat", part }, { "Entity/Body", entity } }));

        const auto database = AssetDatabase::scan({ .roots = { { root.path } } });
        REQUIRE(database);
        CHECK(database->size() == 2);
        CHECK(database->find(entity) == nullptr);
        CHECK_FALSE(database->find(0, "models/Helmet.gltf", "Entity/Body"));
    }

    TEST_CASE("a native file carries its own ID")
    {
        TempRoot root;
        root.write("helmet.material", R"({"type":"Material","id":"5b0e17d2c94af3a1","version":1})");

        const auto database = AssetDatabase::scan({ .roots = { { root.path } } });
        REQUIRE(database);
        const auto* entry = database->find(AssetId{ 0x5b0e17d2c94af3a1ULL });
        REQUIRE(entry);
        CHECK(entry->type == "Material");
        CHECK(entry->path == "helmet.material");
    }

    TEST_CASE("a duplicate ID is rejected naming both files")
    {
        TempRoot root;
        root.writeSidecarFor("a/Helmet.gltf", sidecarOf(AssetId{ 7 }));
        root.writeSidecarFor("b/Helmet.gltf", sidecarOf(AssetId{ 7 }));

        const auto database = AssetDatabase::scan({ .roots = { { root.path } } });
        REQUIRE_FALSE(database);
        CHECK(database.error().code == ErrorCode::InvalidData);
        CHECK(database.error().message.contains("a/Helmet.gltf"));
        CHECK(database.error().message.contains("b/Helmet.gltf"));
    }

    TEST_CASE("an ID shared between the project and the engine content is rejected")
    {
        TempRoot project, engine;
        project.writeSidecarFor("a.png", sidecarOf(AssetId{ 5 }));
        engine.writeSidecarFor("white.png", sidecarOf(AssetId{ 5 }));
        CHECK_FALSE(AssetDatabase::scan({ .roots = { { project.path }, { engine.path, true } } }));
    }

    TEST_CASE("the engine content is a second root")
    {
        TempRoot project, engine;
        project.writeSidecarFor("a.png", sidecarOf(AssetId{ 5 }));
        engine.writeSidecarFor("white.png", sidecarOf(AssetId{ 6 }));

        const auto database = AssetDatabase::scan({ .roots = { { project.path }, { engine.path, true } } });
        REQUIRE(database);
        CHECK(database->find(AssetId{ 6 })->root == 1);
        CHECK(database->roots()[1].readOnly);
    }

    TEST_CASE("a broken sidecar fails the scan naming the file")
    {
        TempRoot root;
        root.write("bad.png.meta", R"({"id":"NOPE"})");
        const auto database = AssetDatabase::scan({ .roots = { { root.path } } });
        REQUIRE_FALSE(database);
        CHECK(database.error().message.contains("bad.png.meta"));
    }

    TEST_CASE("a missing root is an error")
    {
        const auto database = AssetDatabase::scan({ .roots = { { std::filesystem::path{ "does/not/exist" } } } });
        REQUIRE_FALSE(database);
        CHECK(database.error().code == ErrorCode::FileNotFound);
    }

    TEST_CASE("paths that differ only in case are found")
    {
        const std::vector<std::string> clashing{ "textures/Wood.png", "models/a.gltf", "textures/wood.png" };
        const auto clash = detail::findCaseClash(clashing);
        REQUIRE(clash);
        CHECK(clash->first == "textures/Wood.png");
        CHECK(clash->second == "textures/wood.png");

        const std::vector<std::string> distinct{ "textures/Wood.png", "textures/Wood2.png" };
        CHECK_FALSE(detail::findCaseClash(distinct));
    }

    TEST_CASE("a second scan rereads only changed files")
    {
        TempRoot root;
        root.writeSidecarFor("a.gltf", sidecarOf(AssetId{ 1 }));
        root.writeSidecarFor("b.gltf", sidecarOf(AssetId{ 2 }));
        const auto indexFile = root.path / ".aegis" / "index";

        const auto first = AssetDatabase::scan({ .roots = { { root.path } }, .indexFile = indexFile });
        REQUIRE(first);
        CHECK(first->filesRead() == 2);
        CHECK(std::filesystem::exists(indexFile));

        const auto second = AssetDatabase::scan({ .roots = { { root.path } }, .indexFile = indexFile });
        REQUIRE(second);
        CHECK(second->filesRead() == 0);
        CHECK(second->entries() == first->entries());

        root.write("b.gltf.meta", writeSidecar(sidecarOf(AssetId{ 3 }, { { "Material/New", AssetId{ 4 } } })));
        const auto third = AssetDatabase::scan({ .roots = { { root.path } }, .indexFile = indexFile });
        REQUIRE(third);
        CHECK(third->filesRead() == 1);
        CHECK(third->find(AssetId{ 4 }) != nullptr);
        CHECK(third->find(AssetId{ 2 }) == nullptr);
    }

    TEST_CASE("dot-files and dot-folders are not scanned")
    {
        TempRoot root;
        root.write(".aegis/stray.gltf.meta", writeSidecar(sidecarOf(AssetId{ 9 })));
        root.write("models/.backup/stray.scene", R"({"type":"Scene","id":"0000000000000001","version":1})");
        root.write("models/.hidden.png", "source");
        const auto database = AssetDatabase::scan({ .roots = { { root.path } }, .createSidecars = true });
        REQUIRE(database);
        CHECK(database->size() == 0);
        CHECK_FALSE(std::filesystem::exists(sidecarPath(root.path / "models/.hidden.png")));
    }

    TEST_CASE("createSidecars skips files no importer handles")
    {
        TempRoot root;
        root.write("models/helmet/README.md", "readme");
        root.write("models/helmet/LICENSE.md", "license");
        const auto database = AssetDatabase::scan({ .roots = { { root.path } }, .createSidecars = true });
        REQUIRE(database);
        CHECK(database->size() == 0);
        CHECK_FALSE(std::filesystem::exists(sidecarPath(root.path / "models/helmet/README.md")));
        CHECK_FALSE(std::filesystem::exists(sidecarPath(root.path / "models/helmet/LICENSE.md")));
    }

    TEST_CASE("createSidecars writes a sidecar with new IDs for foreign files")
    {
        TempRoot root;
        root.write("models/Helmet.gltf", "source");
        root.write("tex/wood.png", "source");
        root.write("readme.txt", "not an asset");

        const auto database = AssetDatabase::scan({ .roots = { { root.path } }, .createSidecars = true });
        REQUIRE(database);
        CHECK(database->size() == 2);
        CHECK(std::filesystem::exists(root.path / "models/Helmet.gltf.meta"));
        CHECK_FALSE(std::filesystem::exists(root.path / "readme.txt.meta"));

        const auto helmet = database->find(0, "models/Helmet.gltf");
        REQUIRE(helmet);

        // A second scan keeps the IDs it wrote.
        const auto again = AssetDatabase::scan({ .roots = { { root.path } }, .createSidecars = true });
        REQUIRE(again);
        CHECK(again->find(0, "models/Helmet.gltf") == helmet);
    }

    TEST_CASE("createSidecars leaves read-only roots alone")
    {
        TempRoot root;
        root.write("white.png", "source");
        const auto database = AssetDatabase::scan({ .roots = { { root.path, true } }, .createSidecars = true });
        REQUIRE(database);
        CHECK(database->size() == 0);
        CHECK_FALSE(std::filesystem::exists(root.path / "white.png.meta"));
    }

    TEST_CASE("addSubAssets records parts and rejects an ID another asset has")
    {
        TempRoot root;
        root.writeSidecarFor("a.gltf", sidecarOf(AssetId{ 1 }));
        root.writeSidecarFor("b.gltf", sidecarOf(AssetId{ 2 }));
        auto database = AssetDatabase::scan({ .roots = { { root.path } } });
        REQUIRE(database);

        const std::vector<std::pair<std::string, AssetId>> parts{ { "Material/A", AssetId{ 10 } } };
        CHECK(database->addSubAssets(0, "a.gltf", parts));
        CHECK(database->addSubAssets(0, "a.gltf", parts)); // Again: no change
        CHECK(database->find(AssetId{ 10 })->key == "Material/A");
        CHECK(database->find(0, "a.gltf", "Material/A") == AssetId{ 10 });

        const std::vector<std::pair<std::string, AssetId>> clashing{ { "Material/A", AssetId{ 2 } } };
        CHECK_FALSE(database->addSubAssets(0, "a.gltf", clashing));
    }

    TEST_CASE("the importer comes from the extension")
    {
        CHECK(importerFor("a/Helmet.GLTF") == "model");
        CHECK(importerFor("cube.obj") == "model");
        CHECK(importerFor("wood.png") == "texture");
        CHECK(importerFor("sky.hdr") == "environment");
        CHECK(importerFor("hit.wav") == "audio");
        CHECK(importerFor("music/Theme.OGG") == "audio");
        CHECK(importerFor("fonts/Inter-Regular.ttf") == "font");
        CHECK(importerFor("Title.OTF") == "font");
        CHECK(importerFor("notes.txt").empty());
        CHECK(typeOfImporter("audio") == "AudioClip");
        CHECK(typeOfImporter("font") == "Font");
    }

    TEST_CASE("UI documents and themes are native files")
    {
        CHECK(isNativeFile("ui/hud.ui"));
        CHECK(isNativeFile("ui/dark.theme"));
        CHECK_FALSE(isNativeFile("ui/hud.ui.meta"));

        TempRoot root;
        root.write("ui/hud.ui", R"({ "type": "UiDocument", "id": "00000000000000a1", "version": 1, "types": {}, "root": {} })");
        root.write("ui/dark.theme", R"({ "type": "Theme", "id": "00000000000000a2", "version": 1, "entries": {} })");
        const auto database = AssetDatabase::scan({ .roots = { { root.path } } });
        REQUIRE(database);
        REQUIRE(database->find(AssetId{ 0xa1 }));
        CHECK(database->find(AssetId{ 0xa1 })->type == "UiDocument");
        REQUIRE(database->find(AssetId{ 0xa2 }));
        CHECK(database->find(AssetId{ 0xa2 })->type == "Theme");
    }

    TEST_CASE("the engine content constants name the files of the content folder")
    {
        const auto database = AssetDatabase::scan({ .roots = { { std::filesystem::path{ AEGIS_TEST_CONTENT_DIR }, true } } });
        REQUIRE(database);
        CHECK(database->size() == 18); // The twelve files and the mesh and default material of the cube, the sphere and the plane

        const auto path = [&](AssetId id) -> std::string {
            const auto* entry = database->find(id);
            return entry ? entry->path : std::string{};
        };
        CHECK(path(engine::white) == "white.png");
        CHECK(path(engine::black) == "black.png");
        CHECK(path(engine::normal) == "normal.png");
        CHECK(path(engine::checker) == "checker.png");
        CHECK(path(engine::cube) == "cube.obj");
        CHECK(path(engine::sphere) == "sphere.obj");
        CHECK(path(engine::plane) == "plane.obj");
        CHECK(path(engine::pbrTemplate) == "pbr.template");
        CHECK(path(engine::unlitTemplate) == "unlit.template");
        CHECK(path(engine::defaultFont) == "fonts/Inter-Regular.ttf");
        CHECK(path(engine::neutralLut) == "neutral_lut.png");
        CHECK(path(engine::previewSky) == "editor/preview_sky.hdr");
        CHECK(database->find(engine::defaultFont)->type == "Font");
    }

    TEST_CASE("the engine cube's parts have IDs in its sidecar")
    {
        const auto database = AssetDatabase::scan({ .roots = { { std::filesystem::path{ AEGIS_TEST_CONTENT_DIR }, true } } });
        REQUIRE(database);
        CHECK(database->find(0, "cube.obj", "StaticMesh/cube/0"));
        CHECK(database->find(0, "cube.obj", SubAssetKeys::defaultMaterial));
    }

    TEST_CASE("the engine cube's sidecar records the ID of its root entity")
    {
        std::ifstream stream{ std::filesystem::path{ AEGIS_TEST_CONTENT_DIR } / "cube.obj.meta", std::ios::binary };
        const std::string text{ std::istreambuf_iterator<char>{ stream }, std::istreambuf_iterator<char>{} };
        const auto sidecar = parseSidecar(text);
        REQUIRE(sidecar);
        CHECK(sidecar->subAssets.contains(std::string{ SubAssetKeys::rootEntity }));
    }

    TEST_CASE("a main entry carries its sidecar's settings, also from the index")
    {
        TempRoot root;
        auto sidecar = sidecarOf(AssetId{ 1 }, { { "Material/Mat", AssetId{ 2 } } });
        sidecar.settings.srgb = false;
        root.writeSidecarFor("normal.png", sidecar);
        auto music = sidecarOf(AssetId{ 3 }, {}, "audio");
        music.settings.streamed = true;
        root.writeSidecarFor("music.ogg", music);
        const auto indexFile = root.path / ".aegis" / "index";
        for (const auto expectedReads : { 2u, 0u })
        {
            const auto database = AssetDatabase::scan({ .roots = { { root.path } }, .indexFile = indexFile });
            REQUIRE(database);
            CHECK(database->filesRead() == expectedReads);
            CHECK(database->find(AssetId{ 1 })->settings.srgb == false);
            CHECK(database->find(AssetId{ 3 })->settings.streamed);
            CHECK(database->find(AssetId{ 2 })->settings == ImportSettings{});
        }
    }

    TEST_CASE("an index of another version is rebuilt")
    {
        TempRoot root;
        root.writeSidecarFor("a.gltf", sidecarOf(AssetId{ 1 }));
        const auto indexFile = root.path / ".aegis" / "index";
        REQUIRE(AssetDatabase::scan({ .roots = { { root.path } }, .indexFile = indexFile }));

        // The same index with an older version number: none of it is trusted.
        std::string index;
        {
            std::ifstream in{ indexFile, std::ios::binary };
            index.assign(std::istreambuf_iterator<char>{ in }, std::istreambuf_iterator<char>{});
        }
        const auto version = index.find("\"version\": 4");
        REQUIRE(version != std::string::npos);
        index.replace(version, 12, "\"version\": 3");
        root.write(".aegis/index", index);

        const auto database = AssetDatabase::scan({ .roots = { { root.path } }, .indexFile = indexFile });
        REQUIRE(database);
        CHECK(database->filesRead() == 1);
    }

    TEST_CASE("every entry has its asset type, also from the index")
    {
        TempRoot root;
        root.writeSidecarFor("Helmet.gltf",
            sidecarOf(AssetId{ 1 }, { { "StaticMesh/Body/0", AssetId{ 2 } }, { "Material/Metal", AssetId{ 3 } }, { "Texture/#0", AssetId{ 4 } },
                                        { "Entity/Body", AssetId{ 5 } } }));
        root.writeSidecarFor("wood.png", sidecarOf(AssetId{ 6 }, {}, "texture"));
        root.writeSidecarFor("sky.hdr", sidecarOf(AssetId{ 7 }, {}, "environment"));
        root.write("level.scene", R"({"type":"Scene","id":"0000000000000008","version":1})");
        root.write("wood.material", R"({"type":"Material","id":"0000000000000009","version":1})");
        const auto indexFile = root.path / ".aegis" / "index";

        for (const auto expectedReads : { 5u, 0u })
        {
            const auto database = AssetDatabase::scan({ .roots = { { root.path } }, .indexFile = indexFile });
            REQUIRE(database);
            CHECK(database->filesRead() == expectedReads);
            REQUIRE(database->size() == 8);
            const auto type = [&](std::uint64_t id) { return database->find(AssetId{ id })->type; };
            CHECK(type(1) == "Scene");
            CHECK(type(2) == "StaticMesh");
            CHECK(type(3) == "Material");
            CHECK(type(4) == "Texture");
            CHECK(type(6) == "Texture");
            CHECK(type(7) == "Environment");
            CHECK(type(8) == "Scene");
            CHECK(type(9) == "Material");
        }
    }

    TEST_CASE("every entry of the engine content has its asset type")
    {
        const auto database = AssetDatabase::scan({ .roots = { { std::filesystem::path{ AEGIS_TEST_CONTENT_DIR }, true } } });
        REQUIRE(database);
        for (const auto& entry : database->entries())
            CHECK_MESSAGE(!entry.type.empty(), entry.path, " ", entry.key);

        CHECK(database->find(engine::white)->type == "Texture");
        CHECK(database->find(engine::cube)->type == "Scene");
        CHECK(database->find(engine::previewSky)->type == "Environment");
        CHECK(database->find(engine::pbrTemplate)->type == "MaterialTemplate");
        CHECK(database->find(*database->find(0, "cube.obj", "StaticMesh/cube/0"))->type == "StaticMesh");
        CHECK(database->find(*database->find(0, "cube.obj", SubAssetKeys::defaultMaterial))->type == "Material");
    }

    TEST_CASE("a sidecar of an unknown importer fails the scan naming the file")
    {
        TempRoot root;
        root.writeSidecarFor("a.gltf", sidecarOf(AssetId{ 1 }, {}, "gltf"));
        const auto database = AssetDatabase::scan({ .roots = { { root.path } } });
        REQUIRE_FALSE(database);
        CHECK(database.error().code == ErrorCode::InvalidData);
        CHECK(database.error().message.contains("a.gltf.meta"));
    }

    TEST_CASE("a scene written after the scan is found by ID once added, also by the next scan from the index")
    {
        TempRoot root;
        root.writeSidecarFor("a.gltf", sidecarOf(AssetId{ 1 }));
        const auto indexFile = root.path / ".aegis" / "index";
        auto database = AssetDatabase::scan({ .roots = { { root.path } }, .indexFile = indexFile });
        REQUIRE(database);

        root.write("levels/new.scene", R"({"type":"Scene","id":"0000000000000002","version":1})");
        CHECK_FALSE(database->find(AssetId{ 2 }));
        REQUIRE(database->addFile(0, "levels/new.scene"));
        const auto* entry = database->find(AssetId{ 2 });
        REQUIRE(entry);
        CHECK(entry->path == "levels/new.scene");
        CHECK(entry->type == "Scene");
        CHECK(database->find(0, "levels/new.scene") == AssetId{ 2 });

        const auto again = AssetDatabase::scan({ .roots = { { root.path } }, .indexFile = indexFile });
        REQUIRE(again);
        CHECK(again->filesRead() == 0);
        CHECK(again->entries() == database->entries());
    }

    TEST_CASE("adding a rewritten file replaces its entries")
    {
        TempRoot root;
        root.write("a.scene", R"({"type":"Scene","id":"0000000000000001","version":1})");
        auto database = AssetDatabase::scan({ .roots = { { root.path } } });
        REQUIRE(database);

        root.write("a.scene", R"({"type":"Scene","id":"0000000000000002","version":1})");
        REQUIRE(database->addFile(0, "a.scene"));
        CHECK(database->size() == 1);
        CHECK_FALSE(database->find(AssetId{ 1 }));
        CHECK(database->find(0, "a.scene") == AssetId{ 2 });
    }

    TEST_CASE("adding a file whose ID another file has is rejected naming both")
    {
        TempRoot root;
        root.write("a.scene", R"({"type":"Scene","id":"0000000000000001","version":1})");
        auto database = AssetDatabase::scan({ .roots = { { root.path } } });
        REQUIRE(database);

        root.write("copy.scene", R"({"type":"Scene","id":"0000000000000001","version":1})");
        const auto added = database->addFile(0, "copy.scene");
        REQUIRE_FALSE(added);
        CHECK(added.error().code == ErrorCode::InvalidData);
        CHECK(added.error().message.contains("a.scene"));
        CHECK(added.error().message.contains("copy.scene"));
        CHECK(database->find(AssetId{ 1 })->path == "a.scene");
    }

    TEST_CASE("adding a file rejects a missing file, a non-asset and a case-only clash")
    {
        TempRoot root;
        root.write("Level.scene", R"({"type":"Scene","id":"0000000000000001","version":1})");
        root.write("notes.txt", "not an asset");
        auto database = AssetDatabase::scan({ .roots = { { root.path } } });
        REQUIRE(database);

        const auto failure = [&](std::string_view path) -> std::optional<ErrorCode> {
            const auto added = database->addFile(0, path);
            return added ? std::nullopt : std::optional{ added.error().code };
        };
        CHECK(failure("missing.scene") == ErrorCode::FileNotFound);
        CHECK(failure("notes.txt") == ErrorCode::InvalidData);
        root.write("level.scene", R"({"type":"Scene","id":"0000000000000002","version":1})");
        CHECK(failure("level.scene") == ErrorCode::InvalidData);
        CHECK(database->size() == 1);
    }

    TEST_CASE("adding a foreign file writes its sidecar under createSidecars")
    {
        TempRoot root;
        auto database = AssetDatabase::scan({ .roots = { { root.path } }, .createSidecars = true });
        REQUIRE(database);

        root.write("wood.png", "source");
        REQUIRE(database->addFile(0, "wood.png"));
        CHECK(std::filesystem::exists(root.path / "wood.png.meta"));
        const auto id = database->find(0, "wood.png");
        REQUIRE(id);
        CHECK(database->find(*id)->type == "Texture");
    }

    TEST_CASE("a rescan finds files changed since the scan and keeps the entries if it fails")
    {
        TempRoot root;
        root.write("a.scene", R"({"type":"Scene","id":"0000000000000001","version":1})");
        auto database = AssetDatabase::scan({ .roots = { { root.path } } });
        REQUIRE(database);

        root.write("b.scene", R"({"type":"Scene","id":"0000000000000002","version":1})");
        REQUIRE(database->rescan());
        CHECK(database->size() == 2);
        CHECK(database->find(AssetId{ 2 }));

        root.write("broken.scene", "{");
        CHECK_FALSE(database->rescan());
        CHECK(database->size() == 2);
        CHECK(database->roots().size() == 1);
    }

    TEST_CASE("a rescan reports the sources changed, added and removed since the last scan")
    {
        TempRoot root;
        root.writeSidecarFor("changed.png", sidecarOf(AssetId{ 1 }, {}, "texture"));
        root.writeSidecarFor("same.png", sidecarOf(AssetId{ 2 }, {}, "texture"));
        root.writeSidecarFor("removed.png", sidecarOf(AssetId{ 3 }, {}, "texture"));
        root.write("gone.scene", R"({"type":"Scene","id":"0000000000000004","version":1})");
        auto database = AssetDatabase::scan({ .roots = { { root.path } } });
        REQUIRE(database);

        const auto nothing = database->rescan();
        REQUIRE(nothing);
        CHECK(nothing->empty());

        root.write("changed.png", "a longer source");
        std::filesystem::remove(root.path / "removed.png"); // Its sidecar stays
        std::filesystem::remove(root.path / "gone.scene");
        root.writeSidecarFor("models/added.gltf", sidecarOf(AssetId{ 5 }));
        const auto changes = database->rescan();
        REQUIRE(changes);
        CHECK(changes->changed == std::vector<SourceFile>{ { 0, "changed.png" } });
        CHECK(changes->added == std::vector<SourceFile>{ { 0, "models/added.gltf" } });
        CHECK(changes->removed == std::vector<SourceFile>{ { 0, "gone.scene" }, { 0, "removed.png" } });
        // A removed source's sidecar keeps its ID in the database; a removed native file takes its ID along
        CHECK(database->find(AssetId{ 3 }));
        CHECK_FALSE(database->find(AssetId{ 4 }));
        CHECK(changes->gone == std::vector<AssetId>{ AssetId{ 4 } });
        CHECK(database->find(AssetId{ 5 }));

        const auto again = database->rescan();
        REQUIRE(again);
        CHECK(again->empty());
    }

    TEST_CASE("a source written with the same size counts by its modification time")
    {
        TempRoot root;
        root.writeSidecarFor("a.png", sidecarOf(AssetId{ 1 }, {}, "texture"));
        auto database = AssetDatabase::scan({ .roots = { { root.path } } });
        REQUIRE(database);

        const auto file = root.path / "a.png";
        std::filesystem::last_write_time(file, std::filesystem::last_write_time(file) + std::chrono::seconds{ 5 });
        const auto changes = database->rescan();
        REQUIRE(changes);
        CHECK(changes->changed == std::vector<SourceFile>{ { 0, "a.png" } });
    }

    TEST_CASE("a changed sidecar is a change of its source")
    {
        TempRoot root;
        root.writeSidecarFor("a.png", sidecarOf(AssetId{ 1 }, {}, "texture"));
        auto database = AssetDatabase::scan({ .roots = { { root.path } } });
        REQUIRE(database);

        auto sidecar = sidecarOf(AssetId{ 1 }, {}, "texture");
        sidecar.settings.srgb = false;
        root.write("a.png.meta", writeSidecar(sidecar));
        const auto changes = database->rescan();
        REQUIRE(changes);
        CHECK(changes->changed == std::vector<SourceFile>{ { 0, "a.png" } });
        CHECK(database->find(AssetId{ 1 })->settings.srgb == false);
    }

    TEST_CASE("a removed source that comes back is added with its IDs")
    {
        TempRoot root;
        root.writeSidecarFor("a.gltf", sidecarOf(AssetId{ 1 }, { { "StaticMesh/Cube/0", AssetId{ 2 } } }));
        auto database = AssetDatabase::scan({ .roots = { { root.path } } });
        REQUIRE(database);

        std::filesystem::remove(root.path / "a.gltf");
        const auto removed = database->rescan();
        REQUIRE(removed);
        CHECK(removed->removed == std::vector<SourceFile>{ { 0, "a.gltf" } });

        root.write("a.gltf", "back");
        const auto added = database->rescan();
        REQUIRE(added);
        CHECK(added->added == std::vector<SourceFile>{ { 0, "a.gltf" } });
        CHECK(database->find(0, "a.gltf", "StaticMesh/Cube/0") == AssetId{ 2 });
    }

    TEST_CASE("a source moved with its sidecar is a move that keeps its IDs")
    {
        TempRoot root;
        root.writeSidecarFor("textures/a.png", sidecarOf(AssetId{ 1 }, {}, "texture"));
        root.writeSidecarFor("models/m.gltf", sidecarOf(AssetId{ 2 }, { { "StaticMesh/Cube/0", AssetId{ 3 } } }));
        root.write("scenes/s.scene", R"({"type":"Scene","id":"0000000000000004","version":1})");
        auto database = AssetDatabase::scan({ .roots = { { root.path } } });
        REQUIRE(database);

        std::filesystem::create_directories(root.path / "moved");
        for (const auto* file : { "textures/a.png", "textures/a.png.meta", "models/m.gltf", "models/m.gltf.meta" })
            std::filesystem::rename(root.path / file, root.path / "moved" / std::filesystem::path{ file }.filename());
        std::filesystem::rename(root.path / "scenes/s.scene", root.path / "scenes/t.scene");
        const auto changes = database->rescan();
        REQUIRE(changes);
        CHECK(changes->moved == std::vector<SourceMove>{ { { 0, "textures/a.png" }, { 0, "moved/a.png" } },
                                    { { 0, "models/m.gltf" }, { 0, "moved/m.gltf" } }, { { 0, "scenes/s.scene" }, { 0, "scenes/t.scene" } } });
        CHECK(changes->changed.empty());
        CHECK(changes->added.empty());
        CHECK(changes->removed.empty());
        CHECK(changes->gone.empty());
        CHECK(database->find(AssetId{ 1 })->path == "moved/a.png");
        CHECK(database->find(0, "moved/m.gltf", "StaticMesh/Cube/0") == AssetId{ 3 });
        CHECK(database->find(AssetId{ 4 })->path == "scenes/t.scene");

        const auto again = database->rescan();
        REQUIRE(again);
        CHECK(again->empty());
    }

    TEST_CASE("a move that also changed the file is a change of its new path too")
    {
        TempRoot root;
        root.writeSidecarFor("a.png", sidecarOf(AssetId{ 1 }, {}, "texture"));
        auto database = AssetDatabase::scan({ .roots = { { root.path } } });
        REQUIRE(database);

        std::filesystem::rename(root.path / "a.png.meta", root.path / "b.png.meta");
        std::filesystem::remove(root.path / "a.png");
        root.write("b.png", "a longer source");
        const auto changes = database->rescan();
        REQUIRE(changes);
        CHECK(changes->moved == std::vector<SourceMove>{ { { 0, "a.png" }, { 0, "b.png" } } });
        CHECK(changes->changed == std::vector<SourceFile>{ { 0, "b.png" } });
    }

    TEST_CASE("a source moved without its sidecar is no move")
    {
        TempRoot root;
        root.writeSidecarFor("a.png", sidecarOf(AssetId{ 1 }, {}, "texture"));
        auto database = AssetDatabase::scan({ .roots = { { root.path } }, .createSidecars = true });
        REQUIRE(database);

        std::filesystem::rename(root.path / "a.png", root.path / "b.png");
        const auto changes = database->rescan();
        REQUIRE(changes);
        CHECK(changes->moved.empty());
        CHECK(changes->added == std::vector<SourceFile>{ { 0, "b.png" } });
        CHECK(changes->removed == std::vector<SourceFile>{ { 0, "a.png" } });
        CHECK(database->find(AssetId{ 1 })->path == "a.png"); // Its sidecar stays, keeping the ID
    }

    TEST_CASE("files that are no asset source are reported when written, added or removed")
    {
        TempRoot root;
        root.writeSidecarFor("models/m.gltf", sidecarOf(AssetId{ 1 }));
        root.write("models/m.bin", "buffer");
        root.write("models/old.bin", "buffer");
        root.write("models/same.bin", "buffer");
        root.write(".hidden/x.bin", "buffer");
        auto database = AssetDatabase::scan({ .roots = { { root.path } } });
        REQUIRE(database);

        const auto nothing = database->rescan();
        REQUIRE(nothing);
        CHECK(nothing->empty());

        root.write("models/m.bin", "a longer buffer");
        root.write("models/new.bin", "buffer");
        std::filesystem::remove(root.path / "models/old.bin");
        root.write(".hidden/x.bin", "a longer buffer"); // Dot-folders are not scanned
        root.write("models/m.gltf", "a longer source"); // An asset source: a change, not a file
        const auto changes = database->rescan();
        REQUIRE(changes);
        CHECK(changes->files == std::vector<SourceFile>{ { 0, "models/m.bin" }, { 0, "models/new.bin" }, { 0, "models/old.bin" } });
        CHECK(changes->changed == std::vector<SourceFile>{ { 0, "models/m.gltf" } });

        const auto again = database->rescan();
        REQUIRE(again);
        CHECK(again->empty());
    }

    TEST_CASE("a foreign file that gets its sidecar is no longer one of the other files")
    {
        TempRoot root;
        root.write("a.png", "source");
        auto database = AssetDatabase::scan({ .roots = { { root.path } } });
        REQUIRE(database);

        root.write("a.png.meta", writeSidecar(sidecarOf(AssetId{ 1 }, {}, "texture")));
        REQUIRE(database->addFile(0, "a.png"));
        const auto changes = database->rescan();
        REQUIRE(changes);
        CHECK(changes->empty());
    }

    TEST_CASE("a changed file maps to the models whose import read it")
    {
        const std::vector<ModelDependencies> models{
            { { 0, "models/a.gltf" }, { "a.bin" } },
            { { 0, "models/sub/b.gltf" }, { "../shared.bin", "b.bin" } },
            { { 0, "c.gltf" }, { "models/shared.bin" } },
            { { 1, "models/a.gltf" }, { "a.bin" } }, // Another root
            { { 0, "models/d.gltf" }, { "../../outside.bin" } },
        };
        CHECK(modelsReading(std::vector<SourceFile>{ { 0, "models/a.bin" } }, models) == std::vector<SourceFile>{ { 0, "models/a.gltf" } });
        CHECK(modelsReading(std::vector<SourceFile>{ { 0, "models/shared.bin" } }, models) ==
              std::vector<SourceFile>{ { 0, "models/sub/b.gltf" }, { 0, "c.gltf" } });
        CHECK(modelsReading(std::vector<SourceFile>{ { 0, "models/sub/b.bin" }, { 1, "models/a.bin" } }, models) ==
              std::vector<SourceFile>{ { 0, "models/sub/b.gltf" }, { 1, "models/a.gltf" } });
        CHECK(modelsReading(std::vector<SourceFile>{ { 0, "outside.bin" }, { 0, "models/other.bin" } }, models).empty());
        CHECK(modelsReading({}, models).empty());
    }

    TEST_CASE("a file added after the scan is no change for the next rescan")
    {
        TempRoot root;
        auto database = AssetDatabase::scan({ .roots = { { root.path } } });
        REQUIRE(database);

        root.write("a.scene", R"({"type":"Scene","id":"0000000000000001","version":1})");
        REQUIRE(database->addFile(0, "a.scene"));
        const auto changes = database->rescan();
        REQUIRE(changes);
        CHECK(changes->empty());
    }

    // addFile stamps the sidecar and its source by path, a rescan by its directory walk: the stamps must agree
    TEST_CASE("a foreign file added after the scan is no change for the next rescan, which reads no file")
    {
        TempRoot root;
        auto database = AssetDatabase::scan({ .roots = { { root.path } }, .createSidecars = true });
        REQUIRE(database);

        root.write("wood.png", "source");
        REQUIRE(database->addFile(0, "wood.png"));
        const auto changes = database->rescan();
        REQUIRE(changes);
        CHECK(changes->empty());
        CHECK(database->filesRead() == 0);
    }

    TEST_CASE("parts added after the scan stay through a rescan and in the index")
    {
        TempRoot root;
        root.writeSidecarFor("a.gltf", sidecarOf(AssetId{ 1 }));
        const auto indexFile = root.path / ".aegis" / "index";
        auto database = AssetDatabase::scan({ .roots = { { root.path } }, .indexFile = indexFile });
        REQUIRE(database);

        const std::vector<std::pair<std::string, AssetId>> parts{ { "Material/A", AssetId{ 10 } } };
        REQUIRE(database->addSubAssets(0, "a.gltf", parts));
        CHECK(database->find(AssetId{ 10 })->type == "Material");
        root.write("b.scene", R"({"type":"Scene","id":"0000000000000002","version":1})"); // So the rescan writes the index
        REQUIRE(database->rescan());
        CHECK(database->find(0, "a.gltf", "Material/A") == AssetId{ 10 });

        const auto next = AssetDatabase::scan({ .roots = { { root.path } }, .indexFile = indexFile });
        REQUIRE(next);
        CHECK(next->find(0, "a.gltf", "Material/A") == AssetId{ 10 });
    }
    TEST_CASE("a walk writes nothing, and apply takes its changed, added and removed sources")
    {
        TempRoot root;
        root.writeSidecarFor("changed.png", sidecarOf(AssetId{ 1 }, {}, "texture"));
        root.writeSidecarFor("same.png", sidecarOf(AssetId{ 2 }, {}, "texture"));
        root.write("gone.scene", R"({"type":"Scene","id":"0000000000000003","version":1})");
        auto database = AssetDatabase::scan({ .roots = { { root.path } }, .createSidecars = true });
        REQUIRE(database);

        root.write("changed.png", "a longer source");
        std::filesystem::remove(root.path / "gone.scene");
        root.write("added.scene", R"({"type":"Scene","id":"0000000000000004","version":1})");
        root.write("new.png", "source"); // Gets its sidecar from apply, not from the walk
        const auto walked = AssetDatabase::walk(database->walkDesc());
        REQUIRE(walked);
        REQUIRE(walked->roots.size() == 1);
        CHECK_FALSE(std::filesystem::exists(root.path / "new.png.meta"));
        CHECK(database->find(AssetId{ 3 }));
        CHECK_FALSE(database->find(AssetId{ 4 }));

        const auto generation = database->generation();
        const auto applied = database->apply(*walked);
        REQUIRE(applied);
        REQUIRE(*applied);
        const auto& changes = **applied;
        CHECK(changes.changed == std::vector<SourceFile>{ { 0, "changed.png" } });
        CHECK(changes.added == std::vector<SourceFile>{ { 0, "added.scene" }, { 0, "new.png" } });
        CHECK(changes.removed == std::vector<SourceFile>{ { 0, "gone.scene" } });
        CHECK(changes.gone == std::vector<AssetId>{ AssetId{ 3 } });
        CHECK(std::filesystem::exists(root.path / "new.png.meta"));
        CHECK(database->find(AssetId{ 4 }));
        CHECK(database->find(0, "new.png"));
        CHECK(database->find(AssetId{ 2 }));
        CHECK(database->generation() > generation);

        // Nothing changed since: the next walk reads no file and leaves the database as it is
        const auto again = database->apply(*AssetDatabase::walk(database->walkDesc()));
        REQUIRE(again);
        REQUIRE(*again);
        CHECK((*again)->empty());
        CHECK(database->filesRead() == 0);
        CHECK(database->generation() == generation + 1);
    }

    TEST_CASE("a walk begun before an addFile is dropped, not taken for a change")
    {
        TempRoot root;
        root.write("a.scene", R"({"type":"Scene","id":"0000000000000001","version":1})");
        auto database = AssetDatabase::scan({ .roots = { { root.path } } });
        REQUIRE(database);

        // The walk misses the file the database writes after it began
        const auto walked = AssetDatabase::walk(database->walkDesc());
        REQUIRE(walked);
        root.write("b.scene", R"({"type":"Scene","id":"0000000000000002","version":1})");
        REQUIRE(database->addFile(0, "b.scene"));
        const auto applied = database->apply(*walked);
        REQUIRE(applied);
        CHECK_FALSE(*applied);
        CHECK(database->find(AssetId{ 2 }));

        // The next walk sees the file as addFile recorded it
        const auto next = database->apply(*AssetDatabase::walk(database->walkDesc()));
        REQUIRE(next);
        REQUIRE(*next);
        CHECK((*next)->empty());
        CHECK(database->find(AssetId{ 2 }));
    }

    TEST_CASE("a walk begun before new parts or another rescan is dropped")
    {
        TempRoot root;
        root.writeSidecarFor("a.gltf", sidecarOf(AssetId{ 1 }));
        auto database = AssetDatabase::scan({ .roots = { { root.path } } });
        REQUIRE(database);

        auto walked = AssetDatabase::walk(database->walkDesc());
        REQUIRE(walked);
        const std::vector<std::pair<std::string, AssetId>> known{};
        REQUIRE(database->addSubAssets(0, "a.gltf", known));
        CHECK(database->apply(*walked).value().has_value()); // Nothing added: the walk stays good

        walked = AssetDatabase::walk(database->walkDesc());
        REQUIRE(walked);
        const std::vector<std::pair<std::string, AssetId>> parts{ { "Material/A", AssetId{ 10 } } };
        REQUIRE(database->addSubAssets(0, "a.gltf", parts));
        CHECK_FALSE(database->apply(*walked).value().has_value());

        walked = AssetDatabase::walk(database->walkDesc());
        REQUIRE(walked);
        root.write("b.scene", R"({"type":"Scene","id":"0000000000000002","version":1})");
        REQUIRE(database->rescan());
        CHECK_FALSE(database->apply(*walked).value().has_value());
        CHECK(database->find(AssetId{ 2 }));
        CHECK(database->find(AssetId{ 10 }));
    }

    TEST_CASE("an apply that fails keeps the entries and the generation")
    {
        TempRoot root;
        root.write("a.scene", R"({"type":"Scene","id":"0000000000000001","version":1})");
        auto database = AssetDatabase::scan({ .roots = { { root.path } } });
        REQUIRE(database);

        root.write("copy.scene", R"({"type":"Scene","id":"0000000000000001","version":1})");
        const auto generation = database->generation();
        const auto applied = database->apply(*AssetDatabase::walk(database->walkDesc()));
        REQUIRE_FALSE(applied);
        CHECK(applied.error().message.contains("a.scene"));
        CHECK(applied.error().message.contains("copy.scene"));
        CHECK(database->size() == 1);
        CHECK(database->generation() == generation);
    }

    TEST_CASE("a walk of a missing root fails")
    {
        TempRoot root;
        const auto walked = AssetDatabase::walk({ .roots = { { root.path / "missing" } } });
        REQUIRE_FALSE(walked);
        CHECK(walked.error().code == ErrorCode::FileNotFound);
    }
}
