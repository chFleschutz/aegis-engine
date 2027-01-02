#include "../assets/animated_gltf.h"
#include "../assets/skinned_gltf.h"

#include <doctest/doctest.h>

import std;
import aegis.asset_library;
import aegis.asset_library.gpu; // loadEngineTemplates
import aegis.assets;
import aegis.assets.importers;
import aegis.assets.store;
import aegis.audio;
import aegis.core;
import aegis.math;
import aegis.paths;
import aegis.reflect;
import aegis.serialize;
import aegis.world;

// AssetLibrary without a device (on openProjectStore, createLibrary): what it does that needs no GPU. Loading the GPU
// asset types, createMaterial and copyMaterial succeed only with a device; aegis-test's verifyAssetLibrary checks those.

namespace
{
using namespace aegis;
using assets::AssetId;
using assets::AssetRef;
using assets::AssetState;

auto componentTypes() -> const reflect::TypeRegistry&;

// A library on the development store of 'sources', as the engine's launcher gives it, that reads its scenes against
// 'types'
auto createLibrary(const AssetLibrary::Sources& sources, core::JobSystem* jobs = nullptr, const AssetLibrary::Desc& desc = {},
    const reflect::TypeRegistry& types = componentTypes()) -> std::expected<AssetLibrary, AssetLibraryError>
{
    return openProjectStore(sources, &assets::importer()).and_then([&](auto store) { return AssetLibrary::create(std::move(store), types, jobs, desc); });
}

constexpr AssetId levelId{ 0x00000000000000a1 };
constexpr AssetId propId{ 0x00000000000000a2 };
constexpr AssetId brokenId{ 0x00000000000000a3 };
constexpr AssetId materialId{ 0x00000000000000a4 };
constexpr AssetId boxId{ 0x00000000000000b0 };
constexpr AssetId boxMeshId{ 0x00000000000000b1 };
constexpr AssetId boxMaterialId{ 0x00000000000000b2 };
constexpr AssetId cubeId{ 0x00000000000000c0 };
constexpr AssetId cubeMeshId{ 0x00000000000000c1 };
constexpr AssetId cubeMaterialId{ 0x00000000000000c2 };
constexpr AssetId skinnedId{ 0x00000000000000d0 };
constexpr AssetId rigId{ 0x00000000000000d1 };
constexpr AssetId bodyMeshId{ 0x00000000000000d2 };
constexpr AssetId animatedId{ 0x00000000000000e0 };
constexpr AssetId walkId{ 0x00000000000000e1 };
constexpr AssetId unnamedClipId{ 0x00000000000000e2 };
constexpr AssetId animatedRigId{ 0x00000000000000e3 };
constexpr AssetId swatchId{ 0x00000000000000f0 };

// A component of a game whose asset references are no engine component's.
struct ClipHolder
{
    AssetRef<assets::AudioClip> clip;
    AssetRef<assets::Texture> texture;
};

// An asset type a game defines.
struct Dialogue
{
    static constexpr std::string_view assetType{ "Dialogue" };

    std::string text;
};

constexpr AssetId helloId{ 0x1111 };
constexpr AssetId byeId{ 0x1112 };

// A component of a game with references of its own asset type, of a member and of a property.
struct DialogueHolder
{
    AssetRef<Dialogue> line;
    AssetRef<Dialogue> reply; // Reached through a property
};

// The loader of the game's dialogue lines: "Hello" and "Bye" by their IDs.
auto dialogueLoader() -> AssetLoader<Dialogue>
{
    return { .load = [](AssetId id) -> Loaded<Dialogue> {
        if (id == helloId)
            return std::make_shared<Dialogue>(Dialogue{ .text = "Hello" });
        if (id == byeId)
            return std::make_shared<Dialogue>(Dialogue{ .text = "Bye" });
        return makeError(AssetLibraryErrorCode::NotFound, "no such line");
    } };
}

// The component types the test scenes use: the engine's, the audio source and ClipHolder.
auto componentTypes() -> const reflect::TypeRegistry&
{
    static const auto types = [] {
        reflect::TypeRegistry registry;
        REQUIRE(world::registerComponents(registry));
        REQUIRE(serialize::registerComponents(registry));
        REQUIRE(audio::registerComponents(registry));
        auto holder = world::registerComponent<ClipHolder>(registry, "ClipHolder");
        REQUIRE(holder);
        holder->field("clip", &ClipHolder::clip).field("texture", &ClipHolder::texture);
        REQUIRE(holder->status());
        auto dialogue = world::registerComponent<DialogueHolder>(registry, "DialogueHolder");
        REQUIRE(dialogue);
        dialogue->field("line", &DialogueHolder::line).property("reply", [](const DialogueHolder& object) { return object.reply; }, [](DialogueHolder& object, AssetRef<Dialogue> value) { object.reply = std::move(value); });
        REQUIRE(dialogue->status());
        return registry;
    }();
    return types;
}

// The text of a scene file 'id' with 'entities' (each from entityText).
auto sceneText(AssetId id, std::initializer_list<std::string> entities) -> std::string
{
    std::string list;
    for (const auto& entity : entities)
        list += std::format("{}    {}\n", list.empty() ? "" : ",", entity);
    return std::format(R"({{
  "type": "Scene",
  "id": "{:016x}",
  "version": 1,
  "types": {{ "AudioSource": 1, "ClipHolder": 1, "DialogueHolder": 1, "MeshRenderer": 1, "SceneInstance": 1, "Sky": 1, "Transform": 1 }},
  "entities": [
{}  ]
}}
)",
        id.value, list);
}

auto entityText(std::uint64_t id, std::string_view name, std::string_view rest = {}) -> std::string
{
    return std::format(R"({{ "id": "{:016x}", "name": "{}"{} }})", id, name, rest);
}

auto componentsText(std::string_view components) -> std::string
{
    return std::format(R"(, "components": {{ {} }})", components);
}

auto materialText(AssetId id) -> std::string
{
    return std::format(R"({{ "type": "Material", "id": "{:016x}", "version": 1, "template": "{:016x}", "parameters": {{}} }})", id.value,
        assets::engine::pbrTemplate.value);
}

auto readBytes(const std::filesystem::path& path) -> std::string
{
    std::ifstream file{ path, std::ios::binary };
    REQUIRE(file);
    return std::string{ std::istreambuf_iterator<char>{ file }, {} };
}

// The mono WAV of the audio tests.
auto toneWav() -> std::string
{
    return readBytes(std::filesystem::path{ AEGIS_TEST_AUDIO_DIR } / "tone_mono.wav");
}

// A scratch project (its assets in content/) that removes itself, with the engine content beside it. What the library
// logs while the project lives is kept, not printed.
class TempProject
{
public:
    TempProject()
    {
        static std::atomic<int> counter{ 0 };
        m_root = std::filesystem::temp_directory_path() / std::format("aegis-library-test-{}-{}", AssetId::generate().toString(), counter++);
        std::filesystem::create_directories(content());
        log::setSink([this](const log::Message& message) { m_messages.emplace_back(message.text); });
    }
    ~TempProject()
    {
        log::setSink({});
        std::error_code error;
        std::filesystem::remove_all(m_root, error);
    }
    TempProject(const TempProject&) = delete;
    auto operator=(const TempProject&) -> TempProject& = delete;

    [[nodiscard]] auto root() const -> const std::filesystem::path& { return m_root; }
    [[nodiscard]] auto content() const -> std::filesystem::path { return paths::projectContent(m_root); }
    [[nodiscard]] auto messages() const -> const std::vector<std::string>& { return m_messages; }

    // Writes 'text' to 'relative' in content/, with a newer modification time than any earlier write, so a rescan
    // sees the change even when the size stays.
    void write(const std::string& relative, std::string_view text) const
    {
        const auto file = content() / relative;
        std::filesystem::create_directories(file.parent_path());
        std::ofstream{ file, std::ios::binary } << text;
        static auto stamp = std::filesystem::file_time_type::clock::now();
        stamp += std::chrono::seconds{ 2 };
        std::filesystem::last_write_time(file, stamp);
    }

    // A model file 'relative' whose sidecar records the IDs of its box mesh and its material.
    void writeBox(const std::string& relative) const
    {
        write(relative, "o box\nv 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n");
        assets::Sidecar sidecar;
        sidecar.id = boxId;
        sidecar.importer = "model";
        sidecar.subAssets.emplace("StaticMesh/box/0", boxMeshId);
        sidecar.subAssets.emplace("Material/box", boxMaterialId);
        write(relative + ".meta", assets::writeSidecar(sidecar));
    }

    // models/cube.obj, the engine content's unit cube (12 triangles), whose sidecar records the IDs of its mesh and of
    // its default material.
    void writeCube() const
    {
        write("models/cube.obj", readBytes(paths::content() / "cube.obj"));
        assets::Sidecar sidecar;
        sidecar.id = cubeId;
        sidecar.importer = "model";
        sidecar.subAssets.emplace("StaticMesh/cube/0", cubeMeshId);
        sidecar.subAssets.emplace(std::string{ assets::SubAssetKeys::defaultMaterial }, cubeMaterialId);
        write("models/cube.obj.meta", assets::writeSidecar(sidecar));
    }

    // models/skinned.gltf (tests/assets/skinned_gltf.h), whose sidecar records the IDs of its skeleton and its mesh,
    // and gives the skeleton 'sockets'.
    void writeSkinned(std::string_view gltf = skinnedGltf, const std::vector<assets::Socket>& sockets = {}) const
    {
        write("models/skinned.gltf", gltf);
        writeSkinnedSidecar(sockets);
    }

    void writeSkinnedSidecar(const std::vector<assets::Socket>& sockets) const
    {
        assets::Sidecar sidecar;
        sidecar.id = skinnedId;
        sidecar.importer = "model";
        sidecar.subAssets.emplace("Skeleton/rig", rigId);
        sidecar.subAssets.emplace("StaticMesh/body/0", bodyMeshId);
        if (!sockets.empty())
            sidecar.partSockets.emplace("Skeleton/rig", sockets);
        write("models/skinned.gltf.meta", assets::writeSidecar(sidecar));
    }

    // models/animated.gltf (tests/assets/animated_gltf.h), whose sidecar records the IDs of its clips and its skeleton,
    // and gives the clip "walk" 'markers'.
    void writeAnimated(std::string_view gltf = animatedGltf, const std::vector<assets::ClipMarker>& markers = {}) const
    {
        write("models/animated.gltf", gltf);
        writeAnimatedSidecar(markers);
    }

    void writeAnimatedSidecar(const std::vector<assets::ClipMarker>& markers) const
    {
        assets::Sidecar sidecar;
        sidecar.id = animatedId;
        sidecar.importer = "model";
        sidecar.subAssets.emplace("AnimationClip/walk", walkId);
        sidecar.subAssets.emplace("AnimationClip/#1", unnamedClipId);
        sidecar.subAssets.emplace("Skeleton/rig", animatedRigId);
        if (!markers.empty())
            sidecar.partMarkers.emplace("AnimationClip/walk", markers);
        write("models/animated.gltf.meta", assets::writeSidecar(sidecar));
    }

    // textures/swatch.png, which nothing decodes here, whose sidecar says whether it is sRGB
    void writeTexture(std::optional<bool> srgb) const
    {
        write("textures/swatch.png", "no pixels");
        assets::Sidecar sidecar;
        sidecar.id = swatchId;
        sidecar.importer = "texture";
        sidecar.settings.srgb = srgb;
        write("textures/swatch.png.meta", assets::writeSidecar(sidecar));
    }

    [[nodiscard]] auto sources() const -> AssetLibrary::Sources
    {
        return { .project = m_root, .engineContent = paths::content(), .indexFile = {}, .importCache = {} };
    }

    // A library of the project that reads its scenes against 'types'; with 'jobs', requests load in the background
    [[nodiscard]] auto library(core::JobSystem* jobs = nullptr, const AssetLibrary::Desc& desc = {}, const reflect::TypeRegistry& types = componentTypes()) const
        -> AssetLibrary
    {
        auto library = createLibrary(sources(), jobs, desc, types);
        REQUIRE_MESSAGE(library, (library ? std::string{} : describe(library.error())));
        return std::move(*library);
    }

private:
    std::filesystem::path m_root;
    std::vector<std::string> m_messages;
};

// A project with a level (a parent with a child, and an instance of the prop), the prop, a scene file whose entity
// has no ID, a material file, a sound and a model.
auto writeLevel(const TempProject& project) -> void
{
    project.write("scenes/level.scene", sceneText(levelId, {
                                                               entityText(1, "Parent", R"(, "children": ["0000000000000002"])"),
                                                               entityText(2, "Child"),
                                                               entityText(3, "Holder", componentsText(std::format(R"("SceneInstance": {{ "scene": "{:016x}" }})", propId.value))),
                                                           }));
    project.write("scenes/prop.scene", sceneText(propId, { entityText(1, "Lamp", R"(, "children": ["0000000000000002"])"), entityText(2, "Bulb") }));
    project.write("scenes/broken.scene", std::format(R"({{ "type": "Scene", "id": "{:016x}", "version": 1, "entities": [ {{ "name": "No ID" }} ] }})", brokenId.value));
    project.write("materials/red.material", materialText(materialId));
    project.write("sounds/tone.wav", toneWav());
    project.writeBox("models/box.obj");
}

auto stableId(world::Registry& registry, world::Entity entity) -> std::uint64_t
{
    return registry.get<StableId>(entity).value;
}

auto contains(const std::vector<std::string>& messages, std::string_view part) -> bool
{
    return std::ranges::any_of(messages, [part](const std::string& message) { return message.contains(part); });
}

// 'text' with 'from', which must be in it, replaced by 'to'.
auto replaced(std::string text, std::string_view from, std::string_view to) -> std::string
{
    const auto at = text.find(from);
    REQUIRE(at != std::string::npos);
    return text.replace(at, from.size(), to);
}

// Whether 'mesh' has whole triangles whose indices are all below its positions' count.
auto validTriangles(const assets::CollisionMesh& mesh) -> bool
{
    return mesh.indices.size() % 3 == 0 && std::ranges::all_of(mesh.indices, [&mesh](std::uint32_t index) { return index < mesh.positions.size(); });
}

// A component of a game with a collision mesh.
struct MeshCollider
{
    AssetRef<assets::CollisionMesh> mesh;
};

// Runs the library's update until 'ref' leaves Pending, for half a minute at most: whether it did.
template<class T>
auto updateUntilPublished(AssetLibrary& library, const AssetRef<T>& ref) -> bool
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{ 30 };
    while (ref.state() == AssetState::Pending && std::chrono::steady_clock::now() < deadline)
    {
        library.update();
        std::this_thread::sleep_for(std::chrono::milliseconds{ 1 });
    }
    return ref.state() != AssetState::Pending;
}

// An asset store of files in memory, which a shipped game's store stands in for: native files and audio files, read as
// they are. It imports nothing.
class MemoryStore final : public assets::AssetStore
{
public:
    auto add(assets::AssetEntry entry, std::string bytes) -> void
    {
        m_files.insert_or_assign(entry.id, std::move(bytes));
        m_entries.push_back(std::move(entry));
        std::ranges::sort(m_entries, {}, &assets::AssetEntry::id);
    }

    [[nodiscard]] auto find(AssetId id) const -> const assets::AssetEntry* override
    {
        const auto found = std::ranges::find(m_entries, id, &assets::AssetEntry::id);
        return found != m_entries.end() ? &*found : nullptr;
    }
    [[nodiscard]] auto find(std::size_t root, std::string_view path, std::string_view key) const -> std::optional<AssetId> override
    {
        const auto found = std::ranges::find_if(m_entries, [&](const assets::AssetEntry& entry) { return entry.root == root && entry.path == path && entry.key == key; });
        return found != m_entries.end() ? std::optional{ found->id } : std::nullopt;
    }
    [[nodiscard]] auto entries() const -> std::span<const assets::AssetEntry> override { return m_entries; }

    [[nodiscard]] auto loadModel(const assets::AssetEntry& entry, core::JobSystem*) const -> std::expected<assets::ModelLoad, assets::Error> override
    {
        return assets::makeError(assets::ErrorCode::UnsupportedFormat, std::format("'{}': the memory store imports nothing", entry.path));
    }
    [[nodiscard]] auto modelImages(const assets::AssetEntry& entry) const -> std::expected<std::vector<std::string>, assets::Error> override
    {
        return assets::makeError(assets::ErrorCode::UnsupportedFormat, std::format("'{}': the memory store imports nothing", entry.path));
    }
    [[nodiscard]] auto loadTexture(const assets::AssetEntry& entry, const assets::TextureImport&) const -> std::expected<assets::TextureLoad, assets::Error> override
    {
        return assets::makeError(assets::ErrorCode::UnsupportedFormat, std::format("'{}': the memory store imports nothing", entry.path));
    }
    [[nodiscard]] auto loadEmbeddedTexture(std::span<const std::byte>, const assets::TextureImport& import, const assets::ImageData*) const
        -> std::expected<assets::TextureLoad, assets::Error> override
    {
        return assets::makeError(assets::ErrorCode::UnsupportedFormat, std::format("'{}': the memory store imports nothing", import.name));
    }
    [[nodiscard]] auto loadAudio(const assets::AssetEntry& entry) const -> std::expected<assets::AudioLoad, assets::Error> override
    {
        auto bytes = read(entry);
        if (!bytes)
            return std::unexpected{ std::move(bytes.error()) };
        const auto span = std::as_bytes(std::span{ *bytes });
        return assets::AudioLoad{ .bytes = { span.begin(), span.end() }, .cached = true };
    }
    [[nodiscard]] auto read(const assets::AssetEntry& entry) const -> std::expected<std::string, assets::Error> override
    {
        const auto found = m_files.find(entry.id);
        if (found == m_files.end())
            return assets::makeError(assets::ErrorCode::FileNotFound, std::format("'{}' is not in the memory store", entry.path));
        return found->second;
    }
    [[nodiscard]] auto sidecar(const assets::AssetEntry&) const -> std::optional<std::string> override { return std::nullopt; }

private:
    std::vector<assets::AssetEntry> m_entries; // Sorted by ID
    std::map<AssetId, std::string> m_files;
};

constexpr AssetId toneId{ 0x00000000000000a7 };

// A memory store with the prop scene and the tone, at the paths a project has them.
auto memoryStore() -> std::unique_ptr<MemoryStore>
{
    auto store = std::make_unique<MemoryStore>();
    store->add({ .id = propId, .path = "scenes/prop.scene", .type = "Scene" },
        sceneText(propId, { entityText(1, "Lamp", R"(, "children": ["0000000000000002"])"), entityText(2, "Bulb") }));
    store->add({ .id = toneId, .path = "sounds/tone.wav", .type = std::string{ assets::typeOfImporter("audio") } }, toneWav());
    return store;
}
}

TEST_SUITE("AssetLibrary::create")
{
    TEST_CASE("a library without a device scans the project and the engine content")
    {
        TempProject project;
        writeLevel(project);
        const auto library = project.library();

        const auto* level = library.store().find(levelId);
        REQUIRE(level);
        CHECK(level->root == 0);
        CHECK(level->path == "scenes/level.scene");
        const auto* checker = library.store().find(assets::engine::checker);
        REQUIRE(checker);
        CHECK(checker->root == 1);
        // New foreign sources get a sidecar
        CHECK(std::filesystem::exists(project.content() / "sounds/tone.wav.meta"));
        CHECK_FALSE(library.templates().pbr);
    }

    TEST_CASE("a library on another store finds and loads its assets through it, with no development store")
    {
        auto library = AssetLibrary::create(memoryStore(), componentTypes());
        REQUIRE(library);
        CHECK_FALSE(library->projectStore());
        CHECK(library->find("sounds/tone.wav") == toneId);
        CHECK(library->store().find(propId)->path == "scenes/prop.scene");

        world::World world;
        const auto holder = library->instantiateScene(world, propId, world::Entity{});
        REQUIRE(holder);
        CHECK(world.registry().get<Name>(*holder).name == "prop");
        CHECK(world.registry().find(StableId{ serialize::deriveEntityId(stableId(world.registry(), *holder), 2) }));
        CHECK(library->loadAudioClip(toneId).state() == AssetState::Ready);
        const auto bytes = library->read(propId);
        REQUIRE(bytes);
        CHECK(bytes->contains("Lamp"));
        CHECK(library->read(AssetId{ 0x1234 }).error().code == AssetLibraryErrorCode::NotFound);
    }

    TEST_CASE("a library on another store neither rescans, adds files nor reloads")
    {
        auto library = AssetLibrary::create(memoryStore(), componentTypes());
        REQUIRE(library);
        const auto rescanned = library->rescan();
        REQUIRE_FALSE(rescanned);
        CHECK(rescanned.error().code == AssetLibraryErrorCode::Unsupported);
        const auto added = library->addFile("scenes/new.scene");
        REQUIRE_FALSE(added);
        CHECK(added.error().code == AssetLibraryErrorCode::Unsupported);
        library->beginRescan();
        CHECK_FALSE(library->rescanPending());
        CHECK_FALSE(library->finishRescan());

        REQUIRE(library->loadAudioClip(toneId).state() == AssetState::Ready);
        const auto reloaded = library->reload({ .changed = { { .root = 0, .path = "sounds/tone.wav" } } });
        CHECK(reloaded.reloaded.empty());
    }

    TEST_CASE("a project without a content folder fails with ReadFailed")
    {
        TempProject project;
        auto sources = project.sources();
        sources.project = project.root() / "missing";
        const auto library = createLibrary(sources);
        REQUIRE_FALSE(library);
        CHECK(library.error().code == AssetLibraryErrorCode::ReadFailed);
        CHECK(library.error().assets);
    }
}

TEST_SUITE("AssetLibrary::find")
{
    TEST_CASE("gives the ID of a project file and of a part by its key")
    {
        TempProject project;
        writeLevel(project);
        const auto library = project.library();
        CHECK(library.find("scenes/level.scene") == levelId);
        CHECK(library.find("models/box.obj") == boxId);
        CHECK(library.find("models/box.obj", "StaticMesh/box/0") == boxMeshId);
        CHECK(library.find("models/box.obj", "Material/box") == boxMaterialId);
    }

    TEST_CASE("gives nothing for an unknown path or key, or for a file of the engine content")
    {
        TempProject project;
        writeLevel(project);
        const auto library = project.library();
        CHECK_FALSE(library.find("scenes/missing.scene"));
        CHECK_FALSE(library.find("models/box.obj", "StaticMesh/missing/0"));
        CHECK_FALSE(library.find("checker.png")); // Paths name the project's files only
    }
}

TEST_SUITE("AssetLibrary::id")
{
    TEST_CASE("gives the ID of a known path")
    {
        TempProject project;
        writeLevel(project);
        const auto library = project.library();
        const auto id = library.id("models/box.obj", "Material/box");
        REQUIRE(id);
        CHECK(*id == boxMaterialId);
    }

    TEST_CASE("an unknown path is NotFound naming the path and the key")
    {
        TempProject project;
        writeLevel(project);
        const auto library = project.library();
        const auto file = library.id("scenes/missing.scene");
        REQUIRE_FALSE(file);
        CHECK(file.error().code == AssetLibraryErrorCode::NotFound);
        CHECK(file.error().message.contains("scenes/missing.scene"));

        const auto part = library.id("models/box.obj", "StaticMesh/missing/0");
        REQUIRE_FALSE(part);
        CHECK(part.error().code == AssetLibraryErrorCode::NotFound);
        CHECK(part.error().message.contains("'models/box.obj' / StaticMesh/missing/0"));
    }
}

TEST_SUITE("AssetLibrary::load")
{
    TEST_CASE("an audio clip loads once by ID and is shared")
    {
        TempProject project;
        writeLevel(project);
        auto library = project.library();
        const auto tone = library.find("sounds/tone.wav");
        REQUIRE(tone);

        const auto first = library.loadAudioClip(*tone);
        REQUIRE(first.state() == AssetState::Ready);
        CHECK(first->channels == 1);
        CHECK(first->frames == 4410);
        const auto second = library.load<assets::AudioClip>(*tone);
        CHECK(second.slot() == first.slot());
    }

    TEST_CASE("an audio entry whose settings say streamed loads as its file's bytes")
    {
        auto store = std::make_unique<MemoryStore>();
        const std::string audioType{ assets::typeOfImporter("audio") };
        constexpr AssetId musicId{ 0x7001 };
        constexpr AssetId junkId{ 0x7002 };
        store->add({ .id = musicId, .path = "sounds/music.wav", .type = audioType, .settings = { .streamed = true } }, toneWav());
        store->add({ .id = toneId, .path = "sounds/tone.wav", .type = audioType }, toneWav());
        store->add({ .id = junkId, .path = "sounds/junk.wav", .type = audioType, .settings = { .streamed = true } }, "not audio");
        auto library = AssetLibrary::create(std::move(store), componentTypes());
        REQUIRE(library);

        const auto music = library->loadAudioClip(musicId);
        REQUIRE(music.state() == AssetState::Ready);
        CHECK(music->encoded.size() == toneWav().size());
        CHECK(music->samples.empty());
        CHECK(music->frames == 4410);

        const auto tone = library->loadAudioClip(toneId);
        REQUIRE(tone.state() == AssetState::Ready);
        CHECK(tone->encoded.empty());
        CHECK(tone->samples.size() == 4410);

        const auto junk = library->loadAudioClip(junkId);
        CHECK(junk.state() == AssetState::Failed);
        CHECK(junk.slot()->message.contains("junk.wav"));
    }

    TEST_CASE("an unknown ID, another type's ID and a file that does not decode fail with no clip")
    {
        TempProject project;
        writeLevel(project);
        project.write("sounds/junk.wav", "not audio");
        auto library = project.library();
        const auto junk = library.find("sounds/junk.wav");
        REQUIRE(junk);

        const auto unknown = library.loadAudioClip(AssetId{ 0x0123456789abcdefULL });
        CHECK(unknown.state() == AssetState::Failed);
        CHECK_FALSE(unknown);
        CHECK(unknown.slot()->message == "NotFound: no asset has this ID");

        const auto scene = library.loadAudioClip(levelId);
        CHECK(scene.state() == AssetState::Failed);
        CHECK(scene.slot()->message.contains("'scenes/level.scene' is not an audio file"));

        const auto undecodable = library.loadAudioClip(*junk);
        CHECK(undecodable.state() == AssetState::Failed);
        CHECK_FALSE(undecodable);
        CHECK(undecodable.slot()->message.contains("junk.wav"));
        // A failure is logged once, when the slot keeps it
        CHECK(library.loadAudioClip(*junk).slot() == undecodable.slot());
        CHECK(std::ranges::count_if(project.messages(), [](const std::string& message) { return message.contains("junk.wav"); }) == 1);
    }

    TEST_CASE("the GPU asset types fail without the GPU assets, with no fallback")
    {
        TempProject project;
        writeLevel(project);
        auto library = project.library();
        const auto texture = library.loadTexture(assets::engine::checker);
        const auto mesh = library.loadMesh(boxMeshId);
        const auto material = library.loadMaterial(materialId);
        const auto environment = library.loadEnvironment(AssetId{ 0x0123456789abcdefULL });
        const auto model = library.loadModel(assets::engine::cube);
        CHECK(texture.state() == AssetState::Failed);
        CHECK(mesh.state() == AssetState::Failed);
        CHECK(material.state() == AssetState::Failed);
        CHECK(environment.state() == AssetState::Failed);
        CHECK(model.state() == AssetState::Failed);
        CHECK_FALSE(texture);
        CHECK_FALSE(mesh);
        CHECK_FALSE(material);
        CHECK_FALSE(environment);
        CHECK_FALSE(model);
        CHECK(texture.slot()->message.contains("no asset loader"));
    }
}

TEST_SUITE("AssetLibrary::load")
{
    TEST_CASE("a mesh part's collision mesh loads by the part's ID without a device")
    {
        TempProject project;
        project.writeCube();
        auto library = project.library();

        const auto mesh = library.load<assets::CollisionMesh>(cubeMeshId);
        REQUIRE_MESSAGE(mesh.state() == AssetState::Ready, mesh.slot()->message);
        CHECK(mesh->indices.size() == 36);
        CHECK_FALSE(mesh->positions.empty());
        CHECK(validTriangles(*mesh));
        CHECK(std::ranges::all_of(mesh->positions, [](const math::Float3& position) {
            return std::abs(position.x) == 0.5f && std::abs(position.y) == 0.5f && std::abs(position.z) == 0.5f;
        }));
        // The part's GPU mesh still needs a device
        CHECK(library.loadMesh(cubeMeshId).state() == AssetState::Failed);
    }

    TEST_CASE("a collision mesh is read from the import cache's entry")
    {
        TempProject project;
        project.writeCube();
        auto sources = project.sources();
        sources.importCache = project.root() / "imported";
        {
            auto first = createLibrary(sources);
            REQUIRE(first);
            REQUIRE(first->load<assets::CollisionMesh>(cubeMeshId).state() == AssetState::Ready);
        }
        auto library = createLibrary(sources);
        REQUIRE(library);
        const auto cached = library->store().loadModel(*library->store().find(cubeId), nullptr);
        REQUIRE(cached);
        CHECK(cached->cached);
        const auto mesh = library->load<assets::CollisionMesh>(cubeMeshId);
        REQUIRE(mesh.state() == AssetState::Ready);
        CHECK(mesh->indices.size() == 36);
        CHECK(validTriangles(*mesh));
    }

    TEST_CASE("a collision mesh fails for a material part, a file and an unknown ID, naming what the ID is")
    {
        TempProject project;
        project.writeCube();
        auto library = project.library();

        const auto material = library.load<assets::CollisionMesh>(cubeMaterialId);
        CHECK(material.state() == AssetState::Failed);
        CHECK_FALSE(material);
        CHECK(material.slot()->message.contains("'models/cube.obj' / Material/#default is a Material part, not a mesh part"));

        const auto file = library.load<assets::CollisionMesh>(cubeId);
        CHECK(file.state() == AssetState::Failed);
        CHECK(file.slot()->message.contains("'models/cube.obj' is a file, not a mesh part"));

        const auto unknown = library.load<assets::CollisionMesh>(AssetId{ 0x0123456789abcdefULL });
        CHECK(unknown.state() == AssetState::Failed);
        CHECK(unknown.slot()->message == "NotFound: no asset has this ID");
    }

    TEST_CASE("a skin's skeleton loads by its part's ID without a device")
    {
        TempProject project;
        project.writeSkinned();
        auto library = project.library();

        const auto skeleton = library.load<assets::Skeleton>(rigId);
        REQUIRE_MESSAGE(skeleton.state() == AssetState::Ready, skeleton.slot()->message);
        CHECK(skeleton->name == "rig");
        REQUIRE(skeleton->joints.size() == 3);
        CHECK(skeleton->joints[0].name == "root");
        CHECK(skeleton->joints[2].parent == 1u);
        CHECK(skeleton->joints[1].radius == doctest::Approx(std::sqrt(2.0f)));
        CHECK(library.load<assets::Skeleton>(rigId).get() == skeleton.get());
        CHECK(library.store().find(rigId)->type == assets::Skeleton::assetType);
    }

    TEST_CASE("a loaded skeleton carries its sidecar's sockets")
    {
        TempProject project;
        const std::vector<assets::Socket> sockets{ { .name = "Grip", .joint = "root", .translation = { 0.0f, 1.0f, 0.0f } }, { .name = "Hat", .joint = "root" } };
        project.writeSkinned(skinnedGltf, sockets);
        auto library = project.library();

        const auto skeleton = library.load<assets::Skeleton>(rigId);
        REQUIRE_MESSAGE(skeleton.state() == AssetState::Ready, skeleton.slot()->message);
        CHECK(skeleton->sockets == sockets);
    }

    TEST_CASE("a skeleton's sockets are set in place, and the sidecar on disk is left as it is")
    {
        TempProject project;
        project.writeSkinned(skinnedGltf, { { .name = "Hat", .joint = "root" } });
        const auto sidecarFile = project.content() / "models/skinned.gltf.meta";
        const auto before = readBytes(sidecarFile);
        auto library = project.library();
        const auto skeleton = library.load<assets::Skeleton>(rigId);
        REQUIRE_MESSAGE(skeleton.state() == AssetState::Ready, skeleton.slot()->message);

        const std::vector<assets::Socket> sockets{ { .name = "Grip", .joint = "bone", .translation = { 0.0f, 2.0f, 0.0f } } };
        REQUIRE(library.setSkeletonSockets(rigId, sockets));
        CHECK(skeleton->sockets == sockets);
        CHECK(library.load<assets::Skeleton>(rigId).get() == skeleton.get()); // The same object: no Pose rebuilds
        CHECK(readBytes(sidecarFile) == before);
    }

    TEST_CASE("setting a skeleton's sockets fails for another part, an empty name and a repeated one, changing nothing")
    {
        TempProject project;
        project.writeSkinned(skinnedGltf, { { .name = "Hat", .joint = "root" } });
        auto library = project.library();

        const auto mesh = library.setSkeletonSockets(bodyMeshId, {});
        REQUIRE_FALSE(mesh);
        CHECK(mesh.error().code == AssetLibraryErrorCode::WrongType);
        const auto unknown = library.setSkeletonSockets(AssetId{ 0x0123456789abcdefULL }, {});
        REQUIRE_FALSE(unknown);
        CHECK(unknown.error().code == AssetLibraryErrorCode::NotFound);

        const auto unnamed = library.setSkeletonSockets(rigId, { { .name = "", .joint = "root" } });
        REQUIRE_FALSE(unnamed);
        CHECK(unnamed.error().code == AssetLibraryErrorCode::InvalidValue);
        const auto repeated = library.setSkeletonSockets(rigId, { { .name = "Grip", .joint = "root" }, { .name = "Grip", .joint = "bone" } });
        REQUIRE_FALSE(repeated);
        CHECK(repeated.error().message.contains("two sockets are called 'Grip'"));
        CHECK(library.load<assets::Skeleton>(rigId)->sockets.front().name == "Hat");
    }

    TEST_CASE("a model's sidecar comes with why it must not be written: nothing in the written form, a reason for a hand edit")
    {
        TempProject project;
        project.writeSkinned(skinnedGltf, { { .name = "Hat", .joint = "root" } });
        auto library = project.library();

        const auto written = library.fileSidecar(skinnedId);
        REQUIRE(written);
        CHECK(written->keepReason.empty());
        CHECK(written->sidecar.partSockets.at("Skeleton/rig").front().name == "Hat");

        const auto part = library.fileSidecar(rigId);
        REQUIRE_FALSE(part);
        CHECK(part.error().code == AssetLibraryErrorCode::WrongType);
        const auto unknown = library.fileSidecar(AssetId{ 0x0123456789abcdefULL });
        REQUIRE_FALSE(unknown);
        CHECK(unknown.error().code == AssetLibraryErrorCode::NotFound);

        // The library keeps a comment, so the sidecar must not be written over
        project.write("models/skinned.gltf.meta", "// Tidied by hand\n" + readBytes(project.content() / "models/skinned.gltf.meta"));
        const auto edited = library.fileSidecar(skinnedId);
        REQUIRE(edited);
        CHECK(edited->keepReason.contains("differs from the written form"));
    }

    TEST_CASE("a texture file's sidecar comes like a model's, a native file has none, and engine content must not be written")
    {
        TempProject project;
        project.writeTexture(true);
        project.write("materials/red.material", materialText(materialId));
        auto library = project.library();

        const auto texture = library.fileSidecar(swatchId);
        REQUIRE(texture);
        CHECK(texture->keepReason.empty());
        CHECK(texture->sidecar.importer == "texture");
        CHECK(texture->sidecar.settings.srgb == true);

        const auto native = library.fileSidecar(materialId);
        REQUIRE_FALSE(native);
        CHECK(native.error().code == AssetLibraryErrorCode::WrongType);

        const auto engine = library.fileSidecar(assets::engine::cube);
        REQUIRE(engine);
        CHECK(engine->keepReason == "its folder is read-only");

        // One that does not parse is never replaced by a fresh one
        project.write("textures/swatch.png.meta", "{");
        const auto broken = library.fileSidecar(swatchId);
        REQUIRE(broken);
        CHECK(broken->keepReason.contains("does not parse"));
        CHECK(broken->sidecar.importer == "texture");

        // Nor is one that cannot be read, which would lose a model's part IDs
        const auto file = project.content() / "textures/swatch.png.meta";
        std::filesystem::remove(file);
        const auto missing = library.fileSidecar(swatchId);
        REQUIRE(missing);
        CHECK(missing->keepReason.contains("cannot be read"));
        CHECK_FALSE(library.saveSidecar(swatchId, *missing));
        CHECK_FALSE(std::filesystem::exists(file));
    }

    TEST_CASE("a skeleton is read from the import cache's entry")
    {
        TempProject project;
        project.writeSkinned();
        auto sources = project.sources();
        sources.importCache = project.root() / "imported";
        {
            auto first = createLibrary(sources);
            REQUIRE(first);
            REQUIRE(first->load<assets::Skeleton>(rigId).state() == AssetState::Ready);
        }
        auto library = createLibrary(sources);
        REQUIRE(library);
        const auto cached = library->store().loadModel(*library->store().find(skinnedId), nullptr);
        REQUIRE(cached);
        CHECK(cached->cached);
        const auto skeleton = library->load<assets::Skeleton>(rigId);
        REQUIRE(skeleton.state() == AssetState::Ready);
        CHECK(skeleton->joints.size() == 3);
    }

    TEST_CASE("a skeleton fails for a mesh part, a file and a key the model has no skin for, naming what the ID is")
    {
        TempProject project;
        project.writeSkinned(replaced(skinnedGltf, R"("name": "rig")", R"("name": "other")"));
        auto library = project.library();

        const auto mesh = library.load<assets::Skeleton>(bodyMeshId);
        CHECK(mesh.state() == AssetState::Failed);
        CHECK(mesh.slot()->message.contains("'models/skinned.gltf' / StaticMesh/body/0 is a StaticMesh part, not a skeleton"));

        const auto file = library.load<assets::Skeleton>(skinnedId);
        CHECK(file.state() == AssetState::Failed);
        CHECK(file.slot()->message.contains("'models/skinned.gltf' is a file, not a skeleton"));

        // The skin is now called "other", so the sidecar's Skeleton/rig names no part
        const auto renamed = library.load<assets::Skeleton>(rigId);
        CHECK(renamed.state() == AssetState::Failed);
        CHECK(renamed.slot()->message.contains("'models/skinned.gltf' has no skeleton 'Skeleton/rig'"));
    }

    TEST_CASE("a model's animation clips load by their parts' IDs without a device")
    {
        TempProject project;
        project.writeAnimated();
        auto library = project.library();

        const auto walk = library.load<assets::AnimationClip>(walkId);
        REQUIRE_MESSAGE(walk.state() == AssetState::Ready, walk.slot()->message);
        CHECK(walk->name == "walk");
        CHECK(walk->duration == 2.0f);
        REQUIRE(walk->channels.size() == 3);
        CHECK(walk->channels[0].target == "tip");
        CHECK(library.load<assets::AnimationClip>(walkId).get() == walk.get());
        CHECK(library.store().find(walkId)->type == assets::AnimationClip::assetType);

        const auto unnamed = library.load<assets::AnimationClip>(unnamedClipId);
        REQUIRE_MESSAGE(unnamed.state() == AssetState::Ready, unnamed.slot()->message);
        CHECK(unnamed->name.empty());
        CHECK(unnamed->channels.size() == 1);

        const auto skeleton = library.load<assets::Skeleton>(animatedRigId);
        REQUIRE(skeleton.state() == AssetState::Ready);
        CHECK(skeleton->joints.size() == 3);
    }

    TEST_CASE("a model file's bad names are warned of once, however many of its parts load")
    {
        TempProject project;
        project.writeAnimated(); // Its second clip has no name
        auto library = project.library();
        REQUIRE(library.load<assets::AnimationClip>(walkId).state() == AssetState::Ready);
        REQUIRE(library.load<assets::AnimationClip>(unnamedClipId).state() == AssetState::Ready);
        REQUIRE(library.load<assets::Skeleton>(animatedRigId).state() == AssetState::Ready);
        CHECK(std::ranges::count_if(project.messages(), [](const std::string& message) { return message.contains("without a name"); }) == 1);
        CHECK(std::ranges::any_of(project.messages(), [](const std::string& message) {
            return message.starts_with("'models/animated.gltf' has parts without a name (1 animation clip); ");
        }));
    }

    TEST_CASE("a loaded animation clip has its sidecar's markers sorted by time, without the one past its end")
    {
        TempProject project;
        // The clip lasts 2 s: a marker at its end is kept. Of two at one time, the sidecar's first stays first.
        project.writeAnimated(animatedGltf, { { .name = "End", .time = 2.0f }, { .name = "Late", .time = 2.5f }, { .name = "Step", .time = 1.0f }, { .name = "Breath", .time = 1.0f }, { .name = "Step", .time = 0.0f } });
        auto library = project.library();

        const auto walk = library.load<assets::AnimationClip>(walkId);
        REQUIRE_MESSAGE(walk.state() == AssetState::Ready, walk.slot()->message);
        CHECK(walk->markers == std::vector<assets::ClipMarker>{ { .name = "Step", .time = 0.0f }, { .name = "Step", .time = 1.0f }, { .name = "Breath", .time = 1.0f }, { .name = "End", .time = 2.0f } });
        CHECK(contains(project.messages(), "'models/animated.gltf' / AnimationClip/walk: the marker 'Late' at 2.5 s is past the clip's end at 2 s"));

        // It stays in the sidecar, for a longer export
        const auto sidecar = library.fileSidecar(animatedId);
        REQUIRE(sidecar);
        CHECK(sidecar->sidecar.partMarkers.at("AnimationClip/walk").size() == 5);

        const auto unnamed = library.load<assets::AnimationClip>(unnamedClipId);
        REQUIRE(unnamed.state() == AssetState::Ready);
        CHECK(unnamed->markers.empty());
    }

    TEST_CASE("an animation clip is read from the import cache's entry")
    {
        TempProject project;
        project.writeAnimated();
        auto sources = project.sources();
        sources.importCache = project.root() / "imported";
        {
            auto first = createLibrary(sources);
            REQUIRE(first);
            REQUIRE(first->load<assets::AnimationClip>(walkId).state() == AssetState::Ready);
        }
        auto library = createLibrary(sources);
        REQUIRE(library);
        const auto cached = library->store().loadModel(*library->store().find(animatedId), nullptr);
        REQUIRE(cached);
        CHECK(cached->cached);
        const auto walk = library->load<assets::AnimationClip>(walkId);
        REQUIRE(walk.state() == AssetState::Ready);
        CHECK(walk->channels.size() == 3);
    }

    TEST_CASE("an animation clip fails for a skeleton part and a key the model has no animation for")
    {
        TempProject project;
        project.writeAnimated(replaced(animatedGltf, R"("name": "walk")", R"("name": "run")"));
        auto library = project.library();

        const auto skeleton = library.load<assets::AnimationClip>(animatedRigId);
        CHECK(skeleton.state() == AssetState::Failed);
        CHECK(skeleton.slot()->message.contains("'models/animated.gltf' / Skeleton/rig is a Skeleton part, not an animation clip"));

        // The animation is now called "run", so the sidecar's AnimationClip/walk names no part
        const auto renamed = library.load<assets::AnimationClip>(walkId);
        CHECK(renamed.state() == AssetState::Failed);
        CHECK(renamed.slot()->message.contains("'models/animated.gltf' has no animation clip 'AnimationClip/walk'"));
    }

    TEST_CASE("a collision mesh field picks from the mesh parts and loads as a component joins its entity")
    {
        reflect::TypeRegistry types;
        REQUIRE(world::registerComponents(types));
        auto collider = world::registerComponent<MeshCollider>(types, "MeshCollider");
        REQUIRE(collider);
        collider->field("mesh", &MeshCollider::mesh);
        REQUIRE(collider->status());
        const auto* type = types.find<MeshCollider>();
        const auto* field = type->findField("mesh");
        CHECK(field->assetType == "CollisionMesh");
        CHECK(field->sourceType == "StaticMesh");

        TempProject project;
        project.writeCube();
        auto library = project.library();
        MeshCollider component{ .mesh = AssetRef<assets::CollisionMesh>{ cubeMeshId } };
        library.resolve(*type, &component);
        REQUIRE(component.mesh.state() == AssetState::Ready);
        CHECK(component.mesh->indices.size() == 36);
    }
}

TEST_SUITE("AssetLibrary::registerLoader")
{
    TEST_CASE("a game's asset type loads through its loader")
    {
        TempProject project;
        auto library = project.library();
        constexpr AssetId hello{ 0x1111 };
        AssetLoader<Dialogue> loader;
        loader.load = [hello](AssetId id) -> Loaded<Dialogue> {
            if (id != hello)
                return makeError(AssetLibraryErrorCode::NotFound, "no such line");
            return std::make_shared<Dialogue>(Dialogue{ .text = "Hello" });
        };
        REQUIRE(library.registerLoader<Dialogue>(std::move(loader)));

        const auto line = library.load<Dialogue>(hello);
        REQUIRE(line.state() == AssetState::Ready);
        CHECK(line->text == "Hello");
        CHECK(library.load<Dialogue>(AssetId{ 0x2222 }).state() == AssetState::Failed);
    }

    TEST_CASE("an engine asset type cannot be registered again")
    {
        TempProject project;
        auto library = project.library();
        const auto registered = library.registerLoader<assets::AudioClip>({});
        REQUIRE_FALSE(registered);
        CHECK(registered.error().code == AssetLibraryErrorCode::AlreadyRegistered);
    }

    TEST_CASE("a type without a loader fails to load")
    {
        TempProject project;
        auto library = project.library();
        const auto line = library.load<Dialogue>(AssetId{ 0x1111 });
        CHECK(line.state() == AssetState::Failed);
        CHECK(line.slot()->message.contains("no asset loader"));
    }
}

TEST_SUITE("AssetLibrary::add")
{
    TEST_CASE("a run-time asset gets a new ID and loads back as itself")
    {
        TempProject project;
        auto library = project.library();
        const auto first = library.add(std::make_shared<Dialogue>(Dialogue{ .text = "Hi" }));
        const auto second = library.add(std::make_shared<Dialogue>(Dialogue{ .text = "Bye" }));
        REQUIRE(first.state() == AssetState::Ready);
        CHECK(first.id().valid());
        CHECK(first.id() != second.id());
        CHECK(library.load<Dialogue>(first.id()).get() == first.get());
        // It is no file: nothing in the database names it
        CHECK(library.store().find(first.id()) == nullptr);
    }
}

TEST_SUITE("AssetLibrary::collect")
{
    TEST_CASE("a held asset survives, an unreferenced one goes and loads again by its ID")
    {
        TempProject project;
        writeLevel(project);
        auto library = project.library();
        const auto tone = library.find("sounds/tone.wav");
        REQUIRE(tone);
        const auto before = library.slotCount();

        auto clip = library.loadAudioClip(*tone);
        REQUIRE(clip.state() == AssetState::Ready);
        CHECK(library.slotCount() == before + 1);
        CHECK(library.collect() == 0);
        CHECK(library.load<assets::AudioClip>(*tone).slot() == clip.slot());

        const std::weak_ptr<assets::AssetSlot<assets::AudioClip>> slot = clip.slot();
        clip = {};
        CHECK(library.collect() == 1);
        CHECK(slot.expired());
        CHECK(library.slotCount() == before);

        const auto again = library.loadAudioClip(*tone);
        CHECK(again.state() == AssetState::Ready);
        CHECK(again.id() == *tone);
        CHECK(again->frames == 4410);
    }

    TEST_CASE("a run-time asset goes once its last reference does")
    {
        TempProject project;
        auto library = project.library();
        auto line = library.add(std::make_shared<Dialogue>(Dialogue{ .text = "Hi" }));
        const auto id = line.id();
        CHECK(library.collect() == 0);
        CHECK(library.load<Dialogue>(id).get() == line.get());

        line = {};
        CHECK(library.collect() == 1);
        // Made at run time, nothing can load it again
        CHECK(library.load<Dialogue>(id).state() == AssetState::Failed);
    }

    TEST_CASE("the default environment stays though nothing else holds it")
    {
        TempProject project;
        auto library = project.library();
        const auto id = library.defaultEnvironment().id();
        const auto* environment = library.defaultEnvironment().get();
        CHECK(library.collect() == 0);
        CHECK(library.defaultEnvironment().id() == id);
        CHECK(library.defaultEnvironment().get() == environment);
        CHECK(library.load<assets::Environment>(id).get() == environment);
    }
}

TEST_SUITE("AssetLibrary::addFile")
{
    TEST_CASE("a scene written after the scan is found by ID once added")
    {
        TempProject project;
        auto library = project.library();
        project.write("scenes/new.scene", sceneText(propId, { entityText(1, "Lamp") }));
        CHECK_FALSE(library.find("scenes/new.scene"));

        const auto added = library.addFile("scenes/new.scene");
        REQUIRE(added);
        CHECK(*added == propId);
        CHECK(library.find("scenes/new.scene") == propId);
    }

    TEST_CASE("a missing file and a file that is no asset fail with ReadFailed naming the path")
    {
        TempProject project;
        project.write("notes.txt", "no asset");
        auto library = project.library();
        for (const std::string_view path : { "scenes/missing.scene", "notes.txt" })
        {
            CAPTURE(path);
            const auto added = library.addFile(path);
            REQUIRE_FALSE(added);
            CHECK(added.error().code == AssetLibraryErrorCode::ReadFailed);
            CHECK(added.error().message.contains(path));
        }
    }
}

TEST_SUITE("AssetLibrary::instantiateScene")
{
    TEST_CASE("a world's root scene creates its entities with their own IDs and hierarchy")
    {
        TempProject project;
        writeLevel(project);
        auto library = project.library();
        world::World world;
        REQUIRE(library.instantiateScene(world, levelId));

        auto& registry = world.registry();
        // Three of the level, and the prop's two under the holder
        CHECK(registry.entityCount() == 5);
        const auto parent = registry.find(StableId{ 1 });
        const auto child = registry.find(StableId{ 2 });
        const auto holder = registry.find(StableId{ 3 });
        REQUIRE(parent);
        REQUIRE(child);
        REQUIRE(holder);
        CHECK(registry.get<Name>(parent).name == "Parent");
        CHECK(registry.get<Parent>(child).entity == parent);

        // The scene the holder names is instantiated under it, its entities' IDs derived from the holder's
        const auto lamp = registry.find(StableId{ serialize::deriveEntityId(3, 1) });
        const auto bulb = registry.find(StableId{ serialize::deriveEntityId(3, 2) });
        REQUIRE(lamp);
        REQUIRE(bulb);
        CHECK(registry.get<Parent>(lamp).entity == holder);
        CHECK(registry.get<Parent>(bulb).entity == lamp);
        CHECK(registry.get<serialize::SceneInstance>(holder).scene.state() == AssetState::Ready);
    }

    TEST_CASE("the assets a scene's components name are loaded as they join their entity")
    {
        TempProject project;
        writeLevel(project);
        const auto tone = std::format("{:016x}", project.library().find("sounds/tone.wav")->value);
        constexpr AssetId sceneId{ 0x00000000000000c1 };
        project.write("scenes/assets.scene",
            sceneText(sceneId, {
                                   entityText(1, "Speaker", componentsText(std::format(R"("AudioSource": {{ "clip": "{}" }})", tone))),
                                   entityText(2, "Sky", componentsText(R"("Sky": {})")),
                                   entityText(3, "Box", componentsText(std::format(R"("MeshRenderer": {{ "mesh": "{:016x}" }})", boxMeshId.value))),
                               }));
        auto library = project.library();
        world::World world;
        REQUIRE(library.instantiateScene(world, sceneId));

        auto& registry = world.registry();
        const auto& clip = registry.get<audio::AudioSource>(registry.find(StableId{ 1 })).clip;
        CHECK(clip.state() == AssetState::Ready);
        CHECK(clip.get() == library.loadAudioClip(clip.id()).get());
        // A sky without an environment keeps none (the renderer draws it with the default one)
        const auto& sky = registry.get<Sky>(registry.find(StableId{ 2 }));
        CHECK_FALSE(sky.environment.id().valid());
        CHECK(sky.environment.slot() == nullptr);
        // Without a device the mesh fails: the renderer holds the failed reference, so it is not drawn
        const auto& renderer = registry.get<MeshRenderer>(registry.find(StableId{ 3 }));
        CHECK(renderer.mesh.id() == boxMeshId);
        CHECK(renderer.mesh.state() == AssetState::Failed);
        CHECK_FALSE(renderer.material.id().valid());
    }

    TEST_CASE("a component's references of a game's asset type load through its loader as they join their entity")
    {
        TempProject project;
        constexpr AssetId sceneId{ 0x00000000000000c2 };
        project.write("scenes/dialogue.scene",
            sceneText(sceneId, { entityText(1, "Talker",
                                   componentsText(std::format(R"("DialogueHolder": {{ "line": "{:016x}", "reply": "{:016x}" }})", helloId.value, byeId.value))) }));
        auto library = project.library();
        REQUIRE(library.registerLoader<Dialogue>(dialogueLoader()));
        world::World world;
        REQUIRE(library.instantiateScene(world, sceneId));

        auto& registry = world.registry();
        const auto& holder = registry.get<DialogueHolder>(registry.find(StableId{ 1 }));
        REQUIRE(holder.line.state() == AssetState::Ready);
        REQUIRE(holder.reply.state() == AssetState::Ready);
        CHECK(holder.line->text == "Hello");
        CHECK(holder.reply->text == "Bye");
        CHECK(holder.line.slot() == library.load<Dialogue>(helloId).slot());
    }

    TEST_CASE("a root scene fails for an unknown ID, another type and a file that does not parse, leaving the world unchanged")
    {
        TempProject project;
        writeLevel(project);
        auto library = project.library();
        const auto tone = library.find("sounds/tone.wav");
        REQUIRE(tone);
        const std::array cases{
            std::pair{ AssetId{ 0x0123456789abcdefULL }, AssetLibraryErrorCode::NotFound },
            std::pair{ *tone, AssetLibraryErrorCode::WrongType },
            std::pair{ brokenId, AssetLibraryErrorCode::ReadFailed },
        };
        for (const auto& [id, code] : cases)
        {
            CAPTURE(id);
            world::World world;
            const auto created = library.instantiateScene(world, id);
            REQUIRE_FALSE(created);
            CHECK(created.error().code == code);
            CHECK(world.registry().entityCount() == 0);
        }
        // The parser's error is the cause, with the file's path
        world::World world;
        const auto broken = library.instantiateScene(world, brokenId);
        REQUIRE_FALSE(broken);
        CHECK(broken.error().serialize);
        CHECK(broken.error().message.contains("scenes/broken.scene"));
    }

    TEST_CASE("a root scene whose IDs the world has fails with InstantiateFailed")
    {
        TempProject project;
        writeLevel(project);
        auto library = project.library();
        world::World world;
        REQUIRE(library.instantiateScene(world, propId));
        const auto count = world.registry().entityCount();

        const auto again = library.instantiateScene(world, propId);
        REQUIRE_FALSE(again);
        CHECK(again.error().code == AssetLibraryErrorCode::InstantiateFailed);
        CHECK(world.registry().entityCount() == count);
    }

    TEST_CASE("an instance is held by a new entity named after the file, under its parent")
    {
        TempProject project;
        writeLevel(project);
        auto library = project.library();
        world::World world;
        auto& registry = world.registry();
        const auto parent = registry.create("Parent");

        const auto first = library.instantiateScene(world, propId, parent, 0x40);
        REQUIRE(first);
        CHECK(stableId(registry, *first) == 0x40);
        CHECK(registry.get<Name>(*first).name == "prop");
        CHECK(registry.get<Parent>(*first).entity == parent);
        const auto lamp = registry.find(StableId{ serialize::deriveEntityId(0x40, 1) });
        REQUIRE(lamp);
        CHECK(registry.get<Parent>(lamp).entity == *first);

        // A second instance gets IDs of its own, from a random holder ID, and shares the scene file's asset
        const auto second = library.instantiateScene(world, propId, world::Entity{});
        REQUIRE(second);
        CHECK(registry.entityCount() == 7);
        CHECK(stableId(registry, *second) != 0x40);
        CHECK_FALSE(registry.get<Parent>(*second).entity); // A root entity
        CHECK(registry.get<serialize::SceneInstance>(*second).scene.slot() == registry.get<serialize::SceneInstance>(*first).scene.slot());
    }

    TEST_CASE("an instance of a file with an accented name is saved and read back")
    {
        TempProject project;
        std::ofstream{ project.content() / std::filesystem::path{ u8"M\u00f6bel.scene" }, std::ios::binary } << sceneText(propId, { entityText(1, "Lamp") });
        auto library = project.library();
        world::World world;
        const auto holder = library.instantiateScene(world, propId, world::Entity{});
        REQUIRE(holder);
        CHECK(world.registry().get<Name>(*holder).name == "M\u00f6bel");

        const auto saved = serialize::saveScene(world.registry(), componentTypes(), levelId.value);
        REQUIRE(saved);
        const auto read = serialize::parseScene(serialize::writeScene(*saved).value(), componentTypes());
        REQUIRE_MESSAGE(read, (read ? std::string{} : serialize::describe(read.error())));
        REQUIRE(read->entities.size() == 1);
        CHECK(read->entities[0].name == "M\u00f6bel");
    }

    TEST_CASE("a scene file loads as an asset outside instantiateScene, and a hot reload leaves the loaded scene as it was")
    {
        TempProject project;
        writeLevel(project);
        auto library = project.library();

        const auto scene = library.load<serialize::Scene>(propId);
        REQUIRE(scene.state() == AssetState::Ready);
        CHECK(scene->entities.size() == 2);
        const auto* loaded = &*scene;

        project.write("scenes/prop.scene", sceneText(propId, { entityText(1, "Lamp") }));
        const auto changes = library.rescan();
        REQUIRE(changes);
        REQUIRE(changes->changed.size() == 1);
        const auto reloaded = library.reload(*changes);
        CHECK(reloaded.reloaded.empty());
        CHECK(&*scene == loaded);
        CHECK(scene->entities.size() == 2);
        CHECK(library.load<serialize::Scene>(propId)->entities.size() == 2);
    }

    TEST_CASE("a scene file that failed loads again into its slot once it changes")
    {
        TempProject project;
        writeLevel(project);
        auto library = project.library();
        const auto scene = library.load<serialize::Scene>(brokenId);
        REQUIRE(scene.state() == AssetState::Failed);
        const auto firstMessage = scene.slot()->message;
        const auto reload = [&library] {
            const auto changes = library.rescan();
            REQUIRE(changes);
            REQUIRE(changes->changed.size() == 1);
            return library.reload(*changes).reloaded;
        };

        // Broken in another way: failed again, with the new reason
        project.write("scenes/broken.scene", std::format(R"({{ "type": "Scene", "id": "{:016x}", "version": 99 }})", brokenId.value));
        CHECK(reload() == std::vector<AssetId>{ brokenId });
        CHECK(scene.state() == AssetState::Failed);
        CHECK(scene.slot()->message != firstMessage);

        project.write("scenes/broken.scene", sceneText(brokenId, { entityText(1, "Lamp") }));
        CHECK(reload() == std::vector<AssetId>{ brokenId });
        REQUIRE(scene.state() == AssetState::Ready);
        CHECK(scene->entities.size() == 1);
        world::World world;
        CHECK(library.instantiateScene(world, brokenId, world::Entity{}));
        CHECK(project.messages().empty()); // Instantiating it returns its failure
    }

    TEST_CASE("an instance fails for a holder ID in use, a scene that does not load and a model without a device")
    {
        TempProject project;
        writeLevel(project);
        auto library = project.library();
        world::World world;
        REQUIRE(library.instantiateScene(world, propId, world::Entity{}, 0x40));
        const auto count = world.registry().entityCount();

        for (const auto id : { propId, brokenId, AssetId{ 0x0123456789abcdefULL }, boxId })
        {
            CAPTURE(id);
            const auto created = library.instantiateScene(world, id, world::Entity{}, 0x40);
            REQUIRE_FALSE(created);
            CHECK(created.error().code == AssetLibraryErrorCode::InstantiateFailed);
            CHECK(world.registry().entityCount() == count);
        }
        const auto broken = library.instantiateScene(world, brokenId, world::Entity{});
        REQUIRE_FALSE(broken);
        CHECK(broken.error().message.contains("scenes/broken.scene"));
    }
}

TEST_SUITE("AssetLibrary::resolve")
{
    TEST_CASE("loads the references that are IDs without a slot")
    {
        TempProject project;
        writeLevel(project);
        auto library = project.library();
        const auto tone = library.find("sounds/tone.wav");
        REQUIRE(tone);
        const auto& types = componentTypes();

        serialize::SceneInstance instance;
        instance.scene = AssetRef<serialize::Scene>{ propId };
        library.resolve(*types.find<serialize::SceneInstance>(), &instance);
        CHECK(instance.scene.state() == AssetState::Ready);
        CHECK(instance.scene->entities.size() == 2);

        audio::AudioSource source;
        source.clip = AssetRef<assets::AudioClip>{ *tone };
        library.resolve(*types.find<audio::AudioSource>(), &source);
        CHECK(source.clip.state() == AssetState::Ready);

        Sky sky;
        library.resolve(*types.find<Sky>(), &sky);
        CHECK_FALSE(sky.environment.id().valid());
        CHECK(sky.environment.slot() == nullptr);

        // Any other type's asset fields that a member holds, a script's say
        ClipHolder holder{ .clip = AssetRef<assets::AudioClip>{ *tone }, .texture = AssetRef<assets::Texture>{ assets::engine::checker } };
        library.resolve(*types.find<ClipHolder>(), &holder);
        CHECK(holder.clip.get() == source.clip.get());
        CHECK(holder.texture.state() == AssetState::Failed); // No device
    }

    TEST_CASE("loads a game's asset type through its registered loader, of a member and a property")
    {
        TempProject project;
        auto library = project.library();
        REQUIRE(library.registerLoader<Dialogue>(dialogueLoader()));
        const auto& types = componentTypes();

        DialogueHolder holder{ .line = AssetRef<Dialogue>{ helloId }, .reply = AssetRef<Dialogue>{ AssetId{ 0x9999 } } };
        library.resolve(*types.find<DialogueHolder>(), &holder);
        REQUIRE(holder.line.state() == AssetState::Ready);
        CHECK(holder.line.id() == helloId);
        CHECK(holder.line->text == "Hello");
        CHECK(holder.reply.id() == AssetId{ 0x9999 });
        CHECK(holder.reply.state() == AssetState::Failed);
        CHECK(holder.reply.slot()->message == "NotFound: no such line");
    }

    TEST_CASE("leaves a reference of an asset type without a loader without a slot, and logs it")
    {
        TempProject project;
        auto library = project.library();
        const auto& types = componentTypes();

        DialogueHolder holder{ .line = AssetRef<Dialogue>{ helloId }, .reply = {} };
        library.resolve(*types.find<DialogueHolder>(), &holder);
        CHECK(holder.line.id() == helloId);
        CHECK_FALSE(holder.line.slot());
        CHECK(contains(project.messages(), "no asset loader for the asset type 'Dialogue'"));
    }

    TEST_CASE("logs a reference of an asset type without a loader once per ID, and loads it once the type has a loader")
    {
        TempProject project;
        auto library = project.library();
        const auto& type = *componentTypes().find<DialogueHolder>();
        const auto warnings = [&project](AssetId id) {
            const auto text = std::format("Cannot load asset {} ", id);
            return std::ranges::count_if(project.messages(), [&text](const auto& message) { return message.contains(text); });
        };

        const AssetId otherId{ 0x9999 };
        DialogueHolder holder{ .line = AssetRef<Dialogue>{ helloId }, .reply = AssetRef<Dialogue>{ otherId } };
        for (int call = 0; call < 3; ++call)
            library.resolve(type, &holder);
        CHECK(warnings(helloId) == 1);
        CHECK(warnings(otherId) == 1);

        REQUIRE(library.registerLoader<Dialogue>(dialogueLoader()));
        library.resolve(type, &holder);
        CHECK(holder.line.state() == AssetState::Ready);
    }

    TEST_CASE("leaves a reference with a slot and an empty one, and fails an unknown ID")
    {
        TempProject project;
        writeLevel(project);
        auto library = project.library();
        const auto& types = componentTypes();

        const auto own = AssetRef<assets::AudioClip>::ready(AssetId{ 0x77 }, std::make_shared<assets::AudioClip>());
        ClipHolder holder{ .clip = own, .texture = {} };
        library.resolve(*types.find<ClipHolder>(), &holder);
        CHECK(holder.clip.slot() == own.slot());
        CHECK_FALSE(holder.texture.id().valid());
        CHECK_FALSE(holder.texture.slot());

        audio::AudioSource source;
        source.clip = AssetRef<assets::AudioClip>{ AssetId{ 0x0123456789abcdefULL } };
        library.resolve(*types.find<audio::AudioSource>(), &source);
        CHECK(source.clip.state() == AssetState::Failed);
    }
}

TEST_SUITE("AssetLibrary::createMaterial")
{
    TEST_CASE("fails with CreateFailed without a device")
    {
        TempProject project;
        auto library = project.library();
        const auto material = library.createMaterial();
        REQUIRE_FALSE(material);
        CHECK(material.error().code == AssetLibraryErrorCode::CreateFailed);
    }
}

TEST_SUITE("AssetLibrary::copyMaterial")
{
    TEST_CASE("a copy of no material is a new one, which fails with CreateFailed without a device")
    {
        TempProject project;
        auto library = project.library();
        const auto copy = library.copyMaterial({});
        REQUIRE_FALSE(copy);
        CHECK(copy.error().code == AssetLibraryErrorCode::CreateFailed);
    }
}

TEST_SUITE("AssetLibrary::applyMaterialFile")
{
    TEST_CASE("fails for an unknown ID, an asset that is no material file and a material that did not load")
    {
        TempProject project;
        writeLevel(project);
        auto library = project.library();
        auto file = serialize::parseMaterial(materialText(materialId));
        REQUIRE(file);

        const std::array cases{
            std::pair{ AssetId{ 0x0123456789abcdefULL }, AssetLibraryErrorCode::NotFound },
            std::pair{ levelId, AssetLibraryErrorCode::WrongType },
            std::pair{ boxMaterialId, AssetLibraryErrorCode::WrongType }, // A model's material is no file
            std::pair{ materialId, AssetLibraryErrorCode::ReadFailed },   // It needs a device
        };
        for (const auto& [id, code] : cases)
        {
            CAPTURE(id);
            const auto applied = library.applyMaterialFile(id, *file);
            REQUIRE_FALSE(applied);
            CHECK(applied.error().code == code);
        }
        const auto unloaded = library.applyMaterialFile(materialId, *file);
        REQUIRE_FALSE(unloaded);
        CHECK(unloaded.error().message.contains("materials/red.material"));
    }
}

TEST_SUITE("AssetLibrary::rescan")
{
    TEST_CASE("reports the sources changed, added and removed since the scan")
    {
        TempProject project;
        writeLevel(project);
        auto library = project.library();
        project.write("scenes/prop.scene", sceneText(propId, { entityText(1, "Lamp") }));
        project.write("scenes/new.scene", sceneText(AssetId{ 0xc2 }, { entityText(1, "New") }));
        std::filesystem::remove(project.content() / "scenes/broken.scene");

        const auto changes = library.rescan();
        REQUIRE(changes);
        const auto paths = [](const std::vector<assets::SourceFile>& files) {
            std::vector<std::string> result;
            for (const auto& file : files)
                result.push_back(file.path);
            return result;
        };
        CHECK(paths(changes->changed) == std::vector<std::string>{ "scenes/prop.scene" });
        CHECK(paths(changes->added) == std::vector<std::string>{ "scenes/new.scene" });
        CHECK(paths(changes->removed) == std::vector<std::string>{ "scenes/broken.scene" });
        CHECK(changes->gone == std::vector<AssetId>{ brokenId });
        CHECK(library.find("scenes/new.scene") == AssetId{ 0xc2 });
        CHECK_FALSE(library.find("scenes/broken.scene"));
    }

    TEST_CASE("a project that cannot be scanned fails with ReadFailed and keeps the database")
    {
        TempProject project;
        writeLevel(project);
        auto library = project.library();
        std::filesystem::remove_all(project.content());

        const auto changes = library.rescan();
        REQUIRE_FALSE(changes);
        CHECK(changes.error().code == AssetLibraryErrorCode::ReadFailed);
        CHECK(library.find("scenes/level.scene") == levelId);
    }
    TEST_CASE("a rescan begun on a job system is taken into the database once its walk is done")
    {
        TempProject project;
        writeLevel(project);
        core::JobSystem jobs{ { .threads = 2 } };
        auto library = project.library(&jobs);
        project.write("scenes/new.scene", sceneText(AssetId{ 0xc2 }, { entityText(1, "New") }));

        library.beginRescan();
        CHECK(library.rescanPending());
        library.beginRescan(); // One walk at a time: this one does nothing
        std::optional<std::expected<assets::SourceChanges, AssetLibraryError>> finished;
        for (int tries = 0; tries < 5000 && !finished; ++tries)
        {
            finished = library.finishRescan();
            if (!finished)
                std::this_thread::sleep_for(std::chrono::milliseconds{ 1 });
        }
        REQUIRE(finished);
        REQUIRE(*finished);
        CHECK((*finished)->added == std::vector<assets::SourceFile>{ { 0, "scenes/new.scene" } });
        CHECK(library.find("scenes/new.scene") == AssetId{ 0xc2 });
        CHECK_FALSE(library.rescanPending());
        CHECK_FALSE(library.finishRescan());
    }

    TEST_CASE("a rescan whose walk began before addFile is dropped and walked again")
    {
        TempProject project;
        writeLevel(project);
        auto library = project.library(); // No job system: the walk runs in beginRescan

        library.beginRescan();
        project.write("scenes/saved.scene", sceneText(AssetId{ 0xc3 }, { entityText(1, "Saved") }));
        REQUIRE(library.addFile("scenes/saved.scene"));
        CHECK_FALSE(library.finishRescan());
        REQUIRE(library.rescanPending());

        const auto finished = library.finishRescan();
        REQUIRE(finished);
        REQUIRE(*finished);
        CHECK((*finished)->empty());
        CHECK(library.find("scenes/saved.scene") == AssetId{ 0xc3 });
    }

    TEST_CASE("a rescan begun for a project that cannot be walked fails with ReadFailed and keeps the database")
    {
        TempProject project;
        writeLevel(project);
        auto library = project.library();
        std::filesystem::remove_all(project.content());

        library.beginRescan();
        const auto finished = library.finishRescan();
        REQUIRE(finished);
        REQUIRE_FALSE(*finished);
        CHECK(finished->error().code == AssetLibraryErrorCode::ReadFailed);
        CHECK(library.find("scenes/level.scene") == levelId);
        CHECK_FALSE(library.rescanPending());
    }
}

TEST_SUITE("AssetLibrary::reload")
{
    TEST_CASE("a changed source with nothing loaded reloads nothing")
    {
        TempProject project;
        writeLevel(project);
        auto library = project.library();
        project.write("sounds/tone.wav", "changed");
        const auto changes = library.rescan();
        REQUIRE(changes);
        REQUIRE(changes->changed.size() == 1);

        const auto reloaded = library.reload(*changes);
        CHECK(reloaded.reloaded.empty());
        CHECK_FALSE(reloaded.resync);
    }

    TEST_CASE("a loaded clip gets the new contents of its source, failing when it no longer decodes")
    {
        TempProject project;
        writeLevel(project);
        auto library = project.library();
        const auto tone = library.find("sounds/tone.wav");
        REQUIRE(tone);
        const auto clip = library.loadAudioClip(*tone);
        REQUIRE(clip.state() == AssetState::Ready);

        project.write("sounds/tone.wav", "not audio");
        auto changes = library.rescan();
        REQUIRE(changes);
        auto reloaded = library.reload(*changes);
        CHECK(reloaded.reloaded == std::vector<AssetId>{ *tone });
        CHECK_FALSE(reloaded.resync);
        // The reference sees its slot's new state: a clip has no fallback
        CHECK(clip.state() == AssetState::Failed);
        CHECK_FALSE(clip);
        CHECK(contains(project.messages(), "tone.wav"));

        // Restored, it loads again under the same ID
        project.write("sounds/tone.wav", toneWav());
        changes = library.rescan();
        REQUIRE(changes);
        reloaded = library.reload(*changes);
        CHECK(reloaded.reloaded == std::vector<AssetId>{ *tone });
        CHECK(clip.state() == AssetState::Ready);
        CHECK(clip->frames == 4410);
    }

    TEST_CASE("a loaded asset whose ID left the database falls back")
    {
        TempProject project;
        writeLevel(project);
        project.write("sounds/second.wav", toneWav());
        auto library = project.library();
        const auto second = library.find("sounds/second.wav");
        REQUIRE(second);
        const auto clip = library.loadAudioClip(*second);
        REQUIRE(clip.state() == AssetState::Ready);

        std::filesystem::remove(project.content() / "sounds/second.wav");
        std::filesystem::remove(project.content() / "sounds/second.wav.meta");
        const auto changes = library.rescan();
        REQUIRE(changes);
        CHECK(changes->gone == std::vector<AssetId>{ *second });
        const auto reloaded = library.reload(*changes);
        CHECK(std::ranges::contains(reloaded.reloaded, *second));
        CHECK(clip.state() == AssetState::Failed);
    }
}

TEST_SUITE("AssetLibrary::reload")
{
    TEST_CASE("a loaded collision mesh gets the new triangles of its model file, with no resync")
    {
        TempProject project;
        project.writeCube();
        auto library = project.library();
        const auto mesh = library.load<assets::CollisionMesh>(cubeMeshId);
        REQUIRE(mesh.state() == AssetState::Ready);
        REQUIRE(mesh->indices.size() == 36);

        project.write("models/cube.obj", "o cube\nv 0 0 0\nv 2 0 0\nv 0 2 0\nf 1 2 3\n");
        const auto changes = library.rescan();
        REQUIRE(changes);
        const auto reloaded = library.reload(*changes);
        CHECK(std::ranges::contains(reloaded.reloaded, cubeMeshId));
        CHECK_FALSE(reloaded.resync);
        REQUIRE(mesh.state() == AssetState::Ready);
        CHECK(mesh->indices.size() == 3);
        CHECK(mesh->positions.size() == 3);
        CHECK(validTriangles(*mesh));
        CHECK(std::ranges::contains(mesh->positions, math::Float3{ 2.0f, 0.0f, 0.0f }));
    }

    TEST_CASE("a loaded skeleton gets the new joints of its model file")
    {
        TempProject project;
        project.writeSkinned();
        auto library = project.library();
        const auto skeleton = library.load<assets::Skeleton>(rigId);
        REQUIRE(skeleton.state() == AssetState::Ready);
        REQUIRE(skeleton->joints[0].name == "root");

        project.write("models/skinned.gltf", replaced(skinnedGltf, R"("name": "root")", R"("name": "hips")"));
        const auto changes = library.rescan();
        REQUIRE(changes);
        const auto reloaded = library.reload(*changes);
        CHECK(std::ranges::contains(reloaded.reloaded, rigId));
        REQUIRE(skeleton.state() == AssetState::Ready);
        CHECK(skeleton->joints[0].name == "hips");
    }

    TEST_CASE("a reimport keeps a skeleton's sockets")
    {
        TempProject project;
        const std::vector<assets::Socket> sockets{ { .name = "Grip", .joint = "root", .scale = math::Float3{ 2.0f } } };
        project.writeSkinned(skinnedGltf, sockets);
        auto library = project.library();
        const auto skeleton = library.load<assets::Skeleton>(rigId);
        REQUIRE(skeleton.state() == AssetState::Ready);
        REQUIRE(skeleton->sockets == sockets);

        // The model file changes and its sidecar stays: the new skeleton carries the sockets again
        project.write("models/skinned.gltf", replaced(skinnedGltf, R"("name": "root")", R"("name": "hips")"));
        const auto changes = library.rescan();
        REQUIRE(changes);
        const auto reloaded = library.reload(*changes);
        CHECK(std::ranges::contains(reloaded.reloaded, rigId));
        REQUIRE(skeleton.state() == AssetState::Ready);
        CHECK(skeleton->joints[0].name == "hips");
        CHECK(skeleton->sockets == sockets);
    }

    TEST_CASE("a skeleton that fails is missing once a reimport removed it, not while its model file is broken or deleted")
    {
        TempProject project;
        project.writeSkinned();
        auto library = project.library();
        const auto skeleton = library.load<assets::Skeleton>(rigId);
        REQUIRE(skeleton.state() == AssetState::Ready);
        CHECK_FALSE(skeleton.slot()->missing);
        const auto reload = [&] {
            const auto changes = library.rescan();
            REQUIRE(changes);
            CHECK(std::ranges::contains(library.reload(*changes).reloaded, rigId));
        };
        const auto restore = [&] {
            project.write("models/skinned.gltf", skinnedGltf);
            reload();
            CHECK(skeleton.state() == AssetState::Ready);
            CHECK_FALSE(skeleton.slot()->missing);
        };

        // A half-written export
        project.write("models/skinned.gltf", std::string_view{ skinnedGltf }.substr(0, 1000));
        reload();
        CHECK(skeleton.state() == AssetState::Failed);
        CHECK_FALSE(skeleton.slot()->missing);
        restore();

        // The skin has another name, so the sidecar's Skeleton/rig names no part
        project.write("models/skinned.gltf", replaced(skinnedGltf, R"("name": "rig")", R"("name": "other")"));
        reload();
        CHECK(skeleton.state() == AssetState::Failed);
        CHECK(skeleton.slot()->missing);
        // Broken now: whether it has the skeleton is not known
        project.write("models/skinned.gltf", "{");
        reload();
        CHECK(skeleton.state() == AssetState::Failed);
        CHECK_FALSE(skeleton.slot()->missing);
        restore();

        // The sidecar stays, and with it the IDs
        std::filesystem::remove(project.content() / "models/skinned.gltf");
        reload();
        CHECK(skeleton.state() == AssetState::Failed);
        CHECK_FALSE(skeleton.slot()->missing);
        restore();

        std::filesystem::remove(project.content() / "models/skinned.gltf");
        std::filesystem::remove(project.content() / "models/skinned.gltf.meta");
        reload();
        CHECK(skeleton.state() == AssetState::Failed);
        CHECK(skeleton.slot()->missing);
    }

    TEST_CASE("a load that fails at once is missing for an unknown ID and a removed part, not for a broken file")
    {
        TempProject project;
        project.writeSkinned(replaced(skinnedGltf, R"("name": "rig")", R"("name": "other")"));
        project.write("sounds/broken.wav", "no audio");
        auto library = project.library();
        CHECK(library.load<assets::Skeleton>(rigId).slot()->missing);
        CHECK(library.load<assets::Skeleton>(AssetId{ 0x0123456789abcdefULL }).slot()->missing);
        CHECK_FALSE(library.load<assets::Skeleton>(bodyMeshId).slot()->missing); // Another kind of part

        const auto broken = library.find("sounds/broken.wav");
        REQUIRE(broken);
        const auto clip = library.load<assets::AudioClip>(*broken);
        REQUIRE(clip.state() == AssetState::Failed);
        CHECK_FALSE(clip.slot()->missing);
    }

    TEST_CASE("a loaded skeleton gets the sockets of its changed sidecar")
    {
        TempProject project;
        project.writeSkinned();
        auto library = project.library();
        const auto skeleton = library.load<assets::Skeleton>(rigId);
        REQUIRE(skeleton.state() == AssetState::Ready);
        REQUIRE(skeleton->sockets.empty());

        const std::vector<assets::Socket> sockets{ { .name = "Grip", .joint = "root" } };
        project.writeSkinnedSidecar(sockets);
        const auto changes = library.rescan();
        REQUIRE(changes);
        const auto reloaded = library.reload(*changes);
        CHECK(std::ranges::contains(reloaded.reloaded, rigId));
        REQUIRE(skeleton.state() == AssetState::Ready);
        CHECK(skeleton->sockets == sockets);
    }

    TEST_CASE("a loaded animation clip gets the new keys of its model file")
    {
        TempProject project;
        project.writeAnimated();
        auto library = project.library();
        const auto walk = library.load<assets::AnimationClip>(walkId);
        REQUIRE(walk.state() == AssetState::Ready);
        REQUIRE(walk->channels[0].interpolation == assets::AnimationInterpolation::Step);

        project.write("models/animated.gltf", replaced(animatedGltf, R"("interpolation": "STEP")", R"("interpolation": "LINEAR")"));
        const auto changes = library.rescan();
        REQUIRE(changes);
        const auto reloaded = library.reload(*changes);
        CHECK(std::ranges::contains(reloaded.reloaded, walkId));
        REQUIRE(walk.state() == AssetState::Ready);
        CHECK(walk->channels[0].interpolation == assets::AnimationInterpolation::Linear);
    }

    TEST_CASE("a reimport keeps an animation clip's markers")
    {
        TempProject project;
        const std::vector<assets::ClipMarker> markers{ { .name = "Step", .time = 0.5f } };
        project.writeAnimated(animatedGltf, markers);
        auto library = project.library();
        const auto walk = library.load<assets::AnimationClip>(walkId);
        REQUIRE(walk.state() == AssetState::Ready);
        REQUIRE(walk->markers == markers);

        // The model file changes and its sidecar stays: the new clip carries the markers again
        project.write("models/animated.gltf", replaced(animatedGltf, R"("interpolation": "STEP")", R"("interpolation": "LINEAR")"));
        const auto changes = library.rescan();
        REQUIRE(changes);
        const auto reloaded = library.reload(*changes);
        CHECK(std::ranges::contains(reloaded.reloaded, walkId));
        REQUIRE(walk.state() == AssetState::Ready);
        CHECK(walk->channels[0].interpolation == assets::AnimationInterpolation::Linear);
        CHECK(walk->markers == markers);
    }

    TEST_CASE("a loaded animation clip gets the markers of its changed sidecar")
    {
        TempProject project;
        project.writeAnimated(animatedGltf, { { .name = "Step", .time = 0.5f } });
        auto library = project.library();
        const auto walk = library.load<assets::AnimationClip>(walkId);
        REQUIRE(walk.state() == AssetState::Ready);
        REQUIRE(walk->markers.size() == 1);

        const std::vector<assets::ClipMarker> markers{ { .name = "Step", .time = 0.75f }, { .name = "Step", .time = 1.5f } };
        project.writeAnimatedSidecar(markers);
        const auto changes = library.rescan();
        REQUIRE(changes);
        const auto reloaded = library.reload(*changes);
        CHECK(std::ranges::contains(reloaded.reloaded, walkId));
        REQUIRE(walk.state() == AssetState::Ready);
        CHECK(walk->markers == markers);
    }
}

TEST_SUITE("AssetLibrary::saveSidecar")
{
    TEST_CASE("writes the sidecar, which no rescan reports, and reloads the file's loaded assets with it")
    {
        TempProject project;
        project.writeSkinned();
        auto library = project.library();
        const auto skeleton = library.load<assets::Skeleton>(rigId);
        REQUIRE(skeleton.state() == AssetState::Ready);
        REQUIRE(library.rescan());

        auto sidecar = library.fileSidecar(skinnedId);
        REQUIRE(sidecar);
        sidecar->sidecar.settings.strictNames = true;
        const auto* before = skeleton.get();
        const auto saved = library.saveSidecar(skinnedId, *sidecar);
        REQUIRE_MESSAGE(saved, (saved ? std::string{} : describe(saved.error())));
        CHECK(std::ranges::contains(saved->reloaded, rigId));
        CHECK(skeleton.state() == AssetState::Ready);
        CHECK(skeleton.get() != before);
        CHECK(readBytes(project.content() / "models/skinned.gltf.meta") == assets::writeSidecar(sidecar->sidecar));
        CHECK(library.store().find(skinnedId)->settings.strictNames); // The database read it again
        const auto changes = library.rescan();
        REQUIRE(changes);
        CHECK(changes->empty());
    }

    TEST_CASE("a texture without color space and a part back at the default leave no trace in the file")
    {
        TempProject project;
        project.writeTexture(false);
        project.writeSkinned();
        auto library = project.library();

        auto texture = library.fileSidecar(swatchId);
        REQUIRE(texture);
        texture->sidecar.settings.srgb.reset();
        REQUIRE(library.saveSidecar(swatchId, *texture));
        CHECK_FALSE(readBytes(project.content() / "textures/swatch.png.meta").contains("srgb"));

        const auto untouched = readBytes(project.content() / "models/skinned.gltf.meta");
        auto model = library.fileSidecar(skinnedId);
        REQUIRE(model);
        model->sidecar.partSettings["StaticMesh/body/0"].srgb = false;
        REQUIRE(library.saveSidecar(skinnedId, *model));
        CHECK(readBytes(project.content() / "models/skinned.gltf.meta").contains("srgb"));
        model->sidecar.partSettings.erase("StaticMesh/body/0");
        REQUIRE(library.saveSidecar(skinnedId, *model));
        CHECK(readBytes(project.content() / "models/skinned.gltf.meta") == untouched);
    }

    TEST_CASE("fails for a sidecar with a keep reason, a part and an unknown ID, writing nothing")
    {
        TempProject project;
        project.writeSkinned();
        const auto file = project.content() / "models/skinned.gltf.meta";
        project.write("models/skinned.gltf.meta", "// Tidied by hand\n" + readBytes(file));
        const auto before = readBytes(file);
        auto library = project.library();

        auto kept = library.fileSidecar(skinnedId);
        REQUIRE(kept);
        kept->sidecar.settings.strictNames = true;
        const auto saved = library.saveSidecar(skinnedId, *kept);
        REQUIRE_FALSE(saved);
        CHECK(saved.error().code == AssetLibraryErrorCode::ReadFailed);
        CHECK(describe(saved.error()).contains("differs from the written form"));
        CHECK(readBytes(file) == before);

        const auto part = library.saveSidecar(rigId, FileSidecar{});
        REQUIRE_FALSE(part);
        CHECK(part.error().code == AssetLibraryErrorCode::WrongType);
        const auto unknown = library.saveSidecar(AssetId{ 0x0123456789abcdefULL }, FileSidecar{});
        REQUIRE_FALSE(unknown);
        CHECK(unknown.error().code == AssetLibraryErrorCode::NotFound);
    }
}

TEST_SUITE("AssetLibrary::checkStrictNames")
{
    // skinnedGltf with a second primitive in its mesh: each has a material of its own, both called "paint".
    auto twoPaints() -> std::string
    {
        const auto primitives = replaced(skinnedGltf, R"("indices": 4 } ])",
            R"("indices": 4, "material": 0 }, { "attributes": { "POSITION": 0, "JOINTS_0": 3, "WEIGHTS_0": 1 }, "indices": 4, "material": 1 } ])");
        return replaced(primitives, R"("skins":)", R"("materials": [ { "name": "paint" }, { "name": "paint" } ], "skins":)");
    }

    // Gives the library a loaded model with a node per name of 'nodes', as no test here has a device to load one with.
    auto fillModel(AssetLibrary & library, std::initializer_list<std::string> nodes) -> void
    {
        auto model = std::make_shared<assets::Model>();
        for (const auto& name : nodes)
            model->nodes.push_back({ .name = name });
        (void)library.fill<assets::Model>(skinnedId, std::move(model));
    }

    TEST_CASE("passes a model whose parts and nodes have names of their own, and changes nothing")
    {
        TempProject project;
        project.writeSkinned();
        const auto before = readBytes(project.content() / "models/skinned.gltf.meta");
        auto library = project.library();
        fillModel(library, { "root", "upper", "tip" });

        const auto checked = library.checkStrictNames(skinnedId);
        CHECK_MESSAGE(checked, (checked ? std::string{} : describe(checked.error())));
        CHECK(readBytes(project.content() / "models/skinned.gltf.meta") == before);
    }

    TEST_CASE("names the part whose name is used twice or missing")
    {
        TempProject project;
        project.writeSkinned(twoPaints());
        auto library = project.library();
        const auto repeated = library.checkStrictNames(skinnedId);
        REQUIRE_FALSE(repeated);
        REQUIRE(repeated.error().assets);
        CHECK(repeated.error().assets->message.contains("Material name 'paint' is used more than once"));

        TempProject other;
        other.writeSkinned(replaced(skinnedGltf, R"("name": "body")", R"("name": "")"));
        auto otherLibrary = other.library();
        const auto unnamed = otherLibrary.checkStrictNames(skinnedId);
        REQUIRE_FALSE(unnamed);
        REQUIRE(unnamed.error().assets);
        CHECK(unnamed.error().assets->message.contains("has no name"));
    }

    TEST_CASE("names the node whose name is used twice")
    {
        TempProject project;
        project.writeSkinned();
        auto library = project.library();
        fillModel(library, { "root", "arm", "arm" });
        const auto checked = library.checkStrictNames(skinnedId);
        REQUIRE_FALSE(checked);
        REQUIRE(checked.error().serialize);
        CHECK(checked.error().serialize->message.contains("Entity name 'arm' is used more than once"));
    }

    TEST_CASE("fails for a part, a file that is no model and a model that does not load")
    {
        TempProject project;
        project.writeSkinned();
        project.writeTexture(true);
        auto library = project.library();
        for (const auto id : { rigId, swatchId })
        {
            const auto checked = library.checkStrictNames(id);
            REQUIRE_FALSE(checked);
            CHECK(checked.error().code == AssetLibraryErrorCode::WrongType);
        }
        const auto unloaded = library.checkStrictNames(skinnedId); // There is no device
        REQUIRE_FALSE(unloaded);
        CHECK(unloaded.error().code == AssetLibraryErrorCode::ReadFailed);
    }
}

TEST_SUITE("AssetLibrary::request")
{
    TEST_CASE("without a job system a request gives a ready slot, as a load does")
    {
        TempProject project;
        writeLevel(project);
        auto library = project.library();
        const auto tone = library.find("sounds/tone.wav");
        REQUIRE(tone);
        const auto clip = library.request<assets::AudioClip>(*tone);
        CHECK(clip.state() == AssetState::Ready);
        CHECK(library.jobsInFlight() == 0);
        CHECK(library.loadAudioClip(*tone).slot() == clip.slot());
    }

    TEST_CASE("a request comes back pending and update publishes it")
    {
        TempProject project;
        writeLevel(project);
        core::JobSystem jobs{ { .threads = 2 } };
        auto library = project.library(&jobs);
        const auto tone = library.find("sounds/tone.wav");
        REQUIRE(tone);
        const auto clip = library.request<assets::AudioClip>(*tone);
        // Only the main thread publishes, at update
        CHECK(clip.state() == AssetState::Pending);
        CHECK(library.jobsInFlight() == 1);

        REQUIRE(updateUntilPublished(library, clip));
        CHECK(clip.state() == AssetState::Ready);
        CHECK(clip->frames == 4410);
        CHECK(library.jobsInFlight() == 0);
        CHECK(library.takeReadied().reloaded == std::vector<AssetId>{ *tone });
        CHECK(library.loadAudioClip(*tone).slot() == clip.slot());
    }

    TEST_CASE("a second request of an ID gives the same slot and runs no second job")
    {
        TempProject project;
        project.writeCube();
        core::JobSystem jobs{ { .threads = 2 } };
        auto library = project.library(&jobs);
        const auto first = library.request<assets::CollisionMesh>(cubeMeshId);
        const auto second = library.request<assets::CollisionMesh>(cubeMeshId);
        CHECK(first.state() == AssetState::Pending);
        CHECK(second.slot() == first.slot());
        CHECK(library.jobsInFlight() == 1);

        REQUIRE(updateUntilPublished(library, first));
        REQUIRE(first.state() == AssetState::Ready);
        CHECK(first->indices.size() == 36);
        CHECK(validTriangles(*first));
        // A known ID is returned as it is
        CHECK(library.request<assets::CollisionMesh>(cubeMeshId).slot() == first.slot());
        CHECK(library.jobsInFlight() == 0);
    }

    TEST_CASE("a load of a requested ID waits for its job and publishes it at once")
    {
        TempProject project;
        writeLevel(project);
        core::JobSystem jobs{ { .threads = 2 } };
        auto library = project.library(&jobs);
        const auto tone = library.find("sounds/tone.wav");
        REQUIRE(tone);
        const auto requested = library.request<assets::AudioClip>(*tone);
        REQUIRE(requested.state() == AssetState::Pending);

        const auto loaded = library.loadAudioClip(*tone);
        CHECK(loaded.slot() == requested.slot());
        CHECK(requested.state() == AssetState::Ready);
        CHECK(library.jobsInFlight() == 0);
    }

    TEST_CASE("waitForAssets publishes every request")
    {
        TempProject project;
        writeLevel(project);
        project.writeCube();
        core::JobSystem jobs{ { .threads = 2 } };
        auto library = project.library(&jobs);
        const auto tone = library.find("sounds/tone.wav");
        REQUIRE(tone);
        const auto clip = library.request<assets::AudioClip>(*tone);
        const auto mesh = library.request<assets::CollisionMesh>(cubeMeshId);
        CHECK(library.jobsInFlight() == 2);

        library.waitForAssets();
        CHECK(library.jobsInFlight() == 0);
        CHECK(clip.state() == AssetState::Ready);
        CHECK(mesh.state() == AssetState::Ready);
        // In the order they were requested
        CHECK(library.takeReadied().reloaded == std::vector<AssetId>{ *tone, cubeMeshId });
    }

    TEST_CASE("a request that cannot load fails at once, and one whose job fails fails at update")
    {
        TempProject project;
        writeLevel(project);
        project.write("sounds/junk.wav", "not audio");
        core::JobSystem jobs{ { .threads = 2 } };
        auto library = project.library(&jobs);

        // No such asset: the prepare step fails on the main thread
        const auto unknown = library.request<assets::AudioClip>(AssetId{ 0x0123456789abcdefULL });
        CHECK(unknown.state() == AssetState::Failed);
        CHECK(library.jobsInFlight() == 0);
        CHECK(library.request<assets::AudioClip>(levelId).state() == AssetState::Failed);

        const auto junk = library.find("sounds/junk.wav");
        REQUIRE(junk);
        const auto undecodable = library.request<assets::AudioClip>(*junk);
        CHECK(undecodable.state() == AssetState::Pending);
        library.waitForAssets();
        CHECK(undecodable.state() == AssetState::Failed);
        CHECK(std::ranges::count_if(project.messages(), [](const std::string& message) { return message.contains("junk.wav"); }) == 1);
    }

    TEST_CASE("a finished job whose slot nobody holds is dropped, and a later request loads it again")
    {
        TempProject project;
        writeLevel(project);
        core::JobSystem jobs{ { .threads = 2 } };
        auto library = project.library(&jobs);
        const auto tone = library.find("sounds/tone.wav");
        REQUIRE(tone);
        const auto slots = library.slotCount();

        // The world that requested it went before the job finished
        const std::weak_ptr<assets::AssetSlot<assets::AudioClip>> slot = library.request<assets::AudioClip>(*tone).slot();
        CHECK(library.jobsInFlight() == 1);
        CHECK_FALSE(slot.expired()); // The library keeps it while its job runs, through a collect too
        CHECK(library.collect() == 0);
        library.waitForAssets();
        CHECK(library.jobsInFlight() == 0);
        // Erased, not left pending: nothing was published
        CHECK(slot.expired());
        CHECK(library.slotCount() == slots);
        CHECK(library.takeReadied().reloaded.empty());

        const auto again = library.request<assets::AudioClip>(*tone);
        CHECK(again.state() == AssetState::Pending);
        library.waitForAssets();
        CHECK(again.state() == AssetState::Ready);
    }

    TEST_CASE("an upload whose entry left the database meanwhile fails")
    {
        TempProject project;
        writeLevel(project);
        project.write("sounds/second.wav", toneWav());
        core::JobSystem jobs{ { .threads = 2 } };
        auto library = project.library(&jobs);
        const auto second = library.find("sounds/second.wav");
        REQUIRE(second);
        const auto clip = library.request<assets::AudioClip>(*second);
        REQUIRE(clip.state() == AssetState::Pending);

        // A new sidecar gives the file a new ID; the job may be reading the file itself
        std::filesystem::remove(project.content() / "sounds/second.wav.meta");
        const auto changes = library.rescan();
        REQUIRE(changes);
        CHECK(std::ranges::contains(changes->gone, *second));
        library.waitForAssets();
        CHECK(clip.state() == AssetState::Failed);
    }

    TEST_CASE("a game's type without a prepare step loads at once")
    {
        TempProject project;
        core::JobSystem jobs{ { .threads = 2 } };
        auto library = project.library(&jobs);
        REQUIRE(library.registerLoader<Dialogue>(dialogueLoader()));
        const auto line = library.request<Dialogue>(helloId);
        REQUIRE(line.state() == AssetState::Ready);
        CHECK(line->text == "Hello");
        CHECK(library.jobsInFlight() == 0);
    }

    TEST_CASE("a scene's components request their assets, which waitForAssets publishes")
    {
        TempProject project;
        writeLevel(project);
        project.writeCube();
        const auto tone = std::format("{:016x}", project.library().find("sounds/tone.wav")->value);
        constexpr AssetId sceneId{ 0x00000000000000d1 };
        project.write("scenes/assets.scene",
            sceneText(sceneId, {
                                   entityText(1, "Speaker", componentsText(std::format(R"("AudioSource": {{ "clip": "{}" }})", tone))),
                                   entityText(2, "Holder", componentsText(std::format(R"("ClipHolder": {{ "clip": "{}" }})", tone))),
                               }));
        core::JobSystem jobs{ { .threads = 2 } };
        auto library = project.library(&jobs);
        world::World world;
        REQUIRE(library.instantiateScene(world, sceneId));

        auto& registry = world.registry();
        const auto& clip = registry.get<audio::AudioSource>(registry.find(StableId{ 1 })).clip;
        const auto& held = registry.get<ClipHolder>(registry.find(StableId{ 2 })).clip;
        CHECK(clip.state() == AssetState::Pending);
        CHECK(held.slot() == clip.slot()); // One job for both
        CHECK(library.jobsInFlight() == 1);
        library.waitForAssets();
        CHECK(clip.state() == AssetState::Ready);
    }

    TEST_CASE("a hot reload of a requested asset publishes after its request, with the new contents")
    {
        TempProject project;
        writeLevel(project);
        core::JobSystem jobs{ { .threads = 2 } };
        auto library = project.library(&jobs);
        const auto tone = library.find("sounds/tone.wav");
        REQUIRE(tone);
        const auto clip = library.request<assets::AudioClip>(*tone);
        REQUIRE(clip.state() == AssetState::Pending);

        project.write("sounds/tone.wav", "not audio");
        const auto changes = library.rescan();
        REQUIRE(changes);
        const auto reloaded = library.reload(*changes);
        CHECK(reloaded.reloaded.empty()); // In the background, behind the request
        CHECK(library.jobsInFlight() == 2);
        CHECK(clip.state() == AssetState::Pending);

        library.waitForAssets();
        CHECK(library.jobsInFlight() == 0);
        // The reload read the new contents, whatever the job read
        CHECK(clip.state() == AssetState::Failed);
        CHECK(library.takeReloaded().reloaded == std::vector<AssetId>{ *tone });
    }

    TEST_CASE("with a job system a hot reload returns at once, and the old contents stay until an update publishes it")
    {
        TempProject project;
        writeLevel(project);
        core::JobSystem jobs{ { .threads = 2 } };
        auto library = project.library(&jobs);
        const auto tone = library.find("sounds/tone.wav");
        REQUIRE(tone);
        const auto clip = library.loadAudioClip(*tone);
        REQUIRE(clip.state() == AssetState::Ready);

        project.write("sounds/tone.wav", "not audio");
        const auto changes = library.rescan();
        REQUIRE(changes);
        const auto reloaded = library.reload(*changes);
        CHECK(reloaded.reloaded.empty());
        CHECK(library.jobsInFlight() == 1);
        CHECK(clip.state() == AssetState::Ready);
        CHECK(clip->frames == 4410);
        CHECK(library.takeReloaded().reloaded.empty());

        // Updates, as frames do
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{ 30 };
        while (library.jobsInFlight() != 0 && std::chrono::steady_clock::now() < deadline)
        {
            library.update();
            std::this_thread::sleep_for(std::chrono::milliseconds{ 1 });
        }
        CHECK(clip.state() == AssetState::Failed);
        CHECK(library.takeReloaded().reloaded == std::vector<AssetId>{ *tone });
        CHECK(library.takeReloaded().reloaded.empty());
        CHECK(library.takeReadied().reloaded.empty()); // It never left Ready
    }

    TEST_CASE("a source removed while its reload runs falls back at once, and the reload publishes nothing")
    {
        TempProject project;
        writeLevel(project);
        project.write("sounds/second.wav", toneWav());
        core::JobSystem jobs{ { .threads = 2 } };
        auto library = project.library(&jobs);
        const auto second = library.find("sounds/second.wav");
        REQUIRE(second);
        const auto clip = library.loadAudioClip(*second);
        REQUIRE(clip.state() == AssetState::Ready);

        project.write("sounds/second.wav", toneWav());
        auto changes = library.rescan();
        REQUIRE(changes);
        CHECK(library.reload(*changes).reloaded.empty());
        CHECK(library.jobsInFlight() == 1);

        // On Windows the reload's job may still read the file: retried until it lets go (nothing publishes meanwhile)
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{ 10 };
        std::error_code removed;
        while (!std::filesystem::remove(project.content() / "sounds/second.wav", removed) && removed && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds{ 1 });
        REQUIRE(!removed);
        std::filesystem::remove(project.content() / "sounds/second.wav.meta");
        changes = library.rescan();
        REQUIRE(changes);
        REQUIRE(changes->gone == std::vector<AssetId>{ *second });
        CHECK(library.reload(*changes).reloaded == std::vector<AssetId>{ *second });
        CHECK(clip.state() == AssetState::Failed);

        library.waitForAssets();
        CHECK(clip.state() == AssetState::Failed);
        CHECK(library.takeReloaded().reloaded.empty());
    }

    TEST_CASE("a collision mesh of a model file reloads in the background")
    {
        TempProject project;
        project.writeCube();
        core::JobSystem jobs{ { .threads = 2 } };
        auto library = project.library(&jobs);
        const auto mesh = library.load<assets::CollisionMesh>(cubeMeshId);
        REQUIRE(mesh.state() == AssetState::Ready);
        REQUIRE(mesh->indices.size() == 36);

        project.write("models/cube.obj", "o cube\nv 0 0 0\nv 2 0 0\nv 0 2 0\nf 1 2 3\n");
        const auto changes = library.rescan();
        REQUIRE(changes);
        CHECK(library.reload(*changes).reloaded.empty());
        CHECK(mesh->indices.size() == 36);

        library.waitForAssets();
        CHECK(mesh->indices.size() == 3);
        const auto reloaded = library.takeReloaded();
        CHECK(reloaded.reloaded == std::vector<AssetId>{ cubeMeshId });
        CHECK_FALSE(reloaded.resync);
    }
}

namespace
{
// models/helmet/Helmet.gltf, whose two external images have texture assets of their own: albedo.png beside it and
// textures/normal.png. Only the asset store reads it, never an import.
constexpr std::string_view helmetGltf{ R"json({ "asset": { "version": "2.0" },
  "images": [ { "uri": "albedo.png" }, { "uri": "../../textures/normal.png" } ] })json" };

// The IDs of the helmet and its two textures.
struct Helmet
{
    AssetId model;
    AssetId albedo;
    AssetId normal;
};

auto writeHelmet(const TempProject& project) -> void
{
    project.write("models/helmet/Helmet.gltf", helmetGltf);
    project.write("models/helmet/albedo.png", "never decoded");
    project.write("textures/normal.png", "never decoded");
}

auto findHelmet(const AssetLibrary& library) -> Helmet
{
    const auto model = library.find("models/helmet/Helmet.gltf");
    const auto albedo = library.find("models/helmet/albedo.png");
    const auto normal = library.find("textures/normal.png");
    REQUIRE(model);
    REQUIRE(albedo);
    REQUIRE(normal);
    return { *model, *albedo, *normal };
}

// What the stand-in loaders' jobs did. A model's job waits for a go, as a long import does, then, if 'awaitTextures',
// until its textures' jobs began.
struct StandInJobs
{
    std::binary_semaphore go{ 0 };
    bool awaitTextures{ false };
    std::atomic<bool> modelDone{ false };
    std::atomic<std::size_t> texturesWhenModelDone{ 0 }; // How many texture jobs had begun when the model's ended
    std::mutex mutex;
    std::vector<AssetId> ran; // The jobs, in the order they began; guarded by 'mutex'

    auto begin(AssetId id) -> void
    {
        const std::scoped_lock lock{ mutex };
        ran.push_back(id);
    }
    auto began() -> std::vector<AssetId>
    {
        const std::scoped_lock lock{ mutex };
        return ran;
    }
    auto texturesBegun(const Helmet& helmet) -> std::size_t
    {
        const std::scoped_lock lock{ mutex };
        return static_cast<std::size_t>(std::ranges::count_if(ran, [&](AssetId id) { return id == helmet.albedo || id == helmet.normal; }));
    }
};

// Waits until 'done', for a few seconds at most: whether it is.
auto waitUntil(const std::function<bool()>& done) -> bool
{
    const auto until = std::chrono::steady_clock::now() + std::chrono::seconds{ 5 };
    while (!done() && std::chrono::steady_clock::now() < until)
        std::this_thread::sleep_for(std::chrono::milliseconds{ 1 });
    return done();
}

// CPU-only stand-ins of the GPU assets' loaders of assets::Model and assets::Texture, which need a device. The model's
// request is built as the GPU assets build it: its external textures go with it (AssetJob::early) and its request step
// names them again for its upload to wait for. Both uploads fail: there is no device.
auto registerStandIns(AssetLibrary& library, StandInJobs& standIn, const Helmet& helmet) -> void
{
    auto context = library.loaders();
    REQUIRE(library.registerLoader<assets::Texture>({
        .prepare = [&standIn](AssetId id) -> std::expected<AssetJob<assets::Texture>, AssetLibraryError> {
            return AssetJob<assets::Texture>{ .run = [&standIn, id]() -> std::expected<AssetUpload<assets::Texture>, AssetLibraryError> {
                standIn.begin(id);
                return AssetUpload<assets::Texture>{ .upload = []() -> Loaded<assets::Texture> { return makeError(AssetLibraryErrorCode::CreateFailed, "no device"); } };
            } };
        },
    }));
    REQUIRE(library.registerLoader<assets::Model>({
        .prepare = [&standIn, &helmet, context](AssetId id) -> std::expected<AssetJob<assets::Model>, AssetLibraryError> {
            const auto entry = *context.store().find(id);
            const auto textures = context.externalTextures(entry);
            return AssetJob<assets::Model>{
                .run = [&standIn, &helmet, context, id, textures]() -> std::expected<AssetUpload<assets::Model>, AssetLibraryError> {
                    standIn.begin(id);
                    (void)standIn.go.try_acquire_for(std::chrono::seconds{ 5 }); // Bounded: a test that never lets go is slow, not stuck
                    if (standIn.awaitTextures)
                        (void)waitUntil([&] { return standIn.texturesBegun(helmet) == 2; });
                    standIn.texturesWhenModelDone = standIn.texturesBegun(helmet);
                    standIn.modelDone = true;
                    return AssetUpload<assets::Model>{
                        .request = [context, textures] {
                            for (const auto& texture : textures)
                                (void)context.cache().request<assets::Texture>(texture.id);
                            return textures; },
                        .upload = []() -> Loaded<assets::Model> { return makeError(AssetLibraryErrorCode::CreateFailed, "no device"); },
                    };
                },
                .early = textures,
            };
        },
    }));
}
}

namespace
{
// A CPU-only stand-in of the GPU assets' model loader: a model of one node, named by the file's first line, or a failure
// if that is "broken". The engine's cube, the fallback, has no node.
auto registerNodeModels(AssetLibrary& library) -> void
{
    auto context = library.loaders();
    REQUIRE(library.registerLoader<assets::Model>({
        .prepare = [context](AssetId id) -> std::expected<AssetJob<assets::Model>, AssetLibraryError> {
            return AssetJob<assets::Model>{ .run = [context, id, entry = *context.store().find(id)]() -> std::expected<AssetUpload<assets::Model>, AssetLibraryError> {
                auto model = std::make_shared<assets::Model>();
                model->name = "Cube";
                if (id != assets::engine::cube)
                {
                    const auto text = context.store().read(entry).value();
                    const auto line = text.substr(0, text.find('\n'));
                    if (line == "broken")
                        return makeError(AssetLibraryErrorCode::ReadFailed, "the model is broken");
                    model->name = "Box";
                    model->nodes.push_back({ .name = line });
                }
                return AssetUpload<assets::Model>{ .upload = [model]() -> Loaded<assets::Model> { return model; } };
            } };
        },
        .fallback = [context](AssetId id) { return id != assets::engine::cube ? context.cache().load<assets::Model>(assets::engine::cube).shared() : nullptr; },
    }));
}

auto hasEntity(const serialize::Scene& scene, std::string_view name) -> bool
{
    return std::ranges::contains(scene.entities, name, &serialize::SceneEntity::name);
}
}

TEST_SUITE("AssetLoaderContext::requestPart")
{
    TEST_CASE("a part is missing from a model that lacks it, not from one that failed to load")
    {
        TempProject project;
        project.writeBox("models/box.obj");
        project.write("models/box.obj", "broken\n");
        auto library = project.library();
        registerNodeModels(library);

        const auto material = library.load<assets::Material>(boxMaterialId);
        REQUIRE(material.state() == AssetState::Failed);
        CHECK(material.slot()->message.contains("its model failed to load: ReadFailed: the model is broken"));
        CHECK_FALSE(material.slot()->missing);

        project.write("models/box.obj", "Lid\n"); // Its model has a node and no material
        const auto changes = library.rescan();
        REQUIRE(changes);
        (void)library.reload(*changes);
        REQUIRE(material.state() == AssetState::Failed);
        CHECK(material.slot()->message.contains("'models/box.obj' has no material 'Material/box'"));
        CHECK(material.slot()->missing);
    }
}

TEST_SUITE("AssetLibrary::reload of a model file's scene")
{
    TEST_CASE("a scene that failed with its model loads again once the model has, and a loaded one stays")
    {
        TempProject project;
        project.writeBox("models/box.obj");
        project.write("models/box.obj", "broken\n");
        core::JobSystem jobs{ { .threads = 2 } };
        auto library = project.library(&jobs);
        registerNodeModels(library);
        const auto change = [&](std::string_view text) {
            project.write("models/box.obj", text);
            const auto changes = library.rescan();
            REQUIRE(changes);
            REQUIRE(changes->changed.size() == 1);
            (void)library.reload(*changes);
            library.waitForAssets();
        };

        world::World world;
        const auto holder = library.instantiateScene(world, boxId, world::Entity{}, 0x40);
        REQUIRE(holder);
        library.waitForAssets();
        const auto scene = world.registry().get<serialize::SceneInstance>(*holder).scene;
        REQUIRE(scene.state() == AssetState::Failed);
        REQUIRE(scene);
        CHECK(hasEntity(*scene, "Cube"));
        (void)serialize::placePendingInstances(world.registry(), componentTypes());
        const auto placedAsCube = world.registry().entityCount();

        // With the model's slot, and without it once a collect took it: the instance holds only the scene's
        bool collected = false;
        SUBCASE("whose model is loaded") {}
        SUBCASE("whose model was collected")
        {
            collected = true;
        }
        if (collected)
        {
            (void)library.collect();
            REQUIRE_FALSE(library.loaders().cache().find<assets::Model>(boxId));
        }

        change("broken\nstill\n");
        CHECK(scene.state() == AssetState::Failed);
        CHECK(scene.slot()->message.contains("the model is broken"));

        if (collected)
        {
            (void)library.collect();
            REQUIRE_FALSE(library.loaders().cache().find<assets::Model>(boxId));
        }
        change("Lid\n");
        REQUIRE(scene.state() == AssetState::Ready);
        CHECK(hasEntity(*scene, "Lid"));
        CHECK(library.jobsInFlight() == 0);

        // The instance stays the cube and is saved as its holder alone; a new one has the model's nodes
        CHECK(world.registry().entityCount() == placedAsCube);
        const auto saved = serialize::saveScene(world.registry(), componentTypes(), levelId.value);
        REQUIRE(saved);
        CHECK(saved->entities.size() == 1);
        REQUIRE(library.instantiateScene(world, boxId, world::Entity{}));
        CHECK(world.registry().entityCount() == placedAsCube + 1 + scene->entities.size());

        // Loaded now: a later change leaves it
        const auto* loaded = scene.get();
        change("Handle\n");
        CHECK(scene.get() == loaded);
        CHECK(hasEntity(*scene, "Lid"));
    }
}

TEST_SUITE("AssetLibrary::request")
{
    TEST_CASE("a model's request puts its external textures in flight before its job has finished")
    {
        TempProject project;
        writeHelmet(project);
        core::JobSystem jobs{ { .threads = 4 } };
        auto library = project.library(&jobs);
        const auto helmet = findHelmet(library);
        StandInJobs standIn;
        registerStandIns(library, standIn, helmet);

        const auto model = library.request<assets::Model>(helmet.model);
        CHECK(model.state() == AssetState::Pending);
        CHECK(library.jobsInFlight() == 3);
        CHECK(waitUntil([&] { return standIn.texturesBegun(helmet) == 2; }));
        CHECK_FALSE(standIn.modelDone.load()); // Its job waits for the go

        // The model's request holds them, though nothing else does: updates publish them rather than drop them
        CHECK(waitUntil([&] {
            library.update();
            return library.jobsInFlight() == 1;
        }));
        standIn.go.release();
        library.waitForAssets();
        CHECK(model.state() == AssetState::Failed);
        CHECK(standIn.texturesWhenModelDone == 2);
        CHECK(standIn.began().size() == 3); // Its request step found them published: no texture loaded twice
        CHECK(library.jobsInFlight() == 0);
    }

    TEST_CASE("a model's external textures take room among the loads in flight behind it")
    {
        TempProject project;
        writeHelmet(project);
        core::JobSystem jobs{ { .threads = 2 } };
        auto library = project.library(&jobs, { .loadsInFlight = 1 });
        const auto helmet = findHelmet(library);
        StandInJobs standIn;
        registerStandIns(library, standIn, helmet);

        const auto model = library.request<assets::Model>(helmet.model);
        CHECK(waitUntil([&] { return !standIn.began().empty(); }));
        std::this_thread::sleep_for(std::chrono::milliseconds{ 20 }); // A texture job that should not start would have
        CHECK(standIn.began() == std::vector{ helmet.model });        // The textures wait queued behind it
        CHECK(library.jobsInFlight() == 3);

        standIn.go.release();
        library.waitForAssets();
        // The model's settle starts the queued textures past the limit, on both workers: they begin in either order
        const auto began = standIn.began();
        REQUIRE(began.size() == 3);
        CHECK(began[0] == helmet.model);
        CHECK(std::ranges::is_permutation(began | std::views::drop(1), std::array{ helmet.albedo, helmet.normal }));
        CHECK(library.jobsInFlight() == 0);
    }

    TEST_CASE("a load of a model requests its external textures before it imports it, so they load meanwhile")
    {
        TempProject project;
        writeHelmet(project);
        core::JobSystem jobs{ { .threads = 2 } };
        auto library = project.library(&jobs);
        const auto helmet = findHelmet(library);
        StandInJobs standIn;
        standIn.awaitTextures = true;
        registerStandIns(library, standIn, helmet);

        standIn.go.release();
        const auto model = library.load<assets::Model>(helmet.model); // Its job runs here, the textures' on the workers
        CHECK(model.state() == AssetState::Failed);
        CHECK(standIn.texturesWhenModelDone == 2);
        CHECK(library.jobsInFlight() == 0);
    }
}

TEST_SUITE("AssetLibrary::defaultEnvironment")
{
    TEST_CASE("is one ready environment under its own ID, holding none without the GPU assets")
    {
        TempProject project;
        auto library = project.library();
        const auto first = library.defaultEnvironment();
        const auto second = library.defaultEnvironment();
        REQUIRE(first.state() == AssetState::Ready);
        CHECK(first.slot() == second.slot());
        CHECK(first.id().valid());
        CHECK(library.load<assets::Environment>(first.id()).get() == first.get());
        CHECK_FALSE(first.get());
    }
}

TEST_SUITE("AssetLibrary::projectStore")
{
    TEST_CASE("is the development store of the sources, whose import cache a load fills")
    {
        TempProject project;
        writeLevel(project);
        auto sources = project.sources();
        sources.importCache = project.root() / "imported";
        auto library = createLibrary(sources);
        REQUIRE(library);
        const auto tone = library->find("sounds/tone.wav");
        REQUIRE(tone);
        REQUIRE(library->loadAudioClip(*tone).state() == AssetState::Ready);

        REQUIRE(library->projectStore());
        const auto& importCache = library->projectStore()->importCache();
        const auto cached = importCache.loadAudioFile(project.content() / "sounds/tone.wav");
        REQUIRE(cached);
        CHECK(cached->cached);
        CHECK_FALSE(importCache.loadAudioFile(project.content() / "sounds/missing.wav"));
    }

    TEST_CASE("has an import cache that keeps nothing without a folder")
    {
        TempProject project;
        writeLevel(project);
        auto library = project.library();
        const auto tone = library.find("sounds/tone.wav");
        REQUIRE(tone);
        REQUIRE(library.loadAudioClip(*tone).state() == AssetState::Ready);
        const auto again = library.store().loadAudio(*library.store().find(*tone));
        REQUIRE(again);
        CHECK_FALSE(again->cached);
    }
}

namespace
{
// A store of the folder 'root' alone, as the engine content.
auto folderStore(const std::filesystem::path& root) -> std::unique_ptr<assets::ProjectStore>
{
    auto store = assets::ProjectStore::open({ .scan = { .roots = { { root, true } } } });
    REQUIRE(store);
    return std::move(*store);
}
}

TEST_SUITE("loadEngineTemplates")
{
    TEST_CASE("reads the PBR and unlit templates of the engine content")
    {
        const auto templates = loadEngineTemplates(*folderStore(paths::content()), paths::shaders());
        REQUIRE(templates);
        CHECK(templates->pbr.name == "pbr.template");
        CHECK(templates->unlit.name == "unlit.template");
        CHECK(templates->pbr.desc.surface == "pbr");
        CHECK_FALSE(templates->pbr.block.fields.empty());
    }

    TEST_CASE("a folder without the templates or their layouts fails with ReadFailed naming the file")
    {
        TempProject project;
        const auto noTemplates = loadEngineTemplates(*folderStore(project.root()), paths::shaders());
        REQUIRE_FALSE(noTemplates);
        CHECK(noTemplates.error().code == AssetLibraryErrorCode::ReadFailed);
        CHECK(noTemplates.error().message.contains("pbr.template"));

        const auto noLayouts = loadEngineTemplates(*folderStore(paths::content()), project.root());
        REQUIRE_FALSE(noLayouts);
        CHECK(noLayouts.error().code == AssetLibraryErrorCode::ReadFailed);
        CHECK(noLayouts.error().message.contains("pbr.layout.json"));
    }
}

TEST_SUITE("AssetLibrary::takeReadied")
{
    TEST_CASE("reports a reserved slot filled later, with resync for a mesh and not for an audio clip")
    {
        TempProject project;
        auto library = project.library();
        constexpr AssetId meshId{ 0x5151 };
        constexpr AssetId clipId{ 0x5252 };
        const auto mesh = library.reserve<assets::StaticMesh>(meshId);
        const auto clip = library.reserve<assets::AudioClip>(clipId);
        CHECK(mesh.state() == AssetState::Pending);
        CHECK(library.takeReadied().reloaded.empty());

        // A mesh needs a device: an empty one stands in, as only its type matters here
        (void)library.fill<assets::AudioClip>(clipId, std::make_shared<assets::AudioClip>());
        auto readied = library.takeReadied();
        CHECK(readied.reloaded == std::vector<AssetId>{ clipId });
        CHECK_FALSE(readied.resync);

        (void)library.fill<assets::StaticMesh>(meshId, nullptr);
        readied = library.takeReadied();
        CHECK(readied.reloaded == std::vector<AssetId>{ meshId });
        CHECK(readied.resync);
        CHECK(mesh.state() == AssetState::Ready);
        CHECK(library.takeReadied().reloaded.empty());
    }
}
