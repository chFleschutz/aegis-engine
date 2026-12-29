#include <doctest/doctest.h>

import std;
import aegis.assets.data;
import aegis.assets.store;
import aegis.assets.importers;

namespace
{
using namespace aegis;
using assets::AssetEntry;
using assets::AssetId;
using assets::ErrorCode;
using assets::PakStore;
using assets::PakWriter;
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

auto bytesOf(std::string_view text) -> std::vector<std::byte>
{
    const auto bytes = std::as_bytes(std::span{ text });
    return { bytes.begin(), bytes.end() };
}

auto readFile(const std::filesystem::path& path) -> std::vector<std::byte>
{
    std::ifstream stream{ path, std::ios::binary };
    const std::string text{ std::istreambuf_iterator<char>{ stream }, {} };
    return bytesOf(text);
}

// A folder of its own for a test's paks, which removes itself.
class PakFolder
{
public:
    PakFolder()
    {
        static std::atomic<int> counter{ 0 };
        m_path = std::filesystem::temp_directory_path() / std::format("aegis-pak-folder-{}-{}", AssetId::generate().toString(), counter++);
        std::filesystem::create_directories(m_path);
    }
    ~PakFolder()
    {
        std::error_code ec;
        std::filesystem::remove_all(m_path, ec);
    }
    PakFolder(const PakFolder&) = delete;
    auto operator=(const PakFolder&) -> PakFolder& = delete;

    [[nodiscard]] auto pak() const -> std::filesystem::path { return m_path / "Game.pak"; }

    // The names of the files in the folder, sorted.
    [[nodiscard]] auto files() const -> std::vector<std::string>
    {
        std::vector<std::string> names;
        for (const auto& file : std::filesystem::directory_iterator{ m_path })
            names.push_back(file.path().filename().string());
        std::ranges::sort(names);
        return names;
    }

private:
    std::filesystem::path m_path;
};

auto createWriter(const std::filesystem::path& path) -> PakWriter
{
    auto writer = PakWriter::create(path);
    REQUIRE_MESSAGE(writer, (writer ? std::string{} : assets::describe(writer.error())));
    return std::move(*writer);
}

auto writePak(PakWriter& writer) -> void
{
    const auto written = writer.write();
    REQUIRE_MESSAGE(written, (written ? std::string{} : assets::describe(written.error())));
}

auto sameMesh(const assets::MeshData& a, const assets::MeshData& b) -> bool
{
    return a.vertices.size() == b.vertices.size() && std::memcmp(a.vertices.data(), b.vertices.data(), a.vertices.size() * sizeof(assets::Vertex)) == 0 && a.indices == b.indices && a.meshlets.size() == b.meshlets.size() && std::memcmp(a.meshlets.data(), b.meshlets.data(), a.meshlets.size() * sizeof(assets::Meshlet)) == 0 && a.meshletVertices == b.meshletVertices && a.meshletPrimitives == b.meshletPrimitives;
}

constexpr std::string_view sceneText{ R"({"type":"Scene","id":"00000000000000a1","version":1})" };
constexpr std::string_view projectText{ R"({"name":"Paked"})" };
const AssetId meshPart{ 0x5eed };

// A project with a model (with an embedded image), a texture, an audio clip and a scene, its development store, and
// a pak that holds the project as a cook writes it (with a part of the model and the named blob project.aegis).
struct Fixture
{
    std::filesystem::path root;
    std::unique_ptr<ProjectStore> project;
    std::filesystem::path pakPath;

    Fixture()
    {
        static std::atomic<int> counter{ 0 };
        root = std::filesystem::temp_directory_path() / std::format("aegis-pak-test-{}-{}", AssetId::generate().toString(), counter++);
        std::filesystem::create_directories(root / "content" / "levels");
        write("tri.gltf", triangleGltf());
        write("tex.png", std::string{ reinterpret_cast<const char*>(pngBytes.data()), pngBytes.size() });
        write("hit.wav", "RIFF and some samples");
        write("music.ogg", "OggS and some packets");
        write("music.ogg.meta", R"({"id":"00000000000000a2","importer":"audio","settings":{"streamed":true}})");
        write("levels/start.scene", sceneText);
        auto opened = ProjectStore::open({ .scan = { .roots = { { root / "content" } }, .createSidecars = true }, .importCache = root / "cache", .importer = &assets::importer() });
        REQUIRE(opened);
        project = std::move(*opened);
        pakPath = root / "Paked.pak";
        auto pak = cook();
        writePak(pak);
    }
    ~Fixture()
    {
        project.reset();
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
    }
    Fixture(const Fixture&) = delete;
    auto operator=(const Fixture&) -> Fixture& = delete;

    void write(const std::string& file, std::string_view bytes) const
    {
        std::ofstream{ root / "content" / file, std::ios::binary } << bytes;
    }

    [[nodiscard]] auto entry(std::string_view path) const -> const AssetEntry&
    {
        const auto id = project->find(ProjectStore::projectRoot, path);
        REQUIRE(id);
        return *project->find(*id);
    }

    // What a cook puts into a pak: the import cache's entries and the native files' bytes, an embedded image's file
    // replaced by its texture blob.
    [[nodiscard]] auto cook() const -> PakWriter
    {
        auto pak = createWriter(pakPath);
        for (const auto& entry : project->entries())
        {
            auto sidecar = project->sidecar(entry).value_or("");
            const auto importer = assets::importerFor(entry.path);
            if (importer == "model")
            {
                const auto model = project->loadModel(entry, nullptr);
                REQUIRE(model);
                const auto directory = project->importCache().entryDirectory(project->absolutePath(entry), entry.settings);
                REQUIRE(directory);
                const auto json = readFile(*directory / "model.json");
                const auto names = assets::modelEntryFiles(json, entry.path);
                REQUIRE(names);
                std::map<std::string, std::vector<std::byte>, std::less<>> files;
                for (const auto& name : *names)
                    files.emplace(name, readFile(*directory / name));
                // The embedded images' files are the last ones, in the images' order
                auto embedded = names->end() - std::ranges::count_if(model->model.images, [](const auto& image) { return !image.encoded.empty(); });
                for (const auto& image : model->model.images)
                {
                    if (image.encoded.empty())
                        continue;
                    const auto texture = project->loadEmbeddedTexture(image.encoded, { .name = image.name, .srgb = image.srgb }, nullptr);
                    REQUIRE(texture);
                    auto blob = assets::writeTextureBlob(texture->texture, 0);
                    REQUIRE(blob);
                    files[*embedded++] = std::move(*blob);
                }
                REQUIRE(pak.addModel(entry, json, files, std::move(sidecar)));
                REQUIRE(pak.add({ .id = meshPart, .root = entry.root, .path = entry.path, .key = "StaticMesh/tri/0", .type = "StaticMesh", .settings = {} }));
            }
            else if (importer == "texture")
            {
                const auto texture = project->loadTexture(entry, { .name = entry.path, .srgb = assets::textureSrgb(entry.settings, true) });
                REQUIRE(texture);
                auto blob = assets::writeTextureBlob(texture->texture, 0);
                REQUIRE(blob);
                REQUIRE(pak.add(entry, { std::move(*blob) }, std::move(sidecar)));
            }
            else if (importer == "audio")
            {
                auto audio = project->loadAudio(entry);
                REQUIRE(audio);
                REQUIRE(pak.add(entry, { std::move(audio->bytes) }, std::move(sidecar)));
            }
            else
            {
                const auto text = project->read(entry);
                REQUIRE(text);
                REQUIRE(pak.add(entry, { bytesOf(*text) }, std::move(sidecar)));
            }
        }
        REQUIRE(pak.addNamed("project.aegis", bytesOf(projectText)));
        return pak;
    }

    [[nodiscard]] auto open() const -> std::unique_ptr<PakStore>
    {
        auto pak = PakStore::open(pakPath);
        REQUIRE(pak);
        return std::move(*pak);
    }
};

// A pak of two scenes (IDs 1 and 2, 'a.scene' and 'b.scene'), small enough to damage by offset. Its layout:
// the 64-byte header, two 40-byte entry rows (at 64), two 24-byte path rows (at 144), two 16-byte blob rows (at
// 192), then the strings (at 224).
auto writeTwoScenes(const std::filesystem::path& path, std::string_view first = "first") -> void
{
    auto pak = createWriter(path);
    REQUIRE(pak.add({ .id = AssetId{ 1 }, .root = 0, .path = "a.scene", .key = "", .type = "Scene", .settings = {} }, { bytesOf(first) }));
    REQUIRE(pak.add({ .id = AssetId{ 2 }, .root = 0, .path = "b.scene", .key = "", .type = "Scene", .settings = {} }, { bytesOf("second") }));
    writePak(pak);
}

auto twoScenes() -> std::vector<std::byte>
{
    const PakFolder folder;
    writeTwoScenes(folder.pak());
    return readFile(folder.pak());
}

constexpr std::size_t entryRows{ 64 };
constexpr std::size_t pathRows{ 144 };
constexpr std::size_t blobRows{ 192 };

template<typename T>
auto put(std::vector<std::byte>& bytes, std::size_t offset, T value) -> void
{
    std::memcpy(bytes.data() + offset, &value, sizeof(T));
}

template<typename T>
auto get(const std::vector<std::byte>& bytes, std::size_t offset) -> T
{
    T value{};
    std::memcpy(&value, bytes.data() + offset, sizeof(T));
    return value;
}

// Opens 'bytes' written to a file of its own.
auto openBytes(const std::vector<std::byte>& bytes) -> std::expected<std::unique_ptr<PakStore>, assets::Error>
{
    static std::atomic<int> counter{ 0 };
    const auto path = std::filesystem::temp_directory_path() / std::format("aegis-pak-test-{}-{}.pak", AssetId::generate().toString(), counter++);
    {
        std::ofstream out{ path, std::ios::binary };
        out.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
    }
    auto pak = PakStore::open(path);
    std::error_code ec;
    std::filesystem::remove(path, ec);
    return pak;
}

auto failsWith(const std::vector<std::byte>& bytes, ErrorCode code, std::string_view text) -> void
{
    const auto pak = openBytes(bytes);
    REQUIRE_FALSE(pak);
    CHECK(pak.error().code == code);
    CHECK(pak.error().message.contains(".pak"));
    CHECK_MESSAGE(pak.error().message.contains(text), pak.error().message);
}
}

TEST_SUITE("assets::PakStore")
{
    TEST_CASE("a cooked project's entries are the development store's")
    {
        const Fixture fixture;
        const auto pak = fixture.open();
        REQUIRE(pak->entries().size() == fixture.project->entries().size() + 1);
        for (const auto& entry : fixture.project->entries())
        {
            const auto* cooked = pak->find(entry.id);
            REQUIRE(cooked);
            CHECK(*cooked == entry);
        }
        CHECK(std::ranges::is_sorted(pak->entries(), {}, &AssetEntry::id));
    }

    TEST_CASE("a model loads through the same calls as from the development store")
    {
        const Fixture fixture;
        const auto pak = fixture.open();
        const auto& entry = fixture.entry("tri.gltf");
        const auto project = fixture.project->loadModel(entry, nullptr);
        const auto cooked = pak->loadModel(entry, nullptr);
        REQUIRE(project);
        REQUIRE(cooked);
        CHECK(cooked->cached);
        const auto& a = project->model;
        const auto& b = cooked->model;
        CHECK(b.name == a.name);
        REQUIRE(b.meshes.size() == 1);
        REQUIRE(b.meshes[0].primitives.size() == 1);
        CHECK(sameMesh(b.meshes[0].primitives[0].mesh, a.meshes[0].primitives[0].mesh));
        REQUIRE(b.materials.size() == 1);
        CHECK(b.materials[0].baseColorImage == a.materials[0].baseColorImage);
        REQUIRE(b.images.size() == 2);
        CHECK(b.images[1].uri == "tex.png");
        CHECK(b.images[1].encoded.empty());

        // The embedded image holds its texture blob, which loads as the development store's texture
        const auto& image = a.images[0];
        const auto expected = fixture.project->loadEmbeddedTexture(image.encoded, { .name = image.name, .srgb = image.srgb }, nullptr);
        const auto texture = pak->loadEmbeddedTexture(b.images[0].encoded, { .name = image.name, .srgb = image.srgb }, nullptr);
        REQUIRE(expected);
        REQUIRE(texture);
        CHECK(texture->cached);
        CHECK(texture->texture == expected->texture);
    }

    TEST_CASE("a model's external images are read from its cooked entry, as the development store reads them")
    {
        const Fixture fixture;
        const auto pak = fixture.open();
        const auto& entry = fixture.entry("tri.gltf");
        const auto cooked = pak->modelImages(entry);
        REQUIRE(cooked);
        CHECK(*cooked == std::vector<std::string>{ "tex.png" });
        const auto project = fixture.project->modelImages(entry);
        REQUIRE(project);
        CHECK(*project == *cooked);

        // An asset that is no model has no model entry
        CHECK_FALSE(pak->modelImages(fixture.entry("tex.png")));
    }

    TEST_CASE("a texture, an audio clip and a scene load as from the development store")
    {
        const Fixture fixture;
        const auto pak = fixture.open();

        const auto& texture = fixture.entry("tex.png");
        const assets::TextureImport import{ .name = texture.path, .srgb = assets::textureSrgb(texture.settings, true) };
        const auto projectTexture = fixture.project->loadTexture(texture, import);
        const auto cookedTexture = pak->loadTexture(texture, import);
        REQUIRE(projectTexture);
        REQUIRE(cookedTexture);
        CHECK(cookedTexture->cached);
        CHECK(cookedTexture->texture == projectTexture->texture);

        const auto& audio = fixture.entry("hit.wav");
        const auto clip = pak->loadAudio(audio);
        REQUIRE(clip);
        CHECK(clip->cached);
        CHECK(clip->bytes == bytesOf("RIFF and some samples"));

        const auto scene = pak->read(fixture.entry("levels/start.scene"));
        REQUIRE(scene);
        CHECK(*scene == sceneText);
    }

    TEST_CASE("an audio entry has its sidecar's streamed setting")
    {
        const Fixture fixture;
        const auto pak = fixture.open();
        const auto* music = pak->find(fixture.entry("music.ogg").id);
        REQUIRE(music);
        CHECK(music->settings.streamed);
        const auto* hit = pak->find(fixture.entry("hit.wav").id);
        REQUIRE(hit);
        CHECK_FALSE(hit->settings.streamed);
    }

    TEST_CASE("a foreign file's sidecar is kept, also for its parts")
    {
        const Fixture fixture;
        const auto pak = fixture.open();
        const auto& model = fixture.entry("tri.gltf");
        const auto sidecar = fixture.project->sidecar(model);
        REQUIRE(sidecar);
        CHECK(pak->sidecar(model) == sidecar);
        CHECK(pak->sidecar(*pak->find(meshPart)) == sidecar);
        CHECK_FALSE(pak->sidecar(fixture.entry("levels/start.scene")));
    }

    TEST_CASE("a named blob is read by its name and is no asset")
    {
        const Fixture fixture;
        const auto pak = fixture.open();
        const auto project = pak->readNamed("project.aegis");
        REQUIRE(project);
        CHECK(*project == bytesOf(projectText));
        CHECK_FALSE(pak->find(2, "project.aegis"));

        const auto missing = pak->readNamed("other.aegis");
        REQUIRE_FALSE(missing);
        CHECK(missing.error().code == ErrorCode::FileNotFound);
    }

    TEST_CASE("IDs and paths are found as in the development store")
    {
        const Fixture fixture;
        const auto pak = fixture.open();
        for (const auto& entry : fixture.project->entries())
            CHECK(pak->find(entry.root, entry.path, entry.key) == entry.id);
        CHECK(pak->find(ProjectStore::projectRoot, "tri.gltf", "StaticMesh/tri/0") == meshPart);
        CHECK(pak->find(meshPart)->type == "StaticMesh");
    }

    TEST_CASE("a missing ID or path is not found")
    {
        const Fixture fixture;
        const auto pak = fixture.open();
        CHECK(pak->find(AssetId{ 0x1234 }) == nullptr);
        CHECK_FALSE(pak->find(ProjectStore::projectRoot, "missing.png"));
        CHECK_FALSE(pak->find(ProjectStore::engineRoot, "tex.png"));
        CHECK_FALSE(pak->find(ProjectStore::projectRoot, "tri.gltf", "StaticMesh/tri/1"));

        const AssetEntry unknown{ .id = AssetId{ 0x1234 }, .root = 0, .path = "missing.scene", .key = "", .type = "Scene", .settings = {} };
        const auto read = pak->read(unknown);
        REQUIRE_FALSE(read);
        CHECK(read.error().code == ErrorCode::InvalidArgument);
        const auto part = pak->read(*pak->find(meshPart));
        REQUIRE_FALSE(part);
        CHECK(part.error().code == ErrorCode::InvalidData);
    }

    TEST_CASE("a damaged mesh blob fails the model's load, naming the pak and the model")
    {
        const Fixture fixture;
        const auto& entry = fixture.entry("tri.gltf");
        const auto directory = fixture.project->importCache().entryDirectory(fixture.project->absolutePath(entry), entry.settings);
        REQUIRE(directory);
        const auto json = readFile(*directory / "model.json");
        const auto names = assets::modelEntryFiles(json, entry.path);
        REQUIRE(names);
        std::map<std::string, std::vector<std::byte>, std::less<>> files;
        for (const auto& name : *names)
            files.emplace(name, bytesOf("not a blob"));
        const auto path = fixture.root / "Damaged.pak";
        auto writer = createWriter(path);
        REQUIRE(writer.addModel(entry, json, files, ""));
        writePak(writer);

        const auto pak = PakStore::open(path);
        REQUIRE(pak);
        const auto model = (*pak)->loadModel(entry, nullptr);
        REQUIRE_FALSE(model);
        CHECK(model.error().message.contains("Damaged.pak"));
        CHECK(model.error().message.contains("tri.gltf"));
    }

    TEST_CASE("loads run on several threads at once")
    {
        const Fixture fixture;
        const auto pak = fixture.open();
        const auto& entry = fixture.entry("tri.gltf");
        std::vector<std::jthread> threads;
        std::atomic<int> loaded{ 0 };
        for (int i = 0; i < 4; ++i)
        {
            threads.emplace_back([&] {
                for (int j = 0; j < 8; ++j)
                    loaded += pak->loadModel(entry, nullptr).has_value() ? 1 : 0;
            });
        }
        threads.clear();
        CHECK(loaded == 32);
    }

    TEST_CASE("an unreadable pak is an error")
    {
        const auto pak = PakStore::open(std::filesystem::temp_directory_path() / "aegis-pak-test-missing.pak");
        REQUIRE_FALSE(pak);
        CHECK(pak.error().code == ErrorCode::FileNotFound);
        CHECK(pak.error().message.contains("aegis-pak-test-missing.pak"));
    }

    TEST_CASE("a truncated pak is an error")
    {
        const auto bytes = twoScenes();
        REQUIRE(openBytes(bytes));
        failsWith({ bytes.begin(), bytes.begin() + 20 }, ErrorCode::InvalidData, "truncated");
        failsWith({ bytes.begin(), bytes.begin() + pathRows }, ErrorCode::InvalidData, "truncated");
        failsWith({ bytes.begin(), bytes.end() - 1 }, ErrorCode::InvalidData, "blob 1");
    }

    TEST_CASE("a wrong magic or version is an error")
    {
        auto magic = twoScenes();
        magic[0] = std::byte{ 'X' };
        failsWith(magic, ErrorCode::DecodeFailed, "magic");

        auto version = twoScenes();
        put(version, 4, assets::pakVersion + 1);
        failsWith(version, ErrorCode::UnsupportedFormat, "version");
    }

    TEST_CASE("a corrupt table is an error")
    {
        auto offset = twoScenes();
        put(offset, blobRows + 16, std::uint64_t{ 1 } << 40);
        failsWith(offset, ErrorCode::InvalidData, "blob 1");

        auto blobs = twoScenes();
        put(blobs, entryRows + 40 + 32, std::uint32_t{ 7 }); // The second entry's blob count
        failsWith(blobs, ErrorCode::InvalidData, "entry 1 (0000000000000002, 'b.scene') names blobs past");

        auto string = twoScenes();
        put(string, entryRows + 16, std::uint32_t{ 1'000'000 }); // The first entry's path
        failsWith(string, ErrorCode::InvalidData, "string block");

        auto count = twoScenes();
        put(count, 8, std::uint32_t{ 3 }); // An entry count that does not match the table offsets
        failsWith(count, ErrorCode::InvalidData, "corrupt header");

        auto order = twoScenes();
        put(order, entryRows, std::uint64_t{ 5 }); // The first entry's ID above the second's
        failsWith(order, ErrorCode::InvalidData, "out of order");

        auto root = twoScenes();
        put(root, pathRows, std::uint32_t{ 7 }); // The first path's root
        failsWith(root, ErrorCode::InvalidData, "path 0 ('a.scene' '') is in the unknown root 7");

        auto lost = twoScenes();
        put(lost, pathRows + 16, std::uint64_t{ 9 }); // The first path's ID, which no entry has
        failsWith(lost, ErrorCode::InvalidData, "path 0 ('a.scene' '')");
    }

    TEST_CASE("a duplicate ID or path in a pak is an error")
    {
        auto id = twoScenes();
        put(id, entryRows + 40, std::uint64_t{ 1 });
        failsWith(id, ErrorCode::InvalidData, "entry 1 (0000000000000001) has a duplicate ID");

        auto path = twoScenes();
        put(path, pathRows + 24 + 4, get<std::uint32_t>(path, pathRows + 4)); // The second path's string is the first's
        put(path, pathRows + 24 + 16, std::uint64_t{ 1 });
        failsWith(path, ErrorCode::InvalidData, "path 1 ('a.scene' '') is a duplicate path");
    }
}

TEST_SUITE("assets::PakWriter")
{
    TEST_CASE("the writer refuses duplicates")
    {
        const PakFolder folder;
        auto pak = createWriter(folder.pak());
        const AssetEntry scene{ .id = AssetId{ 1 }, .root = 0, .path = "a.scene", .key = "", .type = "Scene", .settings = {} };
        REQUIRE(pak.add(scene, { bytesOf("a") }));

        auto sameId = scene;
        sameId.path = "b.scene";
        const auto id = pak.add(sameId, { bytesOf("b") });
        REQUIRE_FALSE(id);
        CHECK(id.error().code == ErrorCode::InvalidArgument);
        CHECK(id.error().message.contains("0000000000000001"));

        auto samePath = scene;
        samePath.id = AssetId{ 2 };
        const auto path = pak.add(samePath, { bytesOf("b") });
        REQUIRE_FALSE(path);
        CHECK(path.error().code == ErrorCode::InvalidArgument);
        CHECK(path.error().message.contains("a.scene"));

        REQUIRE(pak.addNamed("project.aegis", bytesOf("{}")));
        const auto named = pak.addNamed("project.aegis", bytesOf("{}"));
        REQUIRE_FALSE(named);
        CHECK(named.error().code == ErrorCode::InvalidArgument);
    }

    TEST_CASE("the writer refuses an asset without an ID, in another root or with a part's sidecar")
    {
        const PakFolder folder;
        auto pak = createWriter(folder.pak());
        CHECK_FALSE(pak.add({ .id = {}, .root = 0, .path = "a.scene", .key = "", .type = "Scene", .settings = {} }));
        CHECK_FALSE(pak.add({ .id = AssetId{ 1 }, .root = 2, .path = "a.scene", .key = "", .type = "Scene", .settings = {} }));
        CHECK_FALSE(pak.add({ .id = AssetId{ 1 }, .root = 0, .path = "a.gltf", .key = "StaticMesh/a/0", .type = "StaticMesh", .settings = {} }, {}, "{}"));
    }

    TEST_CASE("a model entry needs every file it names")
    {
        const Fixture fixture;
        const auto& entry = fixture.entry("tri.gltf");
        const auto directory = fixture.project->importCache().entryDirectory(fixture.project->absolutePath(entry), entry.settings);
        REQUIRE(directory);
        const PakFolder folder;
        auto pak = createWriter(folder.pak());
        const auto added = pak.addModel(entry, readFile(*directory / "model.json"), {}, "");
        REQUIRE_FALSE(added);
        CHECK(added.error().code == ErrorCode::InvalidArgument);
        CHECK(added.error().message.contains("mesh-0-0.mesh"));
    }

    TEST_CASE("blobs start at multiples of 16 bytes")
    {
        const auto bytes = twoScenes();
        CHECK(get<std::uint64_t>(bytes, blobRows) % 16 == 0);
        CHECK(get<std::uint64_t>(bytes, blobRows + 16) % 16 == 0);
        CHECK(get<std::uint64_t>(bytes, blobRows + 24) == 6);
    }

    TEST_CASE("the tables are sorted by ID and the blobs lie in the order they were added")
    {
        const PakFolder folder;
        auto writer = createWriter(folder.pak());
        REQUIRE(writer.addNamed("project.aegis", bytesOf(projectText)));
        REQUIRE(writer.add({ .id = AssetId{ 2 }, .root = 0, .path = "a.scene", .key = "", .type = "Scene", .settings = {} }, { bytesOf("added first") }));
        REQUIRE(writer.add({ .id = AssetId{ 3 }, .root = 0, .path = "empty.scene", .key = "", .type = "Scene", .settings = {} }, { {} }));
        REQUIRE(writer.add({ .id = AssetId{ 1 }, .root = 0, .path = "b.scene", .key = "", .type = "Scene", .settings = {} }, { bytesOf("added last"), bytesOf("its second") }));
        writePak(writer);

        const auto bytes = readFile(folder.pak());
        const auto rows = get<std::uint64_t>(bytes, 40); // The blob table's offset, in the header
        const auto offset = [&](std::size_t blob) { return get<std::uint64_t>(bytes, rows + blob * 16); };
        // Rows: the entries' by ID (1's two, 2's, 3's), then the named blob's; offsets: as added
        CHECK(offset(4) < offset(2));
        CHECK(offset(2) < offset(3));
        CHECK(offset(3) <= offset(0));
        CHECK(offset(0) < offset(1));

        const auto pak = PakStore::open(folder.pak());
        REQUIRE_MESSAGE(pak, (pak ? std::string{} : assets::describe(pak.error())));
        CHECK((*pak)->read(*(*pak)->find(AssetId{ 1 })) == "added last");
        CHECK((*pak)->read(*(*pak)->find(AssetId{ 2 })) == "added first");
        CHECK((*pak)->read(*(*pak)->find(AssetId{ 3 })) == "");
        CHECK((*pak)->readNamed("project.aegis") == bytesOf(projectText));
    }

    TEST_CASE("a pak whose last blob is empty and one without blobs open")
    {
        const PakFolder folder;
        const AssetEntry scene{ .id = AssetId{ 1 }, .root = 0, .path = "a.scene", .key = "", .type = "Scene", .settings = {} };
        auto empty = createWriter(folder.pak());
        REQUIRE(empty.add(scene, { {} }));
        writePak(empty);
        CHECK(PakStore::open(folder.pak()));

        auto none = createWriter(folder.pak());
        REQUIRE(none.add(scene));
        writePak(none);
        CHECK(PakStore::open(folder.pak()));
    }

    TEST_CASE("a pak larger than a chunk of the copy is written whole, and rewritten only when its bytes change")
    {
        const PakFolder folder;
        std::vector<std::byte> large(9 * 1024 * 1024 + 5);
        for (std::size_t i = 0; i < large.size(); ++i)
            large[i] = static_cast<std::byte>((i * 2654435761u) >> 24);
        const auto write = [&] {
            auto writer = createWriter(folder.pak());
            REQUIRE(writer.addNamed("large", large));
            writePak(writer);
        };
        const auto stored = [&] {
            const auto pak = PakStore::open(folder.pak());
            REQUIRE(pak);
            return (*pak)->readNamed("large");
        };
        write();
        CHECK(stored() == large);
        const auto old = std::filesystem::last_write_time(folder.pak()) - std::chrono::hours{ 1 };
        std::filesystem::last_write_time(folder.pak(), old);

        write();
        CHECK(std::filesystem::last_write_time(folder.pak()) == old);
        CHECK(folder.files() == std::vector<std::string>{ "Game.pak" });

        // The same size, one byte of the last chunk changed
        large.back() ^= std::byte{ 1 };
        write();
        CHECK(std::filesystem::last_write_time(folder.pak()) != old);
        CHECK(stored() == large);
        CHECK(folder.files() == std::vector<std::string>{ "Game.pak" });
    }

    TEST_CASE("a writer keeps its blobs in a temporary file, which goes with it, and leaves the pak alone until write")
    {
        const PakFolder folder;
        writeTwoScenes(folder.pak());
        const auto before = readFile(folder.pak());
        // What a killed cook left goes
        std::ofstream{ folder.pak().string() + ".blobs.tmp", std::ios::binary } << "left by a killed cook";
        std::ofstream{ folder.pak().string() + ".tmp", std::ios::binary } << "left by a killed cook";
        {
            auto first = createWriter(folder.pak());
            REQUIRE(first.addNamed("project.aegis", bytesOf(projectText)));
            const auto writer = std::move(first);
            CHECK_FALSE(writer.failed());
            CHECK(folder.files() == std::vector<std::string>{ "Game.pak", "Game.pak.blobs.tmp" });
            CHECK(readFile(folder.pak().string() + ".blobs.tmp") == bytesOf(projectText));
        }
        CHECK(folder.files() == std::vector<std::string>{ "Game.pak" });
        CHECK(readFile(folder.pak()) == before);
    }

    TEST_CASE("a pak is written once")
    {
        const PakFolder folder;
        auto writer = createWriter(folder.pak());
        writePak(writer);
        const auto again = writer.write();
        REQUIRE_FALSE(again);
        CHECK(again.error().code == ErrorCode::InvalidArgument);
        const auto added = writer.addNamed("project.aegis", bytesOf(projectText));
        REQUIRE_FALSE(added);
        CHECK(added.error().code == ErrorCode::InvalidArgument);
    }

    TEST_CASE("a pak that cannot be written is an error naming the file, and leaves no temporary file")
    {
        const PakFolder folder;
        const auto missing = PakWriter::create(folder.pak().parent_path() / "missing" / "Game.pak");
        REQUIRE_FALSE(missing);
        CHECK(missing.error().code == ErrorCode::FileNotFound);
        CHECK(missing.error().message.contains("Cannot write"));
        CHECK(missing.error().message.contains("missing/Game.pak.blobs.tmp"));

        // A folder where the temporary pak goes
        const std::filesystem::path temporary{ folder.pak().string() + ".tmp" };
        std::filesystem::create_directory(temporary);
        auto blocked = createWriter(folder.pak());
        const auto written = blocked.write();
        REQUIRE_FALSE(written);
        CHECK(written.error().code == ErrorCode::FileNotFound);
        CHECK(written.error().message.contains("Cannot write"));
        CHECK(written.error().message.contains("Game.pak.tmp"));
        CHECK(folder.files() == std::vector<std::string>{ "Game.pak.tmp" }); // The folder, not the writer's to delete
        std::filesystem::remove(temporary);

        // A folder with a file where the pak goes
        std::filesystem::create_directories(folder.pak() / "inside");
        auto irreplaceable = createWriter(folder.pak());
        const auto replaced = irreplaceable.write();
        REQUIRE_FALSE(replaced);
        CHECK(replaced.error().code == ErrorCode::FileNotFound);
        CHECK(replaced.error().message.contains("Cannot replace"));
        CHECK(folder.files() == std::vector<std::string>{ "Game.pak" });
    }
}
