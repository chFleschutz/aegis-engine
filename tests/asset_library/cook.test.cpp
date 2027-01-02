#include "../assets/animated_gltf.h"

#include <doctest/doctest.h>

import std;
import aegis.asset_library;
import aegis.assets;
import aegis.assets.importers;
import aegis.assets.store;
import aegis.audio;
import aegis.core;
import aegis.paths;
import aegis.reflect;
import aegis.serialize;
import aegis.ui;
import aegis.world;

// The cook's walk (cookRoots, collectCookSet) and its pak (cookPak) on a small project, without a device.

namespace
{
using namespace aegis;
using assets::AssetId;
using assets::AssetRef;

constexpr AssetId levelId{ 0xa1 };
constexpr AssetId propId{ 0xa2 };
constexpr AssetId paintedId{ 0xa3 };
constexpr AssetId woodId{ 0xa4 };
constexpr AssetId toneId{ 0xa5 };
constexpr AssetId hudId{ 0xa6 };
constexpr AssetId themeId{ 0xa7 };
constexpr AssetId iconId{ 0xa8 };
constexpr AssetId frameId{ 0xa9 };
constexpr AssetId unusedId{ 0xaa };
constexpr AssetId extraId{ 0xab };
constexpr AssetId labelFontId{ 0xac };
constexpr AssetId paintId{ 0xad };
constexpr AssetId cubeId{ 0xc0 };
constexpr AssetId cubeMeshId{ 0xc1 };
constexpr AssetId cubeMaterialId{ 0xc2 };
constexpr AssetId triId{ 0xd0 };
constexpr AssetId triMeshId{ 0xd1 };
constexpr AssetId triMaterialId{ 0xd2 };
constexpr AssetId triImageId{ 0xd3 };
constexpr AssetId triEmbeddedId{ 0xd4 };
constexpr AssetId animatedId{ 0xe0 };
constexpr AssetId walkId{ 0xe1 };
constexpr AssetId missingId{ 0xdead };

// A component of a game whose asset reference is no engine component's.
struct Holder
{
    AssetRef<assets::Texture> texture;
};

// The types a game's scenes and UI documents hold: the engine's that need no engine, and Holder.
auto cookTypes() -> const reflect::TypeRegistry&
{
    static const auto types = [] {
        reflect::TypeRegistry registry;
        REQUIRE(world::registerComponents(registry));
        REQUIRE(serialize::registerComponents(registry));
        REQUIRE(audio::registerComponents(registry));
        REQUIRE(ui::registerControls(registry));
        auto holder = world::registerComponent<Holder>(registry, "Holder");
        REQUIRE(holder);
        holder->field("texture", &Holder::texture);
        REQUIRE(holder->status());
        REQUIRE(registry.validate());
        return registry;
    }();
    return types;
}

auto sceneText(AssetId id, std::string_view entities) -> std::string
{
    return std::format(R"({{
  "type": "Scene", "id": "{:016x}", "version": 1,
  "types": {{ "AudioSource": 1, "Holder": 1, "MeshRenderer": 1, "SceneInstance": 1, "Sky": 1, "Transform": 1 }},
  "entities": [ {} ]
}})",
        id.value, entities);
}

auto entityText(std::uint64_t id, std::string_view components) -> std::string
{
    return std::format(R"({{ "id": "{:016x}", "name": "E{}", "components": {{ {} }} }})", id, id, components);
}

auto materialText(AssetId id, AssetId texture) -> std::string
{
    return std::format(R"({{ "type": "Material", "id": "{:016x}", "version": 1, "template": "{:016x}", "parameters": {{ "albedoMap": "{:016x}", "roughness": 0.5 }} }})",
        id.value, assets::engine::pbrTemplate.value, texture.value);
}

// The painted material with the template 'materialTemplate' and the members 'parameters', whose first line is the file's
// line 4.
auto paintedText(AssetId materialTemplate, std::string_view parameters) -> std::string
{
    return std::format(R"({{
  "type": "Material", "id": "{:016x}", "version": 1, "template": "{:016x}",
  "parameters": {{
{}
  }}
}})",
        paintedId.value, materialTemplate.value, parameters);
}

// A UI document whose root names a theme, with a TextureRect showing 'image' and a Label whose overrides name a font
// of the project.
auto uiText(AssetId image) -> std::string
{
    return std::format(R"({{
  "type": "UiDocument", "id": "{:016x}", "version": 1,
  "types": {{ "Control": 1, "Label": 1, "TextureRect": 1 }},
  "root": {{
    "id": "0000000000000001", "name": "Root", "type": "Control", "fields": {{ "theme": "{:016x}" }},
    "children": [
      {{ "id": "0000000000000002", "name": "Icon", "type": "TextureRect", "fields": {{ "texture": "{:016x}" }} }},
      {{ "id": "0000000000000003", "name": "Score", "type": "Label", "fields": {{}}, "themeOverrides": {{ "normal": {{ "font": "{:016x}" }} }} }}
    ]
  }}
}})",
        hudId.value, themeId.value, image.value, labelFontId.value);
}

// A theme whose panels are a nine-slice texture and whose buttons use the engine's font.
auto themeText() -> std::string
{
    return std::format(R"({{
  "type": "Theme", "id": "{:016x}", "version": 1,
  "types": {{
    "Button": {{ "normal": {{ "font": "{:016x}" }} }},
    "Panel": {{ "normal": {{ "styleBoxes": {{ "panel": {{ "kind": "texture", "texture": "{:016x}" }} }} }} }}
  }}
}})",
        themeId.value, assets::engine::defaultFont.value, frameId.value);
}

// A 2x2 RGBA PNG.
constexpr std::array<std::uint8_t, 80> pngBytes{ 0x89, 0x50, 0x4e, 0x47, 0x0d, 0x0a, 0x1a, 0x0a, 0x00, 0x00, 0x00, 0x0d,
    0x49, 0x48, 0x44, 0x52, 0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0x02, 0x08, 0x06, 0x00, 0x00, 0x00, 0x72, 0xb6,
    0x0d, 0x24, 0x00, 0x00, 0x00, 0x17, 0x49, 0x44, 0x41, 0x54, 0x78, 0x9c, 0x63, 0xf8, 0xcf, 0xc0, 0xf0, 0x1f, 0x08,
    0x1b, 0x18, 0x80, 0xf4, 0x7f, 0x2e, 0x11, 0x39, 0x06, 0x00, 0x3b, 0x7c, 0x05, 0xb8, 0x43, 0xcc, 0xa5, 0x25, 0x00,
    0x00, 0x00, 0x00, 0x49, 0x45, 0x4e, 0x44, 0xae, 0x42, 0x60, 0x82 };

auto png() -> std::string
{
    return { reinterpret_cast<const char*>(pngBytes.data()), pngBytes.size() };
}

// A triangle (three positions, three 16-bit indices, base64) whose material reads the external image 'tri.png'.
constexpr std::string_view triGltf{ R"({
  "asset": { "version": "2.0" },
  "buffers": [ { "byteLength": 42, "uri": "data:application/octet-stream;base64,AAAAAAAAAAAAAAAAAACAPwAAAAAAAAAAAAAAAAAAgD8AAAAAAAABAAIA" } ],
  "bufferViews": [ { "buffer": 0, "byteOffset": 0, "byteLength": 36 }, { "buffer": 0, "byteOffset": 36, "byteLength": 6 } ],
  "accessors": [
    { "bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3", "min": [0, 0, 0], "max": [1, 1, 0] },
    { "bufferView": 1, "componentType": 5123, "count": 3, "type": "SCALAR" }
  ],
  "images": [ { "uri": "tri.png" } ],
  "textures": [ { "source": 0 } ],
  "materials": [ { "name": "m", "pbrMetallicRoughness": { "baseColorTexture": { "index": 0 } } } ],
  "meshes": [ { "name": "tri", "primitives": [ { "attributes": { "POSITION": 0 }, "indices": 1, "material": 0 } ] } ],
  "nodes": [ { "name": "n", "mesh": 0 } ],
  "scenes": [ { "nodes": [0] } ]
})" };

// triGltf with its image embedded (pngBytes, base64) under the name 'paint'.
auto embeddedTriGltf() -> std::string
{
    constexpr std::string_view external{ R"("uri": "tri.png")" };
    std::string text{ triGltf };
    return text.replace(text.find(external), external.size(),
        R"("name": "paint", "uri": "data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAIAAAACCAYAAABytg0kAAAAF0lEQVR4nGP4z8DwHwgbGID0fy4ROQYAO3wFuEPMpSUAAAAASUVORK5CYII=")");
}

auto readBytes(const std::filesystem::path& path) -> std::string
{
    std::ifstream file{ path, std::ios::binary };
    REQUIRE(file);
    return std::string{ std::istreambuf_iterator<char>{ file }, {} };
}

// A scratch project (its assets in content/) that removes itself, with the engine content beside it. What the library
// logs while it lives is kept, not printed.
class CookProject
{
public:
    CookProject()
    {
        static std::atomic<int> counter{ 0 };
        m_root = std::filesystem::temp_directory_path() / std::format("aegis-cook-test-{}-{}", AssetId::generate().toString(), counter++);
        std::filesystem::create_directories(paths::projectContent(m_root));
        log::setSink([this](const log::Message& message) { m_messages.emplace_back(message.text); });
    }
    ~CookProject()
    {
        log::setSink({});
        std::error_code error;
        std::filesystem::remove_all(m_root, error);
    }
    CookProject(const CookProject&) = delete;
    auto operator=(const CookProject&) -> CookProject& = delete;

    void write(const std::string& relative, std::string_view text) const
    {
        const auto file = paths::projectContent(m_root) / relative;
        std::filesystem::create_directories(file.parent_path());
        std::ofstream{ file, std::ios::binary } << text;
    }

    // A foreign file 'relative' with a sidecar of the importer 'importer', its ID 'id' and its parts 'parts'.
    void writeForeign(const std::string& relative, std::string_view bytes, std::string_view importer, AssetId id,
        std::initializer_list<std::pair<std::string, AssetId>> parts = {}) const
    {
        write(relative, bytes);
        assets::Sidecar sidecar;
        sidecar.id = id;
        sidecar.importer = std::string{ importer };
        for (const auto& [key, part] : parts)
            sidecar.subAssets.emplace(key, part);
        write(relative + ".meta", assets::writeSidecar(sidecar));
    }

    // The engine content's unit cube as models/cube.obj, its sidecar naming its mesh and, unless 'complete' is false,
    // its default material.
    void writeCube(bool complete = true) const
    {
        if (complete)
            writeForeign("models/cube.obj", readBytes(paths::content() / "cube.obj"), "model", cubeId,
                { { "StaticMesh/cube/0", cubeMeshId }, { std::string{ assets::SubAssetKeys::defaultMaterial }, cubeMaterialId } });
        else
            writeForeign("models/cube.obj", readBytes(paths::content() / "cube.obj"), "model", cubeId, { { "StaticMesh/cube/0", cubeMeshId } });
    }

    // The project every walk test starts from:
    // - scenes/level.scene: the cube's mesh and the painted material, the tone, a Holder's texture, an instance of the prop
    // - prefabs/prop.scene: the triangle (by its mesh) with an override that gives it the wood material
    // - the materials, the textures they name (painted names paint.png), the UI document, its theme and their images, and an unused texture
    void writeProject() const
    {
        write("scenes/level.scene",
            sceneText(levelId, std::format("{}, {}, {}",
                                   entityText(1, std::format(R"("MeshRenderer": {{ "mesh": "{:016x}", "material": "{:016x}" }}, "AudioSource": {{ "clip": "{:016x}" }})", cubeMeshId.value, paintedId.value, toneId.value)),
                                   entityText(2, std::format(R"("Holder": {{ "texture": "{:016x}" }})", iconId.value)),
                                   entityText(3, std::format(R"("SceneInstance": {{ "scene": "{:016x}" }})", propId.value)))));
        write("prefabs/prop.scene", sceneText(propId, entityText(1, std::format(R"("MeshRenderer": {{ "mesh": "{:016x}" }})", triMeshId.value))));
        write("materials/painted.material", materialText(paintedId, paintId));
        write("materials/wood.material", materialText(woodId, frameId));
        write("sounds/tone.wav", readBytes(std::filesystem::path{ AEGIS_TEST_AUDIO_DIR } / "tone_mono.wav"));
        write("ui/hud.ui", uiText(iconId));
        write("ui/game.theme", themeText());
        writeForeign("textures/icon.png", png(), "texture", iconId);
        writeForeign("textures/paint.png", png(), "texture", paintId);
        writeForeign("textures/frame.png", png(), "texture", frameId);
        writeForeign("textures/unused.png", png(), "texture", unusedId);
        writeForeign("extra/data.png", png(), "texture", extraId);
        writeForeign("fonts/label.ttf", readBytes(paths::content() / "fonts" / "Inter-Regular.ttf"), "font", labelFontId);
        writeForeign("models/tri.png", png(), "texture", triImageId);
        writeForeign("models/tri.gltf", triGltf, "model", triId, { { "StaticMesh/tri/0", triMeshId }, { "Material/m", triMaterialId } });
        writeCube();
        // The sound's sidecar, so its ID is known
        writeForeign("sounds/tone.wav", readBytes(std::filesystem::path{ AEGIS_TEST_AUDIO_DIR } / "tone_mono.wav"), "audio", toneId);
    }

    [[nodiscard]] auto read(const std::string& relative) const -> std::string { return readBytes(content() / relative); }

    void remove(const std::string& relative) const
    {
        REQUIRE(std::filesystem::remove(paths::projectContent(m_root) / relative));
    }

    // A pak file 'name' beside the project's content.
    [[nodiscard]] auto pak(std::string_view name) const -> std::filesystem::path { return m_root / name; }

    // The folder of its assets.
    [[nodiscard]] auto content() const -> std::filesystem::path { return paths::projectContent(m_root); }

    [[nodiscard]] auto library(core::JobSystem* jobs = nullptr) const -> AssetLibrary { return library(paths::content(), jobs); }
    [[nodiscard]] auto library(const std::filesystem::path& engineContent, core::JobSystem* jobs = nullptr) const -> AssetLibrary
    {
        const AssetLibrary::Sources sources{ .project = m_root, .engineContent = engineContent, .indexFile = {}, .importCache = m_root / "cache" };
        auto library = openProjectStore(sources, &assets::importer()).and_then([&](auto store) { return AssetLibrary::create(std::move(store), cookTypes(), jobs); });
        REQUIRE_MESSAGE(library, (library ? std::string{} : describe(library.error())));
        return std::move(*library);
    }

private:
    std::filesystem::path m_root;
    std::vector<std::string> m_messages;
};

auto walk(AssetLibrary& library, std::initializer_list<AssetId> roots) -> std::expected<std::vector<AssetId>, AssetLibraryError>
{
    const std::vector<AssetId> list{ roots };
    return collectCookSet(library, cookTypes(), list);
}

auto pack(auto&& library, std::initializer_list<AssetId> roots, const std::filesystem::path& pak) -> std::expected<CookedPak, AssetLibraryError>
{
    const std::vector<AssetId> list{ roots };
    return cookPak(library, cookTypes(), list, pak);
}

// A cook of the project with the project file's cook.include and cook.exclude: its roots, what it packs and its warnings
struct ProjectCook
{
    std::vector<AssetId> roots;
    std::vector<AssetId> assets;
    std::vector<std::string> warnings;
};

auto cookProject(const CookProject& project, const std::vector<std::string>& include, const std::vector<std::string>& exclude) -> ProjectCook
{
    auto library = project.library();
    auto roots = cookRoots(library, include, exclude);
    REQUIRE_MESSAGE(roots, (roots ? std::string{} : describe(roots.error())));
    const auto pak = project.pak("Game.pak");
    auto cooked = cookPak(library, cookTypes(), *roots, pak, exclude);
    REQUIRE_MESSAGE(cooked, (cooked ? std::string{} : describe(cooked.error())));
    REQUIRE(cooked->pak.write());
    const auto store = assets::PakStore::open(pak);
    REQUIRE(store);
    std::vector<AssetId> packed{ std::from_range, (*store)->entries() | std::views::transform(&assets::AssetEntry::id) };
    std::ranges::sort(packed);
    return { .roots = std::move(*roots), .assets = std::move(packed), .warnings = std::move(cooked->report.warnings) };
}

// Cooks 'roots' to the pak 'pak' and reads the file back.
auto cookedBytes(auto&& library, std::initializer_list<AssetId> roots, const std::filesystem::path& pak) -> std::string
{
    auto cooked = pack(library, roots, pak);
    REQUIRE_MESSAGE(cooked, (cooked ? std::string{} : describe(cooked.error())));
    const auto written = cooked->pak.write();
    REQUIRE_MESSAGE(written, (written ? std::string{} : assets::describe(written.error())));
    return readBytes(pak);
}

// The temporary files a cook of 'pak' has beside it.
auto temporaryFiles(const std::filesystem::path& pak) -> std::vector<std::string>
{
    std::vector<std::string> names;
    for (const auto& file : std::filesystem::directory_iterator{ pak.parent_path() })
    {
        if (file.path().extension() == ".tmp")
            names.push_back(file.path().filename().string());
    }
    return names;
}

auto has(const std::vector<AssetId>& ids, AssetId id) -> bool
{
    return std::ranges::binary_search(ids, id);
}
}

TEST_CASE("collectCookSet follows a scene's components, its instances and the materials and models they reach")
{
    CookProject project;
    project.writeProject();
    auto library = project.library();

    const auto cooked = walk(library, { levelId });
    REQUIRE_MESSAGE(cooked, (cooked ? std::string{} : describe(cooked.error())));
    CHECK(std::ranges::is_sorted(*cooked));
    CHECK(std::ranges::adjacent_find(*cooked) == cooked->end());

    // The engine's components (a MeshRenderer, an AudioSource) and a game's (Holder)
    CHECK(has(*cooked, levelId));
    CHECK(has(*cooked, paintedId));
    CHECK(has(*cooked, toneId));
    CHECK(has(*cooked, iconId));
    // A part takes its model file and every other part of it
    CHECK(has(*cooked, cubeMeshId));
    CHECK(has(*cooked, cubeId));
    CHECK(has(*cooked, cubeMaterialId));
    // A material file takes its textures and its template
    CHECK(has(*cooked, paintId));
    CHECK(has(*cooked, assets::engine::pbrTemplate));
    // The instance's scene, the model its entity names and that model's external image
    CHECK(has(*cooked, propId));
    CHECK(has(*cooked, triId));
    CHECK(has(*cooked, triMaterialId));
    CHECK(has(*cooked, triImageId));
    // Nothing the level doesn't reach
    CHECK_FALSE(has(*cooked, woodId));
    CHECK_FALSE(has(*cooked, unusedId));
    CHECK_FALSE(has(*cooked, hudId));
}

TEST_CASE("collectCookSet follows an instance's overrides")
{
    CookProject project;
    project.writeProject();
    project.write("scenes/level.scene", sceneText(levelId, std::format(R"({{ "id": "0000000000000003", "name": "Holder", "components": {{ "SceneInstance": {{ "scene": "{:016x}" }} }},
      "overrides": {{ "0000000000000001": {{ "MeshRenderer": {{ "material": "{:016x}" }} }} }} }})",
                                                               propId.value, woodId.value)));
    auto library = project.library();

    const auto cooked = walk(library, { levelId });
    REQUIRE_MESSAGE(cooked, (cooked ? std::string{} : describe(cooked.error())));
    CHECK(has(*cooked, woodId));
    CHECK(has(*cooked, frameId)); // The wood material's texture
}

TEST_CASE("collectCookSet follows a UI document's controls and theme overrides, and a theme's fonts and textures")
{
    CookProject project;
    project.writeProject();
    auto library = project.library();

    const auto cooked = walk(library, { hudId });
    REQUIRE_MESSAGE(cooked, (cooked ? std::string{} : describe(cooked.error())));
    CHECK(has(*cooked, themeId));                     // The root's theme field
    CHECK(has(*cooked, iconId));                      // The TextureRect's texture
    CHECK(has(*cooked, labelFontId));                 // The Label's font override
    CHECK(has(*cooked, assets::engine::defaultFont)); // The theme's font
    CHECK(has(*cooked, frameId));                     // The theme's nine-slice texture
    CHECK(cooked->size() == 6);
}

TEST_CASE("collectCookSet fails on every missing reference, naming it and the file that references it")
{
    CookProject project;
    project.writeProject();
    project.write("prefabs/prop.scene", sceneText(propId, entityText(1, std::format(R"("MeshRenderer": {{ "mesh": "{:016x}" }})", missingId.value))));
    project.write("materials/painted.material", materialText(paintedId, AssetId{ missingId.value + 1 }));
    auto library = project.library();

    const auto cooked = walk(library, { levelId });
    REQUIRE_FALSE(cooked);
    CHECK(cooked.error().code == AssetLibraryErrorCode::NotFound);
    const auto& message = cooked.error().message;
    CHECK(message.contains("2 failures"));
    CHECK(message.contains(std::format("'prefabs/prop.scene' references the asset {}", missingId)));
    CHECK(message.contains(std::format("'materials/painted.material' references the asset {}", AssetId{ missingId.value + 1 })));
}

TEST_CASE("collectCookSet fails on a material parameter its template cannot take, naming the file and the line")
{
    struct Case
    {
        AssetId materialTemplate;
        std::string parameters;
        std::vector<std::string> failures; // Each one's text after the file
    };
    const std::vector<Case> cases{
        // A parameter the template lacks: a typo, and what a change of only the template leaves
        { assets::engine::pbrTemplate, R"("roughness": 0.5,
"bogus": 1)",
            { "line 5: InvalidValue: the template has no parameter 'bogus'" } },
        { assets::engine::unlitTemplate, R"("roughness": 0.5)", { "line 4: InvalidValue: the template has no parameter 'roughness'" } },
        // A value of another kind, in both directions
        { assets::engine::pbrTemplate, R"("roughness": [1, 1, 1])", { "line 4: InvalidValue: 'roughness' is not a value of the parameter's kind" } },
        { assets::engine::pbrTemplate, R"("albedoMap": 7)", { "line 4: InvalidValue: 'albedoMap' names no texture" } },
        // Two in one file are two failures
        { assets::engine::pbrTemplate, R"("bogus": 1,
"roughness": 0.5,
"metallic": [1, 1])",
            { "line 4: InvalidValue: the template has no parameter 'bogus'", "line 6: InvalidValue: 'metallic' is not a value of the parameter's kind" } },
        // An ID is a reference only for a texture parameter, so one that names nothing is no second failure
        { assets::engine::pbrTemplate, std::format(R"("bogus": "{0:016x}",
"roughness": "{0:016x}")",
                                           missingId.value),
            { "line 4: InvalidValue: the template has no parameter 'bogus'", "line 5: InvalidValue: 'roughness' is not a value of the parameter's kind" } },
    };
    CookProject project;
    project.writeProject();
    for (const auto& each : cases)
    {
        CAPTURE(each.parameters);
        project.write("materials/painted.material", paintedText(each.materialTemplate, each.parameters));
        auto library = project.library();

        const auto cooked = walk(library, { levelId });
        REQUIRE_FALSE(cooked);
        const auto& message = cooked.error().message;
        CAPTURE(message);
        CHECK(cooked.error().code == AssetLibraryErrorCode::InvalidValue);
        CHECK(message.contains(std::format("({} failure{}):", each.failures.size(), each.failures.size() == 1 ? "" : "s")));
        for (const auto& failure : each.failures)
            CHECK(message.contains(std::format("'materials/painted.material': {}", failure)));
    }
}

TEST_CASE("collectCookSet fails once on a material file that names no template")
{
    CookProject project;
    project.writeProject();
    const auto failureOf = [&](AssetId materialTemplate) {
        // Nothing to check the parameter against, so it is no failure of its own
        project.write("materials/painted.material", paintedText(materialTemplate, R"("bogus": 1)"));
        auto library = project.library();
        const auto cooked = walk(library, { levelId });
        REQUIRE_FALSE(cooked);
        CHECK(cooked.error().message.contains("(1 failure):"));
        return cooked.error();
    };

    // Another asset
    const auto other = failureOf(iconId);
    CHECK(other.code == AssetLibraryErrorCode::InvalidValue);
    CHECK(other.message.contains(std::format("'materials/painted.material': {} is not a material template", iconId)));
    // Nothing
    const auto missing = failureOf(missingId);
    CHECK(missing.code == AssetLibraryErrorCode::NotFound);
    CHECK(missing.message.contains(std::format("'materials/painted.material' references the asset {}, which does not exist", missingId)));
}

TEST_CASE("collectCookSet fails once on a template file it cannot parse, however many materials use it")
{
    CookProject project;
    project.writeProject();
    const auto engine = project.pak("engine");
    std::filesystem::create_directories(engine);
    std::ofstream{ engine / "pbr.template", std::ios::binary }
        << std::format(R"({{ "type": "MaterialTemplate", "id": "{:016x}", "version": 1 }})", assets::engine::pbrTemplate.value);
    auto library = project.library(engine);

    const auto cooked = walk(library, { paintedId, woodId });
    REQUIRE_FALSE(cooked);
    const auto& message = cooked.error().message;
    CAPTURE(message);
    CHECK(message.contains("(1 failure):"));
    CHECK(message.contains("'pbr.template' cannot be parsed"));
}

TEST_CASE("cookPak records the parts a model's sidecar lacks, reports them, and the next cook gives the same pak")
{
    CookProject project;
    project.writeProject();
    project.writeCube(false);
    const std::string key{ assets::SubAssetKeys::defaultMaterial };
    const auto derived = assets::deriveSubAssetId(cubeId, key);
    auto library = project.library();

    auto first = pack(library, { levelId }, project.pak("First.pak"));
    REQUIRE_MESSAGE(first, (first ? std::string{} : describe(first.error())));
    REQUIRE(first->report.sidecars.size() == 1);
    CHECK(first->report.sidecars[0].file == "models/cube.obj.meta");
    CHECK(first->report.sidecars[0].parts == std::vector{ key });
    CHECK(describe(first->report.sidecars[0]) == "Recorded new parts in the sidecar 'models/cube.obj.meta': Material/#default");
    CHECK(first->report.warnings.empty());
    REQUIRE(first->pak.write());

    // The sidecar keeps what it had and has the part with the ID a load gives it; the database has the part too
    const auto sidecar = assets::parseSidecar(project.read("models/cube.obj.meta"));
    REQUIRE(sidecar);
    CHECK(sidecar->id == cubeId);
    CHECK(sidecar->subAssets == std::map<std::string, AssetId>{ { "StaticMesh/cube/0", cubeMeshId }, { key, derived } });
    CHECK(library.store().find(assets::AssetStore::projectRoot, "models/cube.obj", key) == derived);

    // The pak has both
    {
        const auto opened = assets::PakStore::open(project.pak("First.pak"));
        REQUIRE(opened);
        const auto& store = **opened;
        CHECK(store.find(assets::AssetStore::projectRoot, "models/cube.obj", key) == derived);
        CHECK(store.sidecar(*store.find(cubeId)) == project.read("models/cube.obj.meta"));
    }

    // Nothing is left to record, for this library and for one that scans the project again
    const auto bytes = readBytes(project.pak("First.pak"));
    const auto again = pack(library, { levelId }, project.pak("Again.pak"));
    REQUIRE(again);
    CHECK(again->report.sidecars.empty());
    CHECK(cookedBytes(library, { levelId }, project.pak("Second.pak")) == bytes);
    CHECK(cookedBytes(project.library(), { levelId }, project.pak("Third.pak")) == bytes);
}

TEST_CASE("cookPak takes a reference to a part that a model it visits later records, and the next cook gives the same pak")
{
    CookProject project;
    project.writeProject();
    project.writeCube(false);
    const auto derived = assets::deriveSubAssetId(cubeId, assets::SubAssetKeys::defaultMaterial);
    // The scene names the new part, which only the next cook knows before it visits the cube, after another asset
    const auto renderer = [](std::uint64_t entity, AssetId material) {
        return entityText(entity, std::format(R"("MeshRenderer": {{ "mesh": "{:016x}", "material": "{:016x}" }})", cubeMeshId.value, material.value));
    };
    project.write("scenes/level.scene", sceneText(levelId, std::format("{}, {}", renderer(1, woodId), renderer(2, derived))));
    auto library = project.library();
    REQUIRE_FALSE(library.store().find(derived));

    const auto first = cookedBytes(library, { levelId }, project.pak("First.pak"));
    REQUIRE(library.store().find(derived));
    CHECK(cookedBytes(library, { levelId }, project.pak("Second.pak")) == first);
}

TEST_CASE("collectCookSet fails on a model with a new part whose sidecar has hand edits, and keeps the sidecar")
{
    CookProject project;
    project.writeProject();
    project.writeCube(false);
    const auto edited = "// Exported by hand\n" + project.read("models/cube.obj.meta");
    project.write("models/cube.obj.meta", edited);
    const auto derived = assets::deriveSubAssetId(cubeId, assets::SubAssetKeys::defaultMaterial);
    auto library = project.library();

    // The second walk too, though the database knows the part by then
    for (auto i = 0; i < 2; ++i)
    {
        const auto cooked = walk(library, { levelId });
        REQUIRE_FALSE(cooked);
        const auto& message = cooked.error().message;
        CAPTURE(message);
        CHECK(cooked.error().code == AssetLibraryErrorCode::ReadFailed);
        CHECK(message.contains("(1 failure)"));
        CHECK(message.contains(std::format("'models/cube.obj': its sidecar 'models/cube.obj.meta' lacks the parts \"Material/#default\": \"{}\"", derived)));
        CHECK(message.contains("differs from the written form"));
        CHECK(project.read("models/cube.obj.meta") == edited);
    }
}

TEST_CASE("collectCookSet fails on engine content with a new part, whose sidecars are never written")
{
    CookProject project;
    project.writeProject();
    project.writeCube(false);
    const auto before = project.read("models/cube.obj.meta");
    // The project's folder as the engine content
    const CookProject other;
    auto library = other.library(project.content());

    const auto cooked = walk(library, { cubeId });
    REQUIRE_FALSE(cooked);
    const auto& message = cooked.error().message;
    CAPTURE(message);
    CHECK(message.contains("'models/cube.obj': its sidecar 'models/cube.obj.meta' lacks the parts \"Material/#default\""));
    CHECK(message.contains("its folder is read-only"));
    CHECK(project.read("models/cube.obj.meta") == before);
}

TEST_CASE("collectCookSet fails on a model with a new part whose sidecar cannot be written, naming the file")
{
    CookProject project;
    project.writeProject();
    project.writeCube(false);
    auto library = project.library();
    const auto file = project.content() / "models" / "cube.obj.meta";
    constexpr auto writable = std::filesystem::perms::owner_write | std::filesystem::perms::group_write | std::filesystem::perms::others_write;
    std::filesystem::permissions(file, writable, std::filesystem::perm_options::remove);
    if (std::ofstream{ file, std::ios::binary | std::ios::app })
    {
        MESSAGE("skipped: this user (root) can write a read-only file");
        return;
    }

    const auto cooked = walk(library, { levelId });
    std::filesystem::permissions(file, writable, std::filesystem::perm_options::add); // So the project can be removed
    REQUIRE_FALSE(cooked);
    CAPTURE(cooked.error().message);
    CHECK(cooked.error().message.contains(std::format("cannot write '{}'", file.generic_string())));
}

TEST_CASE("collectCookSet visits a referenced part that left its model's sidecar after the scan")
{
    CookProject project;
    project.writeProject();
    const auto cube = readBytes(paths::content() / "cube.obj");
    project.writeForeign("models/cube.obj", cube, "model", cubeId, { { "StaticMesh/cube/0", cubeMeshId }, { "StaticMesh/gone/0", missingId } });
    auto library = project.library();
    project.writeCube(false); // Without the part 'gone', and still without the default material the walk records

    const auto cooked = walk(library, { missingId, cubeMeshId });
    REQUIRE_MESSAGE(cooked, (cooked ? std::string{} : describe(cooked.error())));
    CHECK_FALSE(library.store().find(missingId)); // Recording the default material read the sidecar again
}

TEST_CASE("A cook that fails names the sidecars it wrote all the same")
{
    CookProject project;
    project.writeProject();
    project.writeCube(false);
    project.write("materials/painted.material", materialText(paintedId, missingId));
    auto library = project.library();

    const auto cooked = pack(library, { levelId }, project.pak("Game.pak"));
    REQUIRE_FALSE(cooked);
    CHECK(cooked.error().message.contains("(1 failure)"));
    CHECK(cooked.error().message.ends_with("\nRecorded new parts in the sidecar 'models/cube.obj.meta': Material/#default"));
}

TEST_CASE("collectCookSet fails on a scene file it cannot parse")
{
    CookProject project;
    project.writeProject();
    project.write("prefabs/prop.scene", sceneText(propId, entityText(1, R"("Unknown": {})")));
    auto library = project.library();

    const auto cooked = walk(library, { levelId });
    REQUIRE_FALSE(cooked);
    CHECK(cooked.error().code == AssetLibraryErrorCode::ReadFailed);
    CHECK(cooked.error().message.contains("'prefabs/prop.scene' cannot be parsed"));
}

TEST_CASE("cookRoots takes every scene file, the engine content and the paths cook.include names")
{
    CookProject project;
    project.writeProject();
    auto library = project.library();

    const std::vector<std::string> include{ "textures/unused.png", "extra/" };
    const auto roots = cookRoots(library, include, {});
    REQUIRE_MESSAGE(roots, (roots ? std::string{} : describe(roots.error())));
    CHECK(std::ranges::is_sorted(*roots));
    CHECK(has(*roots, levelId));
    CHECK(has(*roots, propId));
    CHECK(has(*roots, unusedId)); // A file
    CHECK(has(*roots, extraId));  // A folder
    CHECK(has(*roots, assets::engine::checker));
    CHECK(has(*roots, assets::engine::defaultFont));
    CHECK_FALSE(has(*roots, paintedId));
    CHECK_FALSE(has(*roots, frameId));

    // What the roots reach comes along
    const auto cooked = collectCookSet(library, cookTypes(), *roots);
    REQUIRE_MESSAGE(cooked, (cooked ? std::string{} : describe(cooked.error())));
    CHECK(has(*cooked, paintedId));
    CHECK_FALSE(has(*cooked, woodId));
}

TEST_CASE("cookRoots takes the engine's shapes but not its editor folder, whose sky comes only with a scene that names it")
{
    CookProject project;
    project.writeProject();
    const auto without = cookProject(project, {}, {});
    CHECK(has(without.roots, assets::engine::sphere));
    CHECK(has(without.roots, assets::engine::plane));
    CHECK_FALSE(has(without.roots, assets::engine::previewSky));
    CHECK(has(without.assets, assets::engine::sphere));
    CHECK(has(without.assets, assets::engine::plane));
    CHECK_FALSE(has(without.assets, assets::engine::previewSky));

    project.write("scenes/sky.scene", sceneText(AssetId{ 0xe1 }, entityText(1, std::format(R"("Sky": {{ "environment": "{:016x}" }})", assets::engine::previewSky.value))));
    const auto with = cookProject(project, {}, {});
    CHECK_FALSE(has(with.roots, assets::engine::previewSky));
    CHECK(has(with.assets, assets::engine::previewSky));
    CHECK(with.warnings.empty());
}

TEST_CASE("cookRoots fails on a cook.include path that names no asset")
{
    CookProject project;
    project.writeProject();
    const auto library = project.library();

    const std::vector<std::string> include{ "textures/icon.png", "nowhere/", "textures/gone.png" };
    const auto roots = cookRoots(library, include, {});
    REQUIRE_FALSE(roots);
    CHECK(roots.error().code == AssetLibraryErrorCode::NotFound);
    CHECK(roots.error().message.contains("'nowhere/'"));
    CHECK(roots.error().message.contains("'textures/gone.png'"));
}

TEST_CASE("cook.exclude keeps a scene out of the pak with what only it reaches")
{
    CookProject project;
    project.writeProject();
    const auto cook = cookProject(project, {}, { "scenes/level.scene" });
    CHECK_FALSE(has(cook.roots, levelId));
    CHECK(has(cook.roots, propId));
    CHECK(has(cook.roots, assets::engine::checker));
    CHECK_FALSE(has(cook.assets, levelId));
    CHECK_FALSE(has(cook.assets, paintedId));
    CHECK(has(cook.assets, triMeshId));
    CHECK(cook.warnings.empty());
}

TEST_CASE("cook.exclude keeps a folder out of the pak, but not a file in it that cook.include names")
{
    CookProject project;
    project.writeProject();
    project.write("scenes/test/first.scene", sceneText(AssetId{ 0xe1 }, ""));
    project.write("scenes/test/second.scene", sceneText(AssetId{ 0xe2 }, ""));
    project.write("scenes/tests.scene", sceneText(AssetId{ 0xe3 }, ""));
    for (const std::string folder : { "scenes/test", "scenes/test/" })
    {
        CAPTURE(folder);
        const auto cook = cookProject(project, { "scenes/test/second.scene" }, { folder });
        CHECK_FALSE(has(cook.assets, AssetId{ 0xe1 }));
        CHECK(has(cook.assets, AssetId{ 0xe2 }));
        CHECK(has(cook.assets, AssetId{ 0xe3 })); // Its name only starts like the folder's
        CHECK(cook.warnings.empty());
    }
}

TEST_CASE("cook.exclude keeps files out of a folder that cook.include names")
{
    CookProject project;
    project.writeProject();
    const auto file = cookProject(project, { "textures/" }, { "textures/unused.png" });
    CHECK_FALSE(has(file.assets, unusedId));
    CHECK(has(file.roots, frameId));
    // Also when the included folder is inside the excluded one
    const auto folder = cookProject(project, { "extra/" }, { "extra" });
    CHECK_FALSE(has(folder.assets, extraId));
}

TEST_CASE("An excluded asset that the game still reaches is cooked with a warning that names both files, once per file")
{
    CookProject project;
    project.writeProject();
    const auto cook = cookProject(project, {}, { "prefabs/", "models/" });
    CHECK_FALSE(has(cook.roots, propId));
    CHECK(has(cook.assets, propId));
    CHECK(has(cook.assets, cubeId));
    CHECK(has(cook.assets, triImageId));
    auto warnings = cook.warnings;
    std::ranges::sort(warnings);
    CHECK(warnings == std::vector<std::string>{
                          "'models/cube.obj' is in cook.exclude but cooked all the same: 'scenes/level.scene' references it",
                          "'models/tri.gltf' is in cook.exclude but cooked all the same: 'prefabs/prop.scene' references it",
                          "'models/tri.png' is in cook.exclude but cooked all the same: 'models/tri.gltf' references it",
                          "'prefabs/prop.scene' is in cook.exclude but cooked all the same: 'scenes/level.scene' references it",
                      });

    // A file that cook.include names is no surprise, however else the game reaches it
    const auto included = cookProject(project, { "models/cube.obj" }, { "models" });
    CHECK(std::ranges::none_of(included.warnings, [](const std::string& warning) { return warning.starts_with("'models/cube.obj'"); }));
}

TEST_CASE("cookRoots fails on a cook.exclude path that names no asset of the project")
{
    CookProject project;
    project.writeProject();
    const auto library = project.library();
    REQUIRE(library.store().find(assets::AssetStore::engineRoot, "cube.obj"));

    const std::vector<std::string> include{ "textures/gone.png" };
    const std::vector<std::string> exclude{ "scenes/", "scenes/old.scene", "nowhere/", "cube.obj" };
    const auto roots = cookRoots(library, include, exclude);
    REQUIRE_FALSE(roots);
    CHECK(roots.error().code == AssetLibraryErrorCode::NotFound);
    const auto& message = roots.error().message;
    CAPTURE(message);
    CHECK(message.contains("(4 failures)"));
    CHECK(message.contains("'textures/gone.png'"));
    CHECK(message.contains("'scenes/old.scene'"));
    CHECK(message.contains("'nowhere/'"));
    CHECK(message.contains("'cube.obj'"));
}

TEST_CASE("cookPak packs what collectCookSet takes so that a PakStore reads them back, and the same assets give the same bytes")
{
    CookProject project;
    project.writeProject();
    auto library = project.library();
    const auto cooked = walk(library, { levelId });
    REQUIRE_MESSAGE(cooked, (cooked ? std::string{} : describe(cooked.error())));

    const auto path = project.pak("Game.pak");
    const auto bytes = cookedBytes(library, { levelId }, path);
    CHECK(cookedBytes(library, { levelId }, project.pak("Again.pak")) == bytes);

    {
        auto opened = assets::PakStore::open(path);
        REQUIRE_MESSAGE(opened, (opened ? std::string{} : assets::describe(opened.error())));
        const auto& store = **opened;
        CHECK(std::ranges::equal(store.entries(), *cooked, {}, &assets::AssetEntry::id));
        CHECK(store.find(assets::AssetStore::projectRoot, "scenes/level.scene") == levelId);
        CHECK(store.find(assets::AssetStore::projectRoot, "models/cube.obj", "StaticMesh/cube/0") == cubeMeshId);
        const auto model = store.loadModel(*store.find(triId), nullptr);
        REQUIRE(model);
        CHECK(model->model.meshes.size() == 1);
        CHECK(store.loadTexture(*store.find(triImageId), { .name = "tri.png" }));
        CHECK(store.loadAudio(*store.find(toneId)));
        const auto scene = store.read(*store.find(levelId));
        REQUIRE(scene);
        CHECK(scene->contains("Holder"));
        CHECK(store.sidecar(*store.find(cubeId)).has_value());
    }
}

TEST_CASE("cookPak packs a model from the load that imported it, with the bytes a cook from the import cache gives")
{
    CookProject project;
    project.writeProject();
    project.writeForeign("models/tri.gltf", embeddedTriGltf(), "model", triId,
        { { "StaticMesh/tri/0", triMeshId }, { "Material/m", triMaterialId }, { "Texture/paint", triEmbeddedId } });

    core::JobSystem jobs{ { .threads = 2 } };
    const auto decodes = assets::detail::decodedImageCount();
    const auto imported = cookedBytes(project.library(&jobs), { triId }, project.pak("Imported.pak"));
    // The pixels the import decoded made the texture too
    CHECK(assets::detail::decodedImageCount() - decodes == 1);

    const auto cached = cookedBytes(project.library(), { triId }, project.pak("Cached.pak"));
    CHECK(assets::detail::decodedImageCount() - decodes == 1);
    CHECK(imported == cached);
}

TEST_CASE("A clip loaded from a cooked pak has the markers of its model's sidecar")
{
    CookProject project;
    const std::vector<assets::ClipMarker> markers{ { .name = "Step", .time = 0.5f }, { .name = "Step", .time = 1.5f } };
    assets::Sidecar sidecar;
    sidecar.id = animatedId;
    sidecar.importer = "model";
    sidecar.subAssets.emplace("AnimationClip/walk", walkId);
    sidecar.partMarkers.emplace("AnimationClip/walk", markers);
    project.write("models/animated.gltf", animatedGltf);
    project.write("models/animated.gltf.meta", assets::writeSidecar(sidecar));
    const auto path = project.pak("Game.pak");
    (void)cookedBytes(project.library(), { walkId }, path);

    auto store = assets::PakStore::open(path);
    REQUIRE_MESSAGE(store, (store ? std::string{} : assets::describe(store.error())));
    auto library = AssetLibrary::create(std::move(*store), cookTypes());
    REQUIRE_MESSAGE(library, (library ? std::string{} : describe(library.error())));
    const auto clip = library->load<assets::AnimationClip>(walkId);
    REQUIRE_MESSAGE(clip.state() == assets::AssetState::Ready, clip.slot()->message);
    CHECK(clip->markers == markers);
}

TEST_CASE("A cook that changes nothing leaves the pak's write time alone, and one that does replaces the pak")
{
    CookProject project;
    project.writeProject();
    const auto path = project.pak("Game.pak");
    const auto bytes = cookedBytes(project.library(), { levelId }, path);
    const auto old = std::filesystem::last_write_time(path) - std::chrono::hours{ 1 };
    std::filesystem::last_write_time(path, old);

    CHECK(cookedBytes(project.library(), { levelId }, path) == bytes);
    CHECK(std::filesystem::last_write_time(path) == old);
    CHECK(temporaryFiles(path).empty());

    project.write("materials/painted.material", materialText(paintedId, frameId));
    CHECK(cookedBytes(project.library(), { levelId }, path) != bytes);
    CHECK(std::filesystem::last_write_time(path) != old);
    CHECK(temporaryFiles(path).empty());
}

TEST_CASE("A cook that fails leaves the old pak and no temporary file")
{
    CookProject project;
    project.writeProject();
    const auto path = project.pak("Game.pak");
    const auto bytes = cookedBytes(project.library(), { levelId }, path);
    project.write("materials/painted.material", materialText(paintedId, missingId));

    CHECK_FALSE(pack(project.library(), { levelId }, path));
    CHECK(temporaryFiles(path).empty());
    CHECK(readBytes(path) == bytes);
}

TEST_CASE("cookPak names the pak's file it cannot write")
{
    CookProject project;
    project.writeProject();
    const auto pak = pack(project.library(), { levelId }, project.pak("missing") / "Game.pak");
    REQUIRE_FALSE(pak);
    CHECK(pak.error().code == AssetLibraryErrorCode::ReadFailed);
    CHECK(describe(pak.error()).contains("missing/Game.pak.blobs.tmp"));
}

TEST_CASE("cookPak reports the walk's failures and the packing's in one error, each asset's once")
{
    CookProject project;
    project.writeProject();
    project.write("materials/painted.material", materialText(paintedId, missingId)); // The walk fails: no such texture
    project.write("textures/icon.png", "no image");                                  // The packing fails: it cannot be decoded
    project.write("models/tri.gltf", "no glTF");                                     // Neither can go on without the model
    auto library = project.library();
    project.remove("sounds/tone.wav"); // The packing fails: nothing to read
    project.remove("ui/hud.ui");       // The walk cannot read it, so there is nothing to pack

    const auto pak = pack(library, { levelId, hudId }, project.pak("Game.pak"));
    REQUIRE_FALSE(pak);
    const auto& message = pak.error().message;
    CAPTURE(message);
    CHECK(message.starts_with("The cook cannot pack the game's assets (5 failures):"));
    CHECK(message.contains(std::format("'materials/painted.material' references the asset {}", missingId)));
    CHECK(message.contains("'textures/icon.png' cannot be cooked"));
    CHECK(message.contains("'models/tri.gltf' cannot be imported"));
    CHECK(message.contains("'sounds/tone.wav' cannot be cooked"));
    CHECK(message.contains("'ui/hud.ui' cannot be read"));
}
