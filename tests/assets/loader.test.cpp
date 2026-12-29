#include <doctest/doctest.h>

import std;
import aegis.assets;
import aegis.assets.importers;
import aegis.assets.store;

namespace
{
using namespace aegis;
using assets::AssetId;
using assets::ImportCache;
using assets::Loader;
using assets::ProjectStore;

// A 2x2 RGBA PNG (the one image_data.test.cpp decodes).
constexpr std::array<std::uint8_t, 80> pngBytes{ 0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d,
    0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02, 0x08, 0x06, 0x00, 0x00, 0x00, 0x72, 0xb6,
    0x0d, 0x24, 0x00, 0x00, 0x00, 0x17, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9c, 0x63, 0xf8, 0xcf, 0xc0, 0xf0, 0x1f, 0x08,
    0x1b, 0x18, 0x80, 0xf4, 0x7f, 0x2e, 0x11, 0x39, 0x06, 0x00, 0x3b, 0x7c, 0x05, 0xb8, 0x43, 0xcc, 0xa5, 0x25, 0x00,
    0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82 };

auto base64(std::span<const std::uint8_t> bytes) -> std::string
{
    constexpr std::string_view alphabet{ "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/" };
    std::string out;
    for (std::size_t i = 0; i < bytes.size(); i += 3)
    {
        const auto count = std::min<std::size_t>(3, bytes.size() - i);
        std::uint32_t chunk{ 0 };
        for (std::size_t j = 0; j < 3; ++j)
            chunk = (chunk << 8) | (j < count ? bytes[i + j] : 0);
        for (std::size_t j = 0; j < 4; ++j)
            out += j <= count ? alphabet[(chunk >> (18 - 6 * j)) & 63] : '=';
    }
    return out;
}

// Three positions, three uvs and three 16-bit indices.
auto triangleBuffer() -> std::vector<std::uint8_t>
{
    std::vector<std::uint8_t> bytes;
    const auto put = [&](auto value) {
        const auto* first = reinterpret_cast<const std::uint8_t*>(&value);
        bytes.insert(bytes.end(), first, first + sizeof(value));
    };
    for (const float value : { 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f })
        put(value);
    for (const float value : { 0.0f, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f })
        put(value);
    for (const std::uint16_t index : { 0, 1, 2 })
        put(index);
    return bytes;
}

// A self-contained triangle whose material reads the embedded PNG (image 0, base color) and the external
// tex.png (image 1, metal/roughness).
auto triangleGltf() -> std::string
{
    return std::format(R"json({{
  "asset": {{ "version": "2.0" }},
  "buffers": [ {{ "byteLength": 66, "uri": "data:application/octet-stream;base64,{}" }} ],
  "bufferViews": [
    {{ "buffer": 0, "byteOffset": 0, "byteLength": 36 }},
    {{ "buffer": 0, "byteOffset": 36, "byteLength": 24 }},
    {{ "buffer": 0, "byteOffset": 60, "byteLength": 6 }}
  ],
  "accessors": [
    {{ "bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3", "min": [0, 0, 0], "max": [1, 1, 0] }},
    {{ "bufferView": 1, "componentType": 5126, "count": 3, "type": "VEC2" }},
    {{ "bufferView": 2, "componentType": 5123, "count": 3, "type": "SCALAR" }}
  ],
  "images": [ {{ "name": "albedo", "uri": "data:image/png;base64,{}" }}, {{ "uri": "tex.png" }} ],
  "textures": [ {{ "source": 0 }}, {{ "source": 1 }} ],
  "materials": [ {{ "name": "m", "pbrMetallicRoughness": {{ "baseColorTexture": {{ "index": 0 }}, "metallicRoughnessTexture": {{ "index": 1 }} }} }} ],
  "meshes": [ {{ "name": "tri", "primitives": [ {{ "attributes": {{ "POSITION": 0, "TEXCOORD_0": 1 }}, "indices": 2, "material": 0 }} ] }} ],
  "nodes": [ {{ "name": "n", "mesh": 0 }} ],
  "scenes": [ {{ "nodes": [0] }} ]
}})json",
        base64(triangleBuffer()), base64(pngBytes));
}

auto imported() -> assets::ModelData
{
    const auto text = triangleGltf();
    auto model = assets::importGltf(std::as_bytes(std::span{ text }));
    REQUIRE(model.has_value());
    REQUIRE(model->images.size() == 2);
    return std::move(*model);
}

// A store with no files and no import cache, so it makes an embedded image's texture data each time.
auto uncachedStore() -> std::unique_ptr<ProjectStore>
{
    auto opened = ProjectStore::open({ .importer = &assets::importer() });
    REQUIRE(opened);
    return std::move(*opened);
}

// A folder with the triangle model and an import cache folder, removed on destruction, and a development store of
// that cache (with no roots: prepareModel reads only its embedded textures).
struct Fixture
{
    std::filesystem::path root;
    std::filesystem::path model;
    ImportCache cache;
    std::unique_ptr<ProjectStore> store;

    Fixture()
    {
        static std::atomic<int> counter{ 0 };
        root = std::filesystem::temp_directory_path() / std::format("aegis-loader-test-{}-{}", AssetId::generate().toString(), counter++);
        std::filesystem::create_directories(root / "assets");
        model = root / "assets" / "tri.gltf";
        cache = ImportCache{ root / "cache", &assets::importer() };
        auto opened = ProjectStore::open({ .importCache = root / "cache", .importer = &assets::importer() });
        REQUIRE(opened);
        store = std::move(*opened);
        std::ofstream{ model, std::ios::binary } << triangleGltf();
    }
    ~Fixture()
    {
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
    }
    Fixture(const Fixture&) = delete;
    auto operator=(const Fixture&) -> Fixture& = delete;
};

// The embedded image's texture data: 2x2 sRGB (it is base color) with its two mips.
auto checkEmbedded(const assets::PreparedModel& prepared) -> void
{
    REQUIRE(prepared.textures.size() == 2);
    REQUIRE(prepared.textures[0].has_value());
    const auto& texture = *prepared.textures[0];
    CHECK(texture.format == assets::TextureFormat::RGBA8Srgb);
    CHECK(texture.width == 2);
    CHECK(texture.height == 2);
    CHECK(texture.mipLevels == 2);
    CHECK(texture.pixels.size() == (2 * 2 + 1) * 4);
    CHECK_FALSE(prepared.textures[1].has_value()); // External: a texture asset of its own
}
}

TEST_SUITE("assets::prepareModel")
{
    TEST_CASE("without an import cache an embedded image's texture data is made from its decoded pixels")
    {
        const auto prepared = prepareModel(imported(), *uncachedStore());
        REQUIRE(prepared.has_value());
        CHECK(prepared->model.images.size() == 2);
        checkEmbedded(*prepared);
    }

    TEST_CASE("with an import cache an embedded image's texture data is its texture entry")
    {
        const Fixture fixture;
        const auto prepared = prepareModel(imported(), *fixture.store);
        REQUIRE(prepared.has_value());
        checkEmbedded(*prepared);
        const auto& image = prepared->model.images[0];
        CHECK(std::filesystem::exists(fixture.cache.textureEntryDirectory(image.encoded, { .name = image.name, .srgb = true })));

        const auto uncached = prepareModel(imported(), *uncachedStore());
        REQUIRE(uncached.has_value());
        CHECK(*prepared->textures[0] == *uncached->textures[0]);
    }

    TEST_CASE("a model read from the import cache gets its embedded image's texture data without decoded pixels")
    {
        const Fixture fixture;
        REQUIRE(fixture.cache.loadModel(fixture.model, {}).has_value()); // Writes the entries
        auto cached = fixture.cache.loadModel(fixture.model, {});
        REQUIRE(cached.has_value());
        REQUIRE(cached->cached);
        REQUIRE(cached->model.images.size() == 2);
        REQUIRE(cached->model.images[0].data.pixels.empty());

        const auto prepared = prepareModel(std::move(cached->model), *fixture.store);
        REQUIRE(prepared.has_value());
        checkEmbedded(*prepared);
        const auto uncached = prepareModel(imported(), *uncachedStore());
        REQUIRE(uncached.has_value());
        CHECK(*prepared->textures[0] == *uncached->textures[0]);
    }
}
