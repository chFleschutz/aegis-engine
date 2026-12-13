#include <doctest/doctest.h>

import std;
import aegis.asset_library;
import aegis.assets;

namespace
{
using aegis::assets::SubAssetKeys;
using aegis::detail::modelPartKeys;
using aegis::detail::modelShape;
using aegis::detail::ModelShape;
using Strings = std::vector<std::string>;

auto mesh(std::string name, std::vector<bool> fileMaterial) -> ModelShape::Mesh
{
    return { .name = std::move(name), .fileMaterial = std::move(fileMaterial) };
}
}

TEST_SUITE("detail::modelShape")
{
    TEST_CASE("names the materials and marks each primitive that names one of them")
    {
        aegis::assets::ModelData model;
        model.materials.push_back({ .name = "Body" });
        model.materials.push_back({ .name = "Glass" });
        auto& helmet = model.meshes.emplace_back(aegis::assets::ModelMesh{ .name = "Helmet", .primitives = {} });
        helmet.primitives.push_back({ .mesh = {}, .material = 1u });
        helmet.primitives.push_back({ .mesh = {}, .material = std::nullopt });
        model.meshes.push_back({ .name = "Visor", .primitives = { { .mesh = {}, .material = 0u } } });

        const auto shape = modelShape(model);
        CHECK(shape.materials == Strings{ "Body", "Glass" });
        REQUIRE(shape.meshes.size() == 2);
        CHECK(shape.meshes[0].name == "Helmet");
        CHECK(shape.meshes[0].fileMaterial == std::vector<bool>{ true, false });
        CHECK(shape.meshes[1].name == "Visor");
        CHECK(shape.meshes[1].fileMaterial == std::vector<bool>{ true });
        CHECK(shape.skeletons.empty());
    }

    TEST_CASE("names the animation clips in order")
    {
        aegis::assets::ModelData model;
        model.animations.push_back({ .name = "Walk", .duration = 1.0f, .channels = {} });
        model.animations.push_back({ .name = "", .duration = 0.0f, .channels = {} });
        CHECK(modelShape(model).clips == Strings{ "Walk", "" });
    }

    TEST_CASE("names the skeletons in order")
    {
        aegis::assets::ModelData model;
        model.skeletons.push_back({ .name = "Body", .joints = {} });
        model.skeletons.push_back({ .name = "", .joints = {} });
        CHECK(modelShape(model).skeletons == Strings{ "Body", "" });
    }
}

TEST_SUITE("detail::modelPartKeys")
{
    TEST_CASE("names the materials and each primitive of each mesh")
    {
        ModelShape shape;
        shape.materials = { "Body", "Glass" };
        shape.meshes = { mesh("Helmet", { true, true }), mesh("Visor", { true }) };
        SubAssetKeys keys;
        const auto parts = modelPartKeys({}, shape, keys);
        REQUIRE(parts);
        CHECK(parts->textures.empty());
        CHECK(parts->materials == Strings{ "Material/Body", "Material/Glass" });
        REQUIRE(parts->meshes.size() == 2);
        CHECK(parts->meshes[0] == Strings{ "StaticMesh/Helmet/0", "StaticMesh/Helmet/1" });
        CHECK(parts->meshes[1] == Strings{ "StaticMesh/Visor/0" });
        CHECK_FALSE(parts->defaultMaterial);
    }

    TEST_CASE("adds the default material once if a primitive has no material of the file")
    {
        ModelShape shape;
        shape.materials = { "Body" };
        shape.meshes = { mesh("A", { true, false }), mesh("B", { false }) };
        SubAssetKeys keys;
        const auto parts = modelPartKeys({}, shape, keys);
        REQUIRE(parts);
        CHECK(parts->defaultMaterial == std::string{ SubAssetKeys::defaultMaterial });
        CHECK(parts->materials == Strings{ "Material/Body" });
    }

    TEST_CASE("names each skeleton after the meshes, unnamed ones by their position")
    {
        ModelShape shape;
        shape.meshes = { mesh("Body", { true }) };
        shape.skeletons = { "Rig", "", "Rig" };
        SubAssetKeys keys;
        const auto parts = modelPartKeys({}, shape, keys);
        REQUIRE(parts);
        REQUIRE(parts->skeletons.size() == 3);
        CHECK(parts->skeletons[0] == "Skeleton/Rig");
        CHECK(parts->skeletons[1] == "Skeleton/#1");
        CHECK(parts->skeletons[2] == "Skeleton/Rig#1");
        CHECK(parts->meshes[0] == Strings{ "StaticMesh/Body/0" });
    }

    TEST_CASE("names each animation clip after the skeletons, unnamed ones by their position")
    {
        ModelShape shape;
        shape.skeletons = { "Rig" };
        shape.clips = { "Walk", "", "Walk" };
        SubAssetKeys keys;
        const auto parts = modelPartKeys({}, shape, keys);
        REQUIRE(parts);
        CHECK(parts->skeletons == Strings{ "Skeleton/Rig" });
        CHECK(parts->clips == Strings{ "AnimationClip/Walk", "AnimationClip/#1", "AnimationClip/Walk#1" });
    }

    TEST_CASE("keeps the embedded images' keys that are not empty, in order")
    {
        const Strings imageKeys{ "Texture/albedo", "", "Texture/normal" };
        SubAssetKeys keys;
        const auto parts = modelPartKeys(imageKeys, ModelShape{}, keys);
        REQUIRE(parts);
        CHECK(parts->textures == Strings{ "Texture/albedo", "Texture/normal" });
        CHECK(parts->meshes.empty());
    }

    TEST_CASE("unnamed parts are keyed by their position, repeated names apart")
    {
        ModelShape shape;
        shape.materials = { "", "Same", "Same" };
        shape.meshes = { mesh("", { true }) };
        SubAssetKeys keys;
        const auto parts = modelPartKeys({}, shape, keys);
        REQUIRE(parts);
        REQUIRE(parts->materials.size() == 3);
        CHECK(parts->materials[1] != parts->materials[2]);
        CHECK(std::set<std::string>(parts->materials.begin(), parts->materials.end()).size() == 3);
        CHECK(parts->meshes[0][0].starts_with("StaticMesh/"));
        CHECK(parts->meshes[0][0].ends_with("/0"));
    }

    TEST_CASE("a name the keys reject under strict names is an error")
    {
        ModelShape shape;
        shape.meshes = { mesh("Same", { true }), mesh("Same", { true }) };
        SubAssetKeys keys{ true };
        const auto parts = modelPartKeys({}, shape, keys);
        REQUIRE_FALSE(parts);
        CHECK(parts.error().message.contains("Same"));
    }
}
