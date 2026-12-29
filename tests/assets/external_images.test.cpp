#include <doctest/doctest.h>

import std;
import aegis.assets.data;
import aegis.assets.store;
import aegis.assets.importers;
import aegis.core;

using namespace aegis;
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
        path = std::filesystem::temp_directory_path() / std::format("aegis-images-test-{}-{}", AssetId::generate().toString(), counter++);
        std::filesystem::create_directories(path);
    }
    ~TempRoot()
    {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
    TempRoot(const TempRoot&) = delete;
    auto operator=(const TempRoot&) -> TempRoot& = delete;

    // A source file (its contents are never read) with a sidecar.
    void add(const std::string& relative, AssetId id, std::string importer, std::optional<bool> srgb = std::nullopt) const
    {
        const auto file = path / relative;
        std::filesystem::create_directories(file.parent_path());
        std::ofstream{ file, std::ios::binary } << "source";
        Sidecar sidecar{ .id = id, .importer = std::move(importer) };
        sidecar.settings.srgb = srgb;
        std::ofstream{ file.string() + ".meta", std::ios::binary } << writeSidecar(sidecar);
    }

    // Replaces the contents of a source added with add.
    void write(const std::string& relative, std::string_view text) const
    {
        std::ofstream{ path / relative, std::ios::binary } << text;
    }

    [[nodiscard]] auto scan() const -> std::unique_ptr<ProjectStore>
    {
        auto store = ProjectStore::open({ .scan = { .roots = { { path } } }, .importer = &assets::importer() });
        REQUIRE(store);
        return std::move(*store);
    }
};

class LogCapture
{
public:
    LogCapture()
    {
        log::setSink([this](const log::Message& message) {
            if (message.level == log::Level::Warn)
                warnings.emplace_back(message.text);
        });
    }
    ~LogCapture() { log::setSink({}); }
    LogCapture(const LogCapture&) = delete;
    auto operator=(const LogCapture&) -> LogCapture& = delete;

    std::vector<std::string> warnings;
};

// 'text' in UTF-8 as a path, whatever the process's code page.
auto utf8Path(std::string_view text) -> std::filesystem::path
{
    return std::filesystem::path{ std::u8string{ text.begin(), text.end() } };
}

auto external(std::string uri, bool srgb) -> ModelImage
{
    return ModelImage{ .name = uri, .uri = std::move(uri), .srgb = srgb };
}

auto entryOf(const AssetStore& store, std::string_view path) -> AssetEntry
{
    const auto id = store.find(0, path);
    REQUIRE(id);
    return *store.find(*id);
}
}

TEST_SUITE("assets::resolveExternalImages")
{
    TEST_CASE("an external image gets the ID of its file's texture asset")
    {
        TempRoot root;
        const AssetId albedo{ 10 }, normal{ 11 };
        root.add("models/helmet/Helmet.gltf", AssetId{ 1 }, "model");
        root.add("models/helmet/albedo.png", albedo, "texture", true);
        root.add("textures/normal.png", normal, "texture", false);
        const auto store = root.scan();

        ModelData model;
        model.images = { external("albedo.png", true), external("../../textures/normal.png", false) };
        const LogCapture log;
        resolveExternalImages(*store, entryOf(*store, "models/helmet/Helmet.gltf"), model);
        CHECK(model.images[0].texture == albedo);
        CHECK(model.images[1].texture == normal);
        CHECK(log.warnings.empty());
    }

    TEST_CASE("a model in an accented folder finds its accented image")
    {
        TempRoot root;
        const AssetId bark{ 10 };
        const auto folder = root.path / utf8Path("models/b\u00e4ume");
        std::filesystem::create_directories(folder);
        const auto add = [&folder](std::string_view name, AssetId id, std::string importer, std::string_view text) {
            std::ofstream{ folder / utf8Path(name), std::ios::binary } << text;
            std::ofstream{ folder / utf8Path(std::format("{}.meta", name)), std::ios::binary } << writeSidecar({ .id = id, .importer = std::move(importer) });
        };
        add("tree.gltf", AssetId{ 1 }, "model", "{ \"asset\": { \"version\": \"2.0\" }, \"images\": [ { \"uri\": \"rinde_\u00e4.png\" } ] }");
        add("rinde_\u00e4.png", bark, "texture", "source");
        const auto store = root.scan();
        const auto* tree = store->find(AssetId{ 1 });
        REQUIRE(tree);

        ModelData model;
        model.images = { external("rinde_\u00e4.png", true) };
        const LogCapture log;
        resolveExternalImages(*store, *tree, model);
        CHECK(model.images[0].texture == bark);
        CHECK(externalTextures(*store, *tree) == std::vector{ bark });
        CHECK(log.warnings.empty());
    }

    TEST_CASE("two models that use one image get the same ID")
    {
        TempRoot root;
        const AssetId shared{ 10 };
        root.add("models/a/A.gltf", AssetId{ 1 }, "model");
        root.add("models/b/B.gltf", AssetId{ 2 }, "model");
        root.add("models/shared.png", shared, "texture", true);
        const auto store = root.scan();

        ModelData a, b;
        a.images = { external("../shared.png", true) };
        b.images = { external("../a/../shared.png", true) };
        resolveExternalImages(*store, entryOf(*store, "models/a/A.gltf"), a);
        resolveExternalImages(*store, entryOf(*store, "models/b/B.gltf"), b);
        CHECK(a.images[0].texture == shared);
        CHECK(b.images[0].texture == shared);
    }

    TEST_CASE("a usage the image's settings disagree with warns once naming both files")
    {
        TempRoot root;
        root.add("models/Helmet.gltf", AssetId{ 1 }, "model");
        root.add("models/normal.png", AssetId{ 10 }, "texture"); // No setting: imported as sRGB
        const auto store = root.scan();

        ModelData model;
        model.images = { external("normal.png", false) };
        const LogCapture log;
        resolveExternalImages(*store, entryOf(*store, "models/Helmet.gltf"), model);
        CHECK(model.images[0].texture == AssetId{ 10 });
        REQUIRE(log.warnings.size() == 1);
        CHECK(log.warnings[0].contains("models/Helmet.gltf"));
        CHECK(log.warnings[0].contains("models/normal.png"));
        CHECK(log.warnings[0].contains("\"srgb\": false"));
    }

    TEST_CASE("an image without a texture asset keeps no ID and warns")
    {
        TempRoot root;
        root.add("models/Helmet.gltf", AssetId{ 1 }, "model");
        root.add("models/scene.gltf", AssetId{ 2 }, "model");
        const auto store = root.scan();

        ModelData model;
        model.images = { external("missing.png", true), external("scene.gltf", true), external("../../outside.png", true) };
        const LogCapture log;
        resolveExternalImages(*store, entryOf(*store, "models/Helmet.gltf"), model);
        for (const auto& image : model.images)
            CHECK_FALSE(image.texture.valid());
        CHECK(log.warnings.size() == 3);
    }

    TEST_CASE("embedded images are left alone")
    {
        TempRoot root;
        root.add("models/Helmet.gltf", AssetId{ 1 }, "model");
        const auto store = root.scan();

        ModelData model;
        model.images = { ModelImage{ .name = "embedded", .srgb = true } };
        const LogCapture log;
        resolveExternalImages(*store, entryOf(*store, "models/Helmet.gltf"), model);
        CHECK_FALSE(model.images[0].texture.valid());
        CHECK(log.warnings.empty());
    }
}

TEST_SUITE("assets::externalTextures")
{
    TEST_CASE("gives the texture assets a model file's images name, each once, without importing it")
    {
        TempRoot root;
        const AssetId albedo{ 10 }, normal{ 11 };
        root.add("models/helmet/Helmet.gltf", AssetId{ 1 }, "model");
        root.add("models/helmet/albedo.png", albedo, "texture", true);
        root.add("textures/normal.png", normal, "texture", false);
        // Its buffer does not exist, so an import would fail
        root.write("models/helmet/Helmet.gltf", R"json({ "asset": { "version": "2.0" },
  "buffers": [ { "byteLength": 4, "uri": "missing.bin" } ],
  "images": [ { "uri": "../../textures/normal.png" }, { "uri": "albedo.png" }, { "uri": "./albedo.png" } ] })json");
        const auto store = root.scan();

        const LogCapture log;
        CHECK(externalTextures(*store, entryOf(*store, "models/helmet/Helmet.gltf")) == std::vector{ normal, albedo });
        CHECK(log.warnings.empty());
    }

    TEST_CASE("leaves out, silently, an image without a texture asset and a file it cannot read")
    {
        TempRoot root;
        const AssetId albedo{ 10 };
        root.add("models/Helmet.gltf", AssetId{ 1 }, "model");
        root.add("models/Broken.gltf", AssetId{ 2 }, "model");
        root.add("models/albedo.png", albedo, "texture", true);
        root.add("models/scene.gltf", AssetId{ 3 }, "model");
        root.write("models/Helmet.gltf", R"json({ "asset": { "version": "2.0" },
  "images": [ { "uri": "missing.png" }, { "uri": "scene.gltf" }, { "uri": "../../outside.png" }, { "uri": "albedo.png" } ] })json");
        root.write("models/Broken.gltf", "this is not glTF");
        const auto store = root.scan();

        const LogCapture log;
        CHECK(externalTextures(*store, entryOf(*store, "models/Helmet.gltf")) == std::vector{ albedo });
        CHECK(externalTextures(*store, entryOf(*store, "models/Broken.gltf")).empty());
        CHECK(log.warnings.empty());
    }
}

TEST_SUITE("assets::detail::externalImagePath")
{
    TEST_CASE("resolves a URI relative to the model's folder")
    {
        CHECK(detail::externalImagePath("models/helmet/Helmet.gltf", "albedo.png") == "models/helmet/albedo.png");
        CHECK(detail::externalImagePath("models/helmet/Helmet.gltf", "textures/albedo.png") == "models/helmet/textures/albedo.png");
        CHECK(detail::externalImagePath("models/helmet/Helmet.gltf", "../albedo.png") == "models/albedo.png");
        CHECK(detail::externalImagePath("models/helmet/Helmet.gltf", "./a/../albedo.png") == "models/helmet/albedo.png");
        CHECK(detail::externalImagePath("Helmet.gltf", "albedo.png") == "albedo.png");
    }

    TEST_CASE("rejects a URI outside the root")
    {
        CHECK_FALSE(detail::externalImagePath("models/Helmet.gltf", "../../albedo.png"));
        CHECK_FALSE(detail::externalImagePath("Helmet.gltf", "../albedo.png"));
        CHECK_FALSE(detail::externalImagePath("models/Helmet.gltf", "/albedo.png"));
    }
}
