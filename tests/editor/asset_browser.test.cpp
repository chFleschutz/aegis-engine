#include <doctest/doctest.h>

import std;
import aegis.editor.core;
import aegis.math;

namespace math = aegis::math;

namespace
{
using aegis::editor::acceptsAsset;
using aegis::editor::assetDisplayName;
using aegis::editor::AssetEditorKind;
using aegis::editor::assetEditorKind;
using aegis::editor::AssetFilter;
using aegis::editor::AssetItem;
using aegis::editor::AssetKind;
using aegis::editor::assetKind;
using aegis::editor::assetPartName;
using aegis::editor::AssetRoot;
using aegis::editor::AssetRow;
using aegis::editor::AssetTree;
using aegis::editor::canInstantiate;
using aegis::editor::dropPoint;
using aegis::editor::makeAssetPayload;
using aegis::editor::Ray;

constexpr std::size_t project = 0;
constexpr std::size_t engine = 1;

// A project with a model (a scene with mesh, material and texture parts), a scene, a texture in a subfolder, and
// the engine content's checker texture.
auto sampleTree() -> AssetTree
{
    std::vector<AssetItem> items{
        { .id = 1, .root = project, .path = "models/helmet.gltf", .type = "Scene" },
        { .id = 2, .root = project, .path = "models/helmet.gltf", .key = "StaticMesh/Helmet/0", .type = "StaticMesh" },
        { .id = 3, .root = project, .path = "models/helmet.gltf", .key = "Material/Visor", .type = "Material" },
        { .id = 4, .root = project, .path = "models/helmet.gltf", .key = "Texture/albedo", .type = "Texture" },
        { .id = 5, .root = project, .path = "scenes/simple.scene", .type = "Scene" },
        { .id = 6, .root = project, .path = "models/textures/Brick.png", .type = "Texture" },
        { .id = 7, .root = engine, .path = "textures/checker.png", .type = "Texture" },
        { .id = 8, .root = project, .path = "readme.material", .type = "Material" },
    };
    return AssetTree::build(std::move(items), { AssetRoot{ .name = "Project" }, AssetRoot{ .name = "Engine", .readOnly = true } });
}

// The names of a folder's subfolders.
auto folderNames(const AssetTree& tree, std::size_t folder) -> std::vector<std::string>
{
    std::vector<std::string> names;
    for (const auto child : tree.folders()[folder].folders)
        names.push_back(tree.folders()[child].name);
    return names;
}

// The file rows' file paths.
auto rowPaths(const AssetTree& tree, const std::vector<AssetRow>& rows) -> std::vector<std::string>
{
    std::vector<std::string> paths;
    for (const auto& row : rows)
    {
        if (!row.folder)
            paths.push_back(tree.files()[row.file].path);
    }
    return paths;
}

// The folder rows' folder names.
auto rowFolders(const AssetTree& tree, const std::vector<AssetRow>& rows) -> std::vector<std::string>
{
    std::vector<std::string> names;
    for (const auto& row : rows)
    {
        if (row.folder)
            names.push_back(tree.folders()[*row.folder].name);
    }
    return names;
}

// The IDs of a row's parts.
auto partIds(const AssetTree& tree, const AssetRow& row) -> std::vector<std::uint64_t>
{
    std::vector<std::uint64_t> ids;
    for (const auto part : row.parts)
        ids.push_back(tree.items()[part].id);
    return ids;
}
}

TEST_SUITE("editor::assetPartName")
{
    TEST_CASE("a part's name is its key without its type")
    {
        CHECK(assetPartName("StaticMesh/Helmet/0", "StaticMesh") == std::string_view{ "Helmet/0" });
        CHECK(assetPartName("StaticMesh/#0/10", "StaticMesh") == std::string_view{ "#0/10" });
    }

    TEST_CASE("a key without its type's prefix is the name")
    {
        CHECK(assetPartName("StaticMeshes/0", "StaticMesh") == std::string_view{ "StaticMeshes/0" });
        CHECK(assetPartName("StaticMesh", "StaticMesh") == std::string_view{ "StaticMesh" });
    }
}

TEST_SUITE("editor::assetDisplayName")
{
    TEST_CASE("names a file's main asset by the file without its folder and extension")
    {
        CHECK(assetDisplayName("materials/brushed_metal.material", "", "Material") == "brushed_metal");
        CHECK(assetDisplayName("environments/Autumn.Sky.hdr", "", "Environment") == "Autumn.Sky");
        CHECK(assetDisplayName("LICENSE", "", "Other") == "LICENSE");
        CHECK(assetDisplayName("models/.hidden", "", "Other") == ".hidden");
    }

    TEST_CASE("names a part by its key without the type prefix")
    {
        CHECK(assetDisplayName("models/helmet.gltf", "StaticMesh/Helmet/0", "StaticMesh") == "Helmet/0");
        CHECK(assetDisplayName("models/helmet.gltf", "Material/Visor", "Material") == "Visor");
    }

    TEST_CASE("names an unnamed part after its file")
    {
        CHECK(assetDisplayName("models/sponza/Sponza.gltf", "StaticMesh/#0/12", "StaticMesh") == "Sponza #0/12");
        CHECK(assetDisplayName("models/sponza/Sponza.gltf", "Material/#default", "Material") == "Sponza #default");
    }
}

TEST_SUITE("editor::AssetTree")
{
    TEST_CASE("has one root folder per root and the folders of the paths below them")
    {
        const auto tree = sampleTree();
        CHECK(tree.folders()[tree.rootFolder(project)].name == "Project");
        CHECK(tree.folders()[tree.rootFolder(engine)].name == "Engine");
        CHECK(folderNames(tree, tree.rootFolder(project)) == std::vector<std::string>{ "models", "scenes" });
        CHECK(folderNames(tree, tree.rootFolder(engine)) == std::vector<std::string>{ "textures" });

        const auto models = tree.findFolder(project, "models");
        REQUIRE(models);
        CHECK(folderNames(tree, *models) == std::vector<std::string>{ "textures" });
        const auto textures = tree.findFolder(project, "models/textures");
        REQUIRE(textures);
        CHECK(tree.folders()[*textures].parent == models);
        CHECK_FALSE(tree.findFolder(engine, "models"));
    }

    TEST_CASE("groups a file's parts under its main asset, sorted by key")
    {
        const auto tree = sampleTree();
        const auto rows = tree.rows(*tree.findFolder(project, "models"), {});
        REQUIRE(rows.size() == 2); // The textures folder, then the file
        const auto& row = rows[1];
        const auto& file = tree.files()[row.file];
        CHECK(file.name == "helmet.gltf");
        REQUIRE(file.main);
        CHECK(tree.items()[*file.main].id == 1);
        CHECK(row.mainMatches);
        CHECK(partIds(tree, row) == std::vector<std::uint64_t>{ 3, 2, 4 }); // Material, StaticMesh, Texture
    }

    TEST_CASE("lists only the folder's own files without a filter")
    {
        const auto tree = sampleTree();
        CHECK(rowPaths(tree, tree.rows(tree.rootFolder(project), {})) == std::vector<std::string>{ "readme.material" });
        CHECK(rowPaths(tree, tree.rows(*tree.findFolder(project, "models"), {})) == std::vector<std::string>{ "models/helmet.gltf" });
    }

    TEST_CASE("lists the subfolders before the files without a filter")
    {
        const auto tree = sampleTree();
        const auto rows = tree.rows(tree.rootFolder(project), {});
        REQUIRE(rows.size() == 3);
        CHECK(rowFolders(tree, rows) == std::vector<std::string>{ "models", "scenes" });
        CHECK(rows[0].folder);
        CHECK(rows[1].folder);
        CHECK_FALSE(rows[2].folder);
        CHECK(tree.folders()[*rows[1].folder].path == "scenes");
    }

    TEST_CASE("a folder with only folders lists just them")
    {
        const auto tree = sampleTree();
        const auto rows = tree.rows(*tree.findFolder(project, "models"), {});
        CHECK(rowFolders(tree, rows) == std::vector<std::string>{ "textures" });
        CHECK(rowPaths(tree, rows) == std::vector<std::string>{ "models/helmet.gltf" });
        CHECK(tree.rows(tree.rootFolder(engine), {}).size() == 1);
        CHECK(tree.rows(*tree.findFolder(project, "models/textures"), {}).size() == 1);
    }

    TEST_CASE("lists the types of its items once each, sorted")
    {
        CHECK(sampleTree().types() == std::vector<std::string>{ "Material", "Scene", "StaticMesh", "Texture" });
    }

    TEST_CASE("locates an asset by its folder, its file and the part it is")
    {
        const auto tree = sampleTree();
        const auto texture = tree.locate(6);
        REQUIRE(texture);
        CHECK(tree.folders()[texture->folder].path == "models/textures");
        CHECK(tree.files()[texture->file].path == "models/textures/Brick.png");
        CHECK_FALSE(texture->part);

        const auto part = tree.locate(3);
        REQUIRE(part);
        CHECK(tree.folders()[part->folder].path == "models");
        CHECK(tree.files()[part->file].path == "models/helmet.gltf");
        REQUIRE(part->part);
        CHECK(tree.items()[*part->part].id == 3);

        const auto engineTexture = tree.locate(7);
        REQUIRE(engineTexture);
        CHECK(tree.folders()[engineTexture->folder].root == engine);
        const auto top = tree.locate(8);
        REQUIRE(top);
        CHECK(top->folder == tree.rootFolder(project)); // A file at the root is in the root folder
        CHECK_FALSE(tree.locate(99));
    }

    TEST_CASE("a file whose main asset is missing still lists its parts")
    {
        const auto tree = AssetTree::build({ AssetItem{ .id = 9, .path = "a.gltf", .key = "Texture/x", .type = "Texture" } }, { AssetRoot{ .name = "Project" } });
        const auto rows = tree.rows(tree.rootFolder(project), {});
        REQUIRE(rows.size() == 1);
        CHECK_FALSE(rows[0].mainMatches);
        CHECK(partIds(tree, rows[0]) == std::vector<std::uint64_t>{ 9 });
    }
}

TEST_SUITE("editor::AssetFilter")
{
    TEST_CASE("a type filter searches the subfolders and keeps the parts of that type")
    {
        const auto tree = sampleTree();
        const auto rows = tree.rows(tree.rootFolder(project), AssetFilter{ .type = "Texture" });
        CHECK(rowPaths(tree, rows) == std::vector<std::string>{ "models/helmet.gltf", "models/textures/Brick.png" });
        CHECK(rowFolders(tree, rows).empty());
        CHECK_FALSE(rows[0].mainMatches); // The model is a Scene
        CHECK(partIds(tree, rows[0]) == std::vector<std::uint64_t>{ 4 });
        CHECK(rows[1].mainMatches);
    }

    TEST_CASE("a search matches file names and keys, ignoring case")
    {
        const auto tree = sampleTree();
        const auto byName = tree.rows(tree.rootFolder(project), AssetFilter{ .search = "BRICK" });
        CHECK(rowPaths(tree, byName) == std::vector<std::string>{ "models/textures/Brick.png" });

        const auto byKey = tree.rows(tree.rootFolder(project), AssetFilter{ .search = "visor" });
        REQUIRE(byKey.size() == 1);
        CHECK_FALSE(byKey[0].mainMatches);
        CHECK(partIds(tree, byKey[0]) == std::vector<std::uint64_t>{ 3 });
    }

    TEST_CASE("a file name match keeps the file's parts")
    {
        const auto tree = sampleTree();
        const auto rows = tree.rows(tree.rootFolder(project), AssetFilter{ .search = "helmet" });
        REQUIRE(rows.size() == 1);
        CHECK(rows[0].mainMatches);
        CHECK(rows[0].parts.size() == 3);
    }

    TEST_CASE("the search and the type both have to match")
    {
        const auto tree = sampleTree();
        CHECK(tree.rows(tree.rootFolder(project), AssetFilter{ .search = "brick", .type = "Scene" }).empty());
        CHECK(tree.rows(tree.rootFolder(engine), AssetFilter{ .search = "checker", .type = "Texture" }).size() == 1);
    }
}

TEST_SUITE("editor::AssetPayload")
{
    TEST_CASE("a slot accepts only an asset of its type")
    {
        const auto texture = makeAssetPayload(4, "Texture");
        CHECK(texture.assetType() == "Texture");
        CHECK(acceptsAsset("Texture", texture));
        CHECK_FALSE(acceptsAsset("StaticMesh", texture));
        CHECK_FALSE(acceptsAsset("", texture));
        CHECK_FALSE(acceptsAsset("Texture", makeAssetPayload(0, "Texture")));
    }

    TEST_CASE("only a scene can be instantiated")
    {
        CHECK(canInstantiate(makeAssetPayload(1, "Scene")));
        CHECK_FALSE(canInstantiate(makeAssetPayload(4, "Texture")));
        CHECK_FALSE(canInstantiate(makeAssetPayload(0, "Scene")));
    }

    TEST_CASE("cuts a long type name to fit and keeps it terminated")
    {
        const std::string longType(100, 'x');
        const auto payload = makeAssetPayload(1, longType);
        CHECK(payload.assetType().size() == payload.type.size() - 1);
        CHECK(payload.type.back() == '\0');
    }
}

TEST_SUITE("editor::dropPoint")
{
    TEST_CASE("is where the ray meets the ground")
    {
        const Ray down{ .origin = { 1.0f, 2.0f, 10.0f }, .direction = math::normalize(math::Float3{ 0.0f, 1.0f, -1.0f }) };
        const auto point = dropPoint(down, 100.0f, 5.0f);
        CHECK(point.x == doctest::Approx(1.0f));
        CHECK(point.y == doctest::Approx(12.0f));
        CHECK(point.z == doctest::Approx(0.0f));
    }

    TEST_CASE("falls back to a distance along the ray when the ground is behind, parallel or too far")
    {
        const Ray up{ .origin = { 0.0f, 0.0f, 1.0f }, .direction = { 0.0f, 0.0f, 1.0f } };
        CHECK(dropPoint(up, 100.0f, 5.0f).z == doctest::Approx(6.0f));
        const Ray level{ .origin = { 0.0f, 0.0f, 1.0f }, .direction = { 1.0f, 0.0f, 0.0f } };
        CHECK(dropPoint(level, 100.0f, 5.0f).x == doctest::Approx(5.0f));
        const Ray far{ .origin = { 0.0f, 0.0f, 1000.0f }, .direction = { 0.0f, 0.0f, -1.0f } };
        CHECK(dropPoint(far, 100.0f, 5.0f).z == doctest::Approx(995.0f));
    }
}

TEST_SUITE("editor::assetEditorKind")
{
    TEST_CASE("a material file opens in the material editor")
    {
        CHECK(assetEditorKind("Material", "", "materials/red.material") == AssetEditorKind::Material);
    }

    TEST_CASE("a model's own material opens in no asset editor")
    {
        CHECK_FALSE(assetEditorKind("Material", "Material/Helmet", "models/helmet.gltf").has_value());
    }

    TEST_CASE("a model's skeleton opens in the skeleton editor")
    {
        CHECK(assetEditorKind("Skeleton", "Skeleton/#0", "models/fox.gltf") == AssetEditorKind::Skeleton);
    }

    TEST_CASE("a skeleton that is no part of a model opens in no asset editor")
    {
        CHECK_FALSE(assetEditorKind("Skeleton", "", "models/fox.gltf").has_value());
    }

    TEST_CASE("a model file opens in the model editor")
    {
        CHECK(assetEditorKind("Scene", "", "models/helmet.gltf") == AssetEditorKind::Model);
        CHECK(assetEditorKind("Scene", "", "models/basic/cube.obj") == AssetEditorKind::Model);
    }

    TEST_CASE("a scene file, whose type a model file has too, opens in no asset editor")
    {
        CHECK_FALSE(assetEditorKind("Scene", "", "scenes/smoke.scene").has_value());
    }

    TEST_CASE("a model's mesh opens in the mesh editor")
    {
        CHECK(assetEditorKind("StaticMesh", "StaticMesh/Helmet/0", "models/helmet.gltf") == AssetEditorKind::Mesh);
    }

    TEST_CASE("a scene that is a part and a mesh that is a file open in no asset editor")
    {
        CHECK_FALSE(assetEditorKind("Scene", "Scene/#0", "models/helmet.gltf").has_value());
        CHECK_FALSE(assetEditorKind("StaticMesh", "", "models/helmet.gltf").has_value());
    }

    TEST_CASE("a UI document opens in the UI document editor")
    {
        CHECK(assetEditorKind("UiDocument", "", "ui/hud.ui") == AssetEditorKind::UiDocument);
        CHECK_FALSE(assetEditorKind("UiDocument", "Part/#0", "ui/hud.ui").has_value());
    }

    TEST_CASE("a texture file and a model's embedded texture open in the texture editor")
    {
        CHECK(assetEditorKind("Texture", "", "materials/textures/painting.png") == AssetEditorKind::Texture);
        CHECK(assetEditorKind("Texture", "Texture/Helmet_albedo", "models/helmet.gltf") == AssetEditorKind::Texture);
    }

    TEST_CASE("any other type opens in no asset editor")
    {
        for (const char* type : { "material", "" })
        {
            CHECK_FALSE(assetEditorKind(type, "", "models/helmet.gltf").has_value());
            CHECK_FALSE(assetEditorKind(type, "Part/#0", "models/helmet.gltf").has_value());
        }
    }
}

TEST_SUITE("editor::assetKind")
{
    TEST_CASE("each asset type has its kind")
    {
        CHECK(assetKind("StaticMesh", "models/helmet.gltf") == AssetKind::StaticMesh);
        CHECK(assetKind("Material", "models/helmet.gltf") == AssetKind::Material);
        CHECK(assetKind("Texture", "textures/checker.png") == AssetKind::Texture);
        CHECK(assetKind("Environment", "sky/studio.hdr") == AssetKind::Environment);
    }

    TEST_CASE("a scene from a scene file is a scene, from any other file a model")
    {
        CHECK(assetKind("Scene", "scenes/simple.scene") == AssetKind::Scene);
        CHECK(assetKind("Scene", "models/helmet.gltf") == AssetKind::Model);
        CHECK(assetKind("Scene", "models/cube.obj") == AssetKind::Model);
    }

    TEST_CASE("any other type is other")
    {
        CHECK(assetKind("Shader", "shaders/lit.slang") == AssetKind::Other);
        CHECK(assetKind("", "readme.txt") == AssetKind::Other);
    }
}
