#include <doctest/doctest.h>

import std;
import aegis.assets.data;
import aegis.assets.store;
import aegis.assets.importers;
import aegis.core;
import aegis.math;
import test_support;

namespace
{
using namespace aegis;
using assets::ErrorCode;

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

// The fixture's geometry buffer: a quad (0,0,0) (1,0,0) (0,1,0) (1,1,0) seen from +Z, laid out as
//   0: positions    1: normals    2: uvs    3: VEC4 colors    4: list indices    5: strip indices    6: tangents
// with matching bufferViews and accessors (see document()).
auto geometryBuffer() -> std::vector<std::uint8_t>
{
    std::vector<std::uint8_t> bytes;
    const auto put = [&](auto value) {
        const auto* raw = reinterpret_cast<const std::uint8_t*>(&value);
        bytes.insert(bytes.end(), raw, raw + sizeof(value));
    };
    for (const auto [x, y] : std::array<std::pair<float, float>, 4>{ { { 0, 0 }, { 1, 0 }, { 0, 1 }, { 1, 1 } } })
    {
        put(x);
        put(y);
        put(0.0f);
    }
    for (int i = 0; i < 4; ++i)
    {
        put(0.0f);
        put(0.0f);
        put(1.0f);
    }
    for (const auto [u, v] : std::array<std::pair<float, float>, 4>{ { { 0, 1 }, { 1, 1 }, { 0, 0 }, { 1, 0 } } })
    {
        put(u);
        put(v);
    }
    for (int i = 0; i < 4; ++i)
    {
        put(0.25f * static_cast<float>(i));
        put(0.5f);
        put(0.75f);
        put(0.125f); // Alpha
    }
    for (const std::uint16_t index : { 0, 1, 2, 2, 1, 3 })
        put(index);
    for (const std::uint16_t index : { 0, 1, 2, 3 })
        put(index);
    for (int i = 0; i < 4; ++i)
    {
        put(0.0f);
        put(1.0f);
        put(0.0f);
        put(-1.0f); // Bitangent sign
    }
    return bytes;
}

// A glTF document with the geometry buffer as a data URI and accessors:
//   0 POSITION  1 NORMAL  2 TEXCOORD_0  3 COLOR_0 (VEC4)  4 list indices (6)  5 strip indices (4)
//   6 COLOR_0 as VEC3 (the positions reinterpreted)    7 TANGENT (0, 1, 0, -1)
// 'body' adds meshes, nodes, scenes, materials and so on.
auto document(std::string_view body) -> std::vector<std::byte>
{
    const auto buffer = geometryBuffer();
    auto text = std::format(R"json({{
  "asset": {{ "version": "2.0" }},
  "buffers": [ {{ "byteLength": {}, "uri": "data:application/octet-stream;base64,{}" }} ],
  "bufferViews": [
    {{ "buffer": 0, "byteOffset": 0, "byteLength": 48 }},
    {{ "buffer": 0, "byteOffset": 48, "byteLength": 48 }},
    {{ "buffer": 0, "byteOffset": 96, "byteLength": 32 }},
    {{ "buffer": 0, "byteOffset": 128, "byteLength": 64 }},
    {{ "buffer": 0, "byteOffset": 192, "byteLength": 12 }},
    {{ "buffer": 0, "byteOffset": 204, "byteLength": 8 }},
    {{ "buffer": 0, "byteOffset": 212, "byteLength": 64 }}
  ],
  "accessors": [
    {{ "bufferView": 0, "componentType": 5126, "count": 4, "type": "VEC3", "min": [0, 0, 0], "max": [1, 1, 0] }},
    {{ "bufferView": 1, "componentType": 5126, "count": 4, "type": "VEC3" }},
    {{ "bufferView": 2, "componentType": 5126, "count": 4, "type": "VEC2" }},
    {{ "bufferView": 3, "componentType": 5126, "count": 4, "type": "VEC4" }},
    {{ "bufferView": 4, "componentType": 5123, "count": 6, "type": "SCALAR" }},
    {{ "bufferView": 5, "componentType": 5123, "count": 4, "type": "SCALAR" }},
    {{ "bufferView": 0, "componentType": 5126, "count": 4, "type": "VEC3" }},
    {{ "bufferView": 6, "componentType": 5126, "count": 4, "type": "VEC4" }}
  ],
  {}
}})json",
        buffer.size(), base64(buffer), body);
    return std::as_bytes(std::span{ text }) | std::ranges::to<std::vector>();
}

// One node with one mesh of one primitive, 'primitive' being the primitive's JSON members.
auto singleMesh(std::string_view primitive, std::string_view extra = {}) -> std::vector<std::byte>
{
    return document(std::format(R"json("meshes": [ {{ "name": "quad", "primitives": [ {{ {} }} ] }} ],
  "nodes": [ {{ "name": "n", "mesh": 0 }} ],
  "scenes": [ {{ "nodes": [0] }} ]{})json",
        primitive, extra.empty() ? std::string{} : std::format(",\n  {}", extra)));
}

constexpr auto listPrimitive = R"json("attributes": { "POSITION": 0, "NORMAL": 1 }, "indices": 4)json";

auto pngDataUri() -> std::string
{
    return "data:image/png;base64," + base64(pngBytes);
}

using test_support::LogCapture;

auto same(math::Float3 a, math::Float3 b) -> bool
{
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

auto toBytes(std::string_view text) -> std::vector<std::byte>
{
    return std::as_bytes(std::span{ text }) | std::ranges::to<std::vector>();
}

auto parseObj(std::string_view text, std::string_view name = "model") -> std::expected<assets::ModelData, assets::Error>
{
    std::istringstream stream{ std::string{ text } };
    return assets::importObj(stream, name);
}

// Signed area (z of the cross product, halved) of each triangle of a mesh in the XY plane.
auto signedAreas(const assets::MeshData& mesh) -> std::vector<float>
{
    std::vector<float> areas;
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3)
    {
        const auto a = mesh.vertices[mesh.indices[i + 0]].position;
        const auto b = mesh.vertices[mesh.indices[i + 1]].position;
        const auto c = mesh.vertices[mesh.indices[i + 2]].position;
        areas.push_back(0.5f * math::cross(b - a, c - a).z);
    }
    return areas;
}
}

TEST_SUITE("assets::importGltf")
{
    TEST_CASE("imports only the default scene's nodes")
    {
        const auto bytes = document(R"json("meshes": [ { "name": "quad", "primitives": [ { "attributes": { "POSITION": 0, "NORMAL": 1 }, "indices": 4 } ] } ],
  "nodes": [
    { "name": "a", "children": [1] },
    { "name": "b" },
    { "name": "c", "children": [4] },
    { "name": "unused", "mesh": 0 },
    { "name": "d", "mesh": 0 }
  ],
  "scenes": [ { "name": "first", "nodes": [0] }, { "name": "second", "nodes": [2] } ],
  "scene": 1)json");

        const auto model = assets::importGltf(bytes);
        REQUIRE(model.has_value());
        CHECK(model->name == "second");
        REQUIRE(model->nodes.size() == 2);
        CHECK(model->nodes[0].name == "c");
        CHECK(!model->nodes[0].parent.has_value());
        CHECK(model->nodes[1].name == "d");
        CHECK(model->nodes[1].parent == 0);
        CHECK(model->nodes[1].mesh == 0);
        CHECK(model->meshes.size() == 1);
    }

    TEST_CASE("imports the first scene when the file names no default")
    {
        const auto bytes = document(R"json("nodes": [ { "name": "a", "children": [1] }, { "name": "b" }, { "name": "c" } ],
  "scenes": [ { "nodes": [0] }, { "nodes": [2] } ])json");

        const auto model = assets::importGltf(bytes, {}, "file");
        REQUIRE(model.has_value());
        CHECK(model->name == "file");
        REQUIRE(model->nodes.size() == 2);
        CHECK(model->nodes[0].name == "a");
        CHECK(model->nodes[1].name == "b");
        CHECK(model->nodes[1].parent == 0);
    }

    TEST_CASE("orders nodes so every parent precedes its children")
    {
        const auto bytes = document(R"json("nodes": [ { "name": "leaf" }, { "name": "root", "children": [2, 0] }, { "name": "mid", "children": [3] }, { "name": "tip" } ],
  "scenes": [ { "nodes": [1] } ])json");

        const auto model = assets::importGltf(bytes);
        REQUIRE(model.has_value());
        REQUIRE(model->nodes.size() == 4);
        CHECK(model->nodes[0].name == "root");
        CHECK(model->nodes[1].name == "mid");
        CHECK(model->nodes[2].name == "tip");
        CHECK(model->nodes[3].name == "leaf");
        CHECK(model->nodes[2].parent == 1);
        CHECK(model->nodes[3].parent == 0);
    }

    TEST_CASE("reads translation, rotation, scale and decomposed matrices")
    {
        const auto bytes = document(R"json("nodes": [
    { "name": "trs", "translation": [1, 2, 3], "rotation": [0, 0, 0.70710678, 0.70710678], "scale": [2, 3, 4] },
    { "name": "matrix", "matrix": [2, 0, 0, 0,  0, 2, 0, 0,  0, 0, 2, 0,  5, 6, 7, 1] },
    { "name": "" }
  ],
  "scenes": [ { "nodes": [0, 1, 2] } ])json");

        const auto model = assets::importGltf(bytes);
        REQUIRE(model.has_value());
        REQUIRE(model->nodes.size() == 3);
        CHECK(same(model->nodes[0].translation, math::Float3{ 1, 2, 3 }));
        CHECK(same(model->nodes[0].scale, math::Float3{ 2, 3, 4 }));
        CHECK(model->nodes[0].rotation.z == doctest::Approx(0.70710678f));
        CHECK(model->nodes[0].rotation.w == doctest::Approx(0.70710678f));
        CHECK(same(model->nodes[1].translation, math::Float3{ 5, 6, 7 }));
        CHECK(model->nodes[1].scale.x == doctest::Approx(2.0f));
        CHECK(model->nodes[2].name == "Node_2");
    }

    TEST_CASE("converts the file's Y-up to the engine's Z-up at the root")
    {
        const auto model = assets::importGltf(document(R"json("nodes": [ { } ], "scenes": [ { "nodes": [0] } ])json"));
        REQUIRE(model.has_value());
        const auto up = model->rootRotation * math::Float3{ 0, 1, 0 };
        CHECK(up.z == doctest::Approx(1.0f));
        CHECK(up.y == doctest::Approx(0.0f).epsilon(1e-6));
    }

    TEST_CASE("reads positions, normals, uvs, colors and indices of a primitive")
    {
        const auto bytes = singleMesh(
            R"json("attributes": { "POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2, "COLOR_0": 3 }, "indices": 4)json");
        const auto model = assets::importGltf(bytes);
        REQUIRE(model.has_value());
        REQUIRE(model->meshes.size() == 1);
        CHECK(model->meshes[0].name == "quad");
        REQUIRE(model->meshes[0].primitives.size() == 1);

        const auto& mesh = model->meshes[0].primitives[0].mesh;
        CHECK(mesh.vertices.size() == 4);
        CHECK(mesh.indices.size() == 6);
        for (const auto& vertex : mesh.vertices)
        {
            CHECK(same(vertex.normal, math::Float3{ 0, 0, 1 }));
            // The quad's uv v runs opposite to y: (0, 1) at the origin.
            CHECK(vertex.uv.y == doctest::Approx(1.0f - vertex.position.y));
            CHECK(vertex.uv.x == doctest::Approx(vertex.position.x));
        }
    }

    TEST_CASE("reads TANGENT, and it survives the import cache's mesh blob")
    {
        const auto model = assets::importGltf(singleMesh(
            R"json("attributes": { "POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2, "TANGENT": 7 }, "indices": 4)json"));
        REQUIRE(model.has_value());
        const auto& mesh = model->meshes[0].primitives[0].mesh;
        const auto cached = assets::readMeshBlob(assets::writeMeshBlob(mesh, 1));
        REQUIRE(cached.has_value());
        REQUIRE(cached->vertices.size() == 4);
        for (const auto* vertices : { &mesh.vertices, &cached->vertices })
        {
            for (const auto& vertex : *vertices)
            {
                CHECK(vertex.tangent.x == 0.0f);
                CHECK(vertex.tangent.y == 1.0f);
                CHECK(vertex.tangent.z == 0.0f);
                CHECK(vertex.tangent.w == -1.0f);
            }
        }
    }

    TEST_CASE("generates MikkTSpace tangents for a primitive without TANGENT")
    {
        // The quad's u runs along +x and its v down the image along -y: tangent +x, and w = 1 makes the bitangent
        // cross(normal, tangent) = +y, up the image.
        const auto model = assets::importGltf(singleMesh(
            R"json("attributes": { "POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2 }, "indices": 4)json"));
        REQUIRE(model.has_value());
        for (const auto& vertex : model->meshes[0].primitives[0].mesh.vertices)
        {
            CHECK(vertex.tangent.x == doctest::Approx(1.0f));
            CHECK(vertex.tangent.y == doctest::Approx(0.0f));
            CHECK(vertex.tangent.z == doctest::Approx(0.0f));
            CHECK(vertex.tangent.w == 1.0f);
        }
    }

    TEST_CASE("reads a VEC4 COLOR_0 and drops its alpha")
    {
        const auto model = assets::importGltf(singleMesh(
            R"json("attributes": { "POSITION": 0, "NORMAL": 1, "COLOR_0": 3 }, "indices": 4)json"));
        REQUIRE(model.has_value());
        const auto& mesh = model->meshes[0].primitives[0].mesh;
        REQUIRE(mesh.vertices.size() == 4);
        for (const auto& vertex : mesh.vertices)
        {
            // Vertex i has color (0.25 i, 0.5, 0.75); the vertex at x=1,y=0 is i = 1.
            CHECK(vertex.color.y == doctest::Approx(0.5f));
            CHECK(vertex.color.z == doctest::Approx(0.75f));
        }
        const auto it = std::ranges::find_if(mesh.vertices, [](const assets::Vertex& v) { return same(v.position, math::Float3{ 1, 1, 0 }); });
        REQUIRE(it != mesh.vertices.end());
        CHECK(it->color.x == doctest::Approx(0.75f));
    }

    TEST_CASE("reads a VEC3 COLOR_0")
    {
        const auto model = assets::importGltf(singleMesh(
            R"json("attributes": { "POSITION": 0, "NORMAL": 1, "COLOR_0": 6 }, "indices": 4)json"));
        REQUIRE(model.has_value());
        for (const auto& vertex : model->meshes[0].primitives[0].mesh.vertices)
            CHECK(same(vertex.color, vertex.position));
    }

    TEST_CASE("generates flat normals for a primitive without NORMAL")
    {
        const auto model = assets::importGltf(singleMesh(R"json("attributes": { "POSITION": 0 }, "indices": 4)json"));
        REQUIRE(model.has_value());
        const auto& mesh = model->meshes[0].primitives[0].mesh;
        CHECK(mesh.vertices.size() == 4);
        for (const auto& vertex : mesh.vertices)
        {
            CHECK(vertex.normal.x == doctest::Approx(0.0f));
            CHECK(vertex.normal.y == doctest::Approx(0.0f));
            CHECK(vertex.normal.z == doctest::Approx(1.0f));
        }
    }

    TEST_CASE("rejects a primitive without POSITION")
    {
        const auto model = assets::importGltf(singleMesh(R"json("attributes": { "NORMAL": 1 }, "indices": 4)json"));
        REQUIRE(!model.has_value());
        CHECK(model.error().code == ErrorCode::InvalidData);
    }

    TEST_CASE("rejects an accessor of the wrong type")
    {
        // TEXCOORD_0 pointing at a VEC3 accessor.
        const auto model = assets::importGltf(singleMesh(R"json("attributes": { "POSITION": 0, "TEXCOORD_0": 0 }, "indices": 4)json"));
        REQUIRE(!model.has_value());
        CHECK(model.error().code == ErrorCode::InvalidData);
    }

    TEST_CASE("converts a triangle strip to a list with one winding")
    {
        const auto model = assets::importGltf(singleMesh(R"json("attributes": { "POSITION": 0, "NORMAL": 1 }, "indices": 5, "mode": 5)json"));
        REQUIRE(model.has_value());
        const auto areas = signedAreas(model->meshes[0].primitives[0].mesh);
        REQUIRE(areas.size() == 2);
        // glTF winding: strip triangle 0 is (0, 1, 2), triangle 1 is (2, 1, 3): both counterclockwise.
        for (const auto area : areas)
            CHECK(area == doctest::Approx(0.5f));
    }

    TEST_CASE("converts a triangle fan to a list around its first vertex")
    {
        const auto model = assets::importGltf(singleMesh(R"json("attributes": { "POSITION": 0, "NORMAL": 1 }, "indices": 5, "mode": 6)json"));
        REQUIRE(model.has_value());
        const auto& mesh = model->meshes[0].primitives[0].mesh;
        const auto areas = signedAreas(mesh);
        REQUIRE(areas.size() == 2);
        CHECK(mesh.indices.size() == 6);
    }

    TEST_CASE("rejects topologies that are not triangles")
    {
        for (const auto mode : { 0, 1, 2, 3 })
        {
            CAPTURE(mode);
            const auto model = assets::importGltf(
                singleMesh(std::format(R"json("attributes": {{ "POSITION": 0, "NORMAL": 1 }}, "mode": {})json", mode)));
            REQUIRE(!model.has_value());
            CHECK(model.error().code == ErrorCode::UnsupportedFormat);
        }
    }

    TEST_CASE("imports one primitive per glTF primitive")
    {
        const auto bytes = document(R"json("materials": [ { "name": "m" } ],
  "meshes": [ { "name": "two", "primitives": [
    { "attributes": { "POSITION": 0, "NORMAL": 1 }, "indices": 4, "material": 0 },
    { "attributes": { "POSITION": 0, "NORMAL": 1 }, "indices": 4 }
  ] } ],
  "nodes": [ { "mesh": 0 }, { "mesh": 0 } ],
  "scenes": [ { "nodes": [0, 1] } ])json");
        const auto model = assets::importGltf(bytes);
        REQUIRE(model.has_value());
        REQUIRE(model->meshes.size() == 1); // Shared by both nodes
        REQUIRE(model->meshes[0].primitives.size() == 2);
        CHECK(model->meshes[0].primitives[0].material == 0);
        CHECK(!model->meshes[0].primitives[1].material.has_value());
        CHECK(model->nodes[0].mesh == 0);
        CHECK(model->nodes[1].mesh == 0);
    }

    TEST_CASE("does not import meshes outside the default scene")
    {
        // The unused mesh is a line list, which would be rejected if it were imported.
        const auto bytes = document(R"json("meshes": [
    { "primitives": [ { "attributes": { "POSITION": 0 }, "mode": 1 } ] },
    { "primitives": [ { "attributes": { "POSITION": 0, "NORMAL": 1 }, "indices": 4 } ] }
  ],
  "nodes": [ { "name": "unused", "mesh": 0 }, { "name": "used", "mesh": 1 } ],
  "scenes": [ { "nodes": [0] }, { "nodes": [1] } ],
  "scene": 1)json");
        const auto model = assets::importGltf(bytes);
        REQUIRE(model.has_value());
        CHECK(model->meshes.size() == 1);
        CHECK(model->nodes.size() == 1);
    }

    TEST_CASE("maps PBR factors, alpha mode and double-sidedness of a material")
    {
        const auto bytes = singleMesh(std::format(R"json({}, "material": 0)json", listPrimitive),
            R"json("materials": [
    { "name": "glass", "doubleSided": true, "alphaMode": "MASK", "alphaCutoff": 0.25,
      "emissiveFactor": [0.5, 0.25, 0.125],
      "pbrMetallicRoughness": { "baseColorFactor": [0.1, 0.2, 0.3, 0.4], "metallicFactor": 0.6, "roughnessFactor": 0.7 } },
    { "name": "defaults" }
  ])json");
        const auto model = assets::importGltf(bytes);
        REQUIRE(model.has_value());
        REQUIRE(model->materials.size() == 1); // Only the one the scene uses
        const auto& material = model->materials[0];
        CHECK(material.name == "glass");
        CHECK(material.baseColor.x == doctest::Approx(0.1f));
        CHECK(material.baseColor.w == doctest::Approx(0.4f));
        CHECK(material.metallic == doctest::Approx(0.6f));
        CHECK(material.roughness == doctest::Approx(0.7f));
        CHECK(material.emissive.y == doctest::Approx(0.25f));
        CHECK(material.alphaMode == assets::AlphaMode::Mask);
        CHECK(material.alphaCutoff == doctest::Approx(0.25f));
        CHECK(material.doubleSided);
        CHECK(!material.baseColorImage.has_value());
    }

    TEST_CASE("reads a material's emissive strength, 1 without the extension")
    {
        const auto strengthOf = [](std::string_view materials) {
            const auto model = assets::importGltf(singleMesh(std::format(R"json({}, "material": 0)json", listPrimitive), materials));
            REQUIRE(model.has_value());
            REQUIRE(model->materials.size() == 1);
            CHECK(model->materials[0].emissive.x == 1.0f); // The factor stays as it is
            return model->materials[0].emissiveStrength;
        };
        CHECK(strengthOf(R"json("extensionsUsed": [ "KHR_materials_emissive_strength" ],
  "materials": [ { "emissiveFactor": [1, 1, 1], "extensions": { "KHR_materials_emissive_strength": { "emissiveStrength": 5 } } } ])json") == 5.0f);
        CHECK(strengthOf(R"json("materials": [ { "emissiveFactor": [1, 1, 1] } ])json") == 1.0f);
    }

    TEST_CASE("a material without alpha settings is opaque, single-sided, with glTF's defaults")
    {
        const auto bytes = singleMesh(std::format(R"json({}, "material": 0)json", listPrimitive), R"json("materials": [ { } ])json");
        const auto model = assets::importGltf(bytes);
        REQUIRE(model.has_value());
        const auto& material = model->materials.at(0);
        CHECK(material.alphaMode == assets::AlphaMode::Opaque);
        CHECK(!material.doubleSided);
        CHECK(material.alphaCutoff == doctest::Approx(0.5f));
        CHECK(material.baseColor.x == 1.0f);
        CHECK(material.baseColor.w == 1.0f);
        CHECK(material.metallic == doctest::Approx(1.0f));
        CHECK(material.roughness == doctest::Approx(1.0f));
    }

    TEST_CASE("decodes a data-URI image and reads color images as sRGB and data images as linear")
    {
        const auto bytes = singleMesh(std::format(R"json({}, "material": 0)json", listPrimitive),
            std::format(R"json("images": [ {{ "name": "albedo", "uri": "{0}" }}, {{ "uri": "{0}" }} ],
  "textures": [ {{ "source": 0 }}, {{ "source": 1 }} ],
  "materials": [ {{ "pbrMetallicRoughness": {{ "baseColorTexture": {{ "index": 0 }} }}, "normalTexture": {{ "index": 1 }} }} ])json",
                pngDataUri()));
        const auto model = assets::importGltf(bytes);
        REQUIRE(model.has_value());
        REQUIRE(model->images.size() == 2);
        const auto& material = model->materials.at(0);
        REQUIRE(material.baseColorImage.has_value());
        REQUIRE(material.normalImage.has_value());

        const auto& albedo = model->images[*material.baseColorImage];
        CHECK(albedo.name == "albedo");
        CHECK(albedo.srgb);
        CHECK(albedo.uri.empty());
        CHECK(albedo.data.width == 2);
        CHECK(albedo.data.height == 2);
        CHECK(albedo.data.format == assets::PixelFormat::RGBA8);
        CHECK(albedo.data.pixels.size() == 16);
        CHECK(albedo.data.pixels[0] == std::byte{ 255 }); // Red pixel first

        const auto& normal = model->images[*material.normalImage];
        CHECK(!normal.srgb);
    }

    TEST_CASE("decodes an image shared by several materials once")
    {
        const auto bytes = document(std::format(R"json("images": [ {{ "uri": "{}" }} ],
  "textures": [ {{ "source": 0 }} ],
  "materials": [
    {{ "pbrMetallicRoughness": {{ "baseColorTexture": {{ "index": 0 }} }} }},
    {{ "emissiveTexture": {{ "index": 0 }} }}
  ],
  "meshes": [ {{ "primitives": [
    {{ "attributes": {{ "POSITION": 0, "NORMAL": 1 }}, "indices": 4, "material": 0 }},
    {{ "attributes": {{ "POSITION": 0, "NORMAL": 1 }}, "indices": 4, "material": 1 }}
  ] }} ],
  "nodes": [ {{ "mesh": 0 }} ],
  "scenes": [ {{ "nodes": [0] }} ])json",
            pngDataUri()));
        const auto model = assets::importGltf(bytes);
        REQUIRE(model.has_value());
        CHECK(model->images.size() == 1);
        CHECK(model->materials.size() == 2);
        CHECK(model->materials[0].baseColorImage == 0);
        CHECK(model->materials[1].emissiveImage == 0);
    }

    TEST_CASE("reads an image used as color and as data as sRGB and warns")
    {
        const LogCapture log;
        const auto bytes = singleMesh(std::format(R"json({}, "material": 0)json", listPrimitive),
            std::format(R"json("images": [ {{ "uri": "{}" }} ],
  "textures": [ {{ "source": 0 }} ],
  "materials": [ {{ "pbrMetallicRoughness": {{ "baseColorTexture": {{ "index": 0 }} }}, "normalTexture": {{ "index": 0 }} }} ])json",
                pngDataUri()));
        const auto model = assets::importGltf(bytes);
        REQUIRE(model.has_value());
        REQUIRE(model->images.size() == 1);
        CHECK(model->images[0].srgb);
        CHECK(log.mentions("color and as data"));
    }

    TEST_CASE("records an external image by its URI and usage without reading it")
    {
        const LogCapture log;
        const auto bytes = singleMesh(std::format(R"json({}, "material": 0)json", listPrimitive),
            R"json("images": [ { "uri": "textures/no_such_texture.png" } ],
  "textures": [ { "source": 0 } ],
  "materials": [ { "name": "mat", "normalTexture": { "index": 0 } } ])json");
        const auto model = assets::importGltf(bytes);
        REQUIRE(model.has_value());
        REQUIRE(model->images.size() == 1);
        const auto& image = model->images[0];
        CHECK(image.uri == "textures/no_such_texture.png");
        CHECK(image.name == "no_such_texture.png");
        CHECK_FALSE(image.srgb);
        CHECK(image.data.pixels.empty());
        CHECK(image.encoded.empty());
        CHECK_FALSE(image.texture.valid());
        CHECK(model->materials.at(0).normalImage == 0);
        CHECK(model->dependencies.empty());
        CHECK(log.warnings.empty());
    }

    TEST_CASE("an undecodable image is a warning, not a failure")
    {
        const LogCapture log;
        const std::array<std::uint8_t, 8> garbage{ 1, 2, 3, 4, 5, 6, 7, 8 };
        const auto bytes = singleMesh(std::format(R"json({}, "material": 0)json", listPrimitive),
            std::format(R"json("images": [ {{ "uri": "data:image/png;base64,{}" }} ],
  "textures": [ {{ "source": 0 }} ],
  "materials": [ {{ "normalTexture": {{ "index": 0 }} }} ])json",
                base64(garbage)));
        const auto model = assets::importGltf(bytes);
        REQUIRE(model.has_value());
        CHECK(!model->materials.at(0).normalImage.has_value());
        CHECK(log.mentions("normal"));
    }

    TEST_CASE("reads the sampler of each texture onto its image")
    {
        // MetalRoughSpheres.gltf's sampler: CLAMP_TO_EDGE, LINEAR mag, NEAREST_MIPMAP_LINEAR min.
        const LogCapture log;
        const auto bytes = singleMesh(std::format(R"json({}, "material": 0)json", listPrimitive),
            R"json("images": [ { "uri": "Spheres_BaseColor.png" }, { "uri": "Spheres_MetalRough.png" } ],
  "samplers": [ { "magFilter": 9729, "minFilter": 9986, "wrapS": 33071, "wrapT": 33071 } ],
  "textures": [ { "sampler": 0, "source": 0 }, { "sampler": 0, "source": 1 } ],
  "materials": [ { "pbrMetallicRoughness": { "baseColorTexture": { "index": 0 }, "metallicRoughnessTexture": { "index": 1 } } } ])json");
        const auto model = assets::importGltf(bytes);
        REQUIRE(model.has_value());
        REQUIRE(model->images.size() == 2);
        const assets::ModelSampler expected{
            .wrapU = assets::TextureWrap::ClampToEdge,
            .wrapV = assets::TextureWrap::ClampToEdge,
            .magFilter = assets::TextureFilter::Linear,
            .minFilter = assets::TextureFilter::Nearest,
            .mipmapFilter = assets::TextureFilter::Linear,
        };
        CHECK(model->images[0].sampler == expected);
        CHECK(model->images[1].sampler == expected);
        CHECK(log.warnings.empty());
    }

    TEST_CASE("a texture without a sampler, or a sampler without filters, samples with the defaults")
    {
        const auto bytes = singleMesh(std::format(R"json({}, "material": 0)json", listPrimitive),
            R"json("images": [ { "uri": "a.png" }, { "uri": "b.png" } ],
  "samplers": [ {} ],
  "textures": [ { "source": 0 }, { "sampler": 0, "source": 1 } ],
  "materials": [ { "pbrMetallicRoughness": { "baseColorTexture": { "index": 0 } }, "normalTexture": { "index": 1 } } ])json");
        const auto model = assets::importGltf(bytes);
        REQUIRE(model.has_value());
        REQUIRE(model->images.size() == 2);
        CHECK(model->images[0].sampler == assets::ModelSampler{});
        CHECK(model->images[1].sampler == assets::ModelSampler{});
    }

    TEST_CASE("a minFilter without mipmaps reads the base level only")
    {
        const auto bytes = singleMesh(std::format(R"json({}, "material": 0)json", listPrimitive),
            R"json("images": [ { "uri": "a.png" } ],
  "samplers": [ { "magFilter": 9728, "minFilter": 9729, "wrapS": 33648, "wrapT": 33648 } ],
  "textures": [ { "sampler": 0, "source": 0 } ],
  "materials": [ { "normalTexture": { "index": 0 } } ])json");
        const auto model = assets::importGltf(bytes);
        REQUIRE(model.has_value());
        const auto& sampler = model->images.at(0).sampler;
        CHECK(sampler.wrapU == assets::TextureWrap::MirroredRepeat);
        CHECK(sampler.magFilter == assets::TextureFilter::Nearest);
        CHECK(sampler.minFilter == assets::TextureFilter::Linear);
        CHECK_FALSE(sampler.mipmapFilter.has_value());
    }

    TEST_CASE("a sampler that wraps S and T differently keeps both and warns")
    {
        const LogCapture log;
        const auto bytes = singleMesh(std::format(R"json({}, "material": 0)json", listPrimitive),
            R"json("images": [ { "uri": "a.png" } ],
  "samplers": [ { "wrapS": 33071, "wrapT": 10497 } ],
  "textures": [ { "sampler": 0, "source": 0 } ],
  "materials": [ { "normalTexture": { "index": 0 } } ])json");
        const auto model = assets::importGltf(bytes);
        REQUIRE(model.has_value());
        const auto& sampler = model->images.at(0).sampler;
        CHECK(sampler.wrapU == assets::TextureWrap::ClampToEdge);
        CHECK(sampler.wrapV == assets::TextureWrap::Repeat);
        CHECK(log.mentions("sampler 0 wraps S and T differently"));
    }

    TEST_CASE("an image read through textures with different samplers keeps the first one and warns")
    {
        const LogCapture log;
        const auto bytes = singleMesh(std::format(R"json({}, "material": 0)json", listPrimitive),
            R"json("images": [ { "uri": "a.png" } ],
  "samplers": [ { "wrapS": 33071, "wrapT": 33071 } ],
  "textures": [ { "sampler": 0, "source": 0 }, { "source": 0 } ],
  "materials": [ { "pbrMetallicRoughness": { "baseColorTexture": { "index": 0 } }, "emissiveTexture": { "index": 1 } } ])json");
        const auto model = assets::importGltf(bytes);
        REQUIRE(model.has_value());
        REQUIRE(model->images.size() == 1);
        CHECK(model->images[0].sampler.wrapU == assets::TextureWrap::ClampToEdge);
        CHECK(log.mentions("different samplers"));
    }

    TEST_CASE("rejects a texture whose sampler is missing")
    {
        const auto bytes = singleMesh(std::format(R"json({}, "material": 0)json", listPrimitive),
            R"json("images": [ { "uri": "a.png" } ],
  "textures": [ { "sampler": 3, "source": 0 } ],
  "materials": [ { "normalTexture": { "index": 0 } } ])json");
        const auto model = assets::importGltf(bytes);
        REQUIRE_FALSE(model.has_value());
        CHECK(model.error().code == ErrorCode::InvalidData);
    }

    TEST_CASE("a texture that reads TEXCOORD_1 is a warning naming its material and texture")
    {
        const LogCapture log;
        const auto bytes = singleMesh(std::format(R"json({}, "material": 0)json", listPrimitive),
            R"json("images": [ { "uri": "a.png" } ],
  "textures": [ { "source": 0 } ],
  "materials": [ { "name": "decal", "occlusionTexture": { "index": 0, "texCoord": 1 } } ])json");
        const auto model = assets::importGltf(bytes);
        REQUIRE(model.has_value());
        CHECK(model->materials.at(0).occlusionImage == 0);
        CHECK(log.mentions("glTF material 'decal': the occlusion texture (texture 0) uses TEXCOORD_1"));
    }

    TEST_CASE("rejects a document it cannot parse")
    {
        SUBCASE("not JSON")
        {
            const auto model = assets::importGltf(toBytes("this is not glTF"));
            REQUIRE(!model.has_value());
            CHECK(model.error().code == ErrorCode::DecodeFailed);
        }
        SUBCASE("empty")
        {
            const auto model = assets::importGltf({});
            REQUIRE(!model.has_value());
            CHECK(model.error().code == ErrorCode::DecodeFailed);
        }
    }

    TEST_CASE("rejects a document without scenes")
    {
        const auto model = assets::importGltf(document(R"json("nodes": [ { } ])json"));
        REQUIRE(!model.has_value());
        CHECK(model.error().code == ErrorCode::InvalidData);
    }

    TEST_CASE("rejects nodes that do not form trees")
    {
        const auto model = assets::importGltf(document(R"json("nodes": [ { "children": [1] }, { "children": [0] } ], "scenes": [ { "nodes": [0] } ])json"));
        REQUIRE(!model.has_value());
        CHECK(model.error().code == ErrorCode::InvalidData);
    }
}

TEST_SUITE("assets::importGltf on a job system")
{
    // Twelve primitives of three kinds (a list, a strip, a list without normals) over five materials: two read
    // embedded images, one of them undecodable, one an image another material also reads, one none.
    auto manyPrimitives() -> std::vector<std::byte>
    {
        std::string primitives;
        for (int i = 0; i < 12; ++i)
        {
            constexpr std::array<std::string_view, 3> kinds{
                R"json("attributes": { "POSITION": 0, "NORMAL": 1, "TEXCOORD_0": 2 }, "indices": 4)json",
                R"json("attributes": { "POSITION": 0, "NORMAL": 1 }, "indices": 5, "mode": 5)json",
                R"json("attributes": { "POSITION": 0, "COLOR_0": 3 }, "indices": 4)json",
            };
            primitives += std::format(R"json({}{{ {}, "material": {} }})json", i == 0 ? "" : ",\n    ", kinds[i % 3], i % 5);
        }
        const std::array<std::uint8_t, 8> garbage{ 1, 2, 3, 4, 5, 6, 7, 8 };
        return document(std::format(R"json("images": [ {{ "uri": "{}" }}, {{ "uri": "data:image/png;base64,{}" }}, {{ "uri": "{}" }} ],
  "textures": [ {{ "source": 0 }}, {{ "source": 1 }}, {{ "source": 2 }} ],
  "materials": [
    {{ "name": "a", "pbrMetallicRoughness": {{ "baseColorTexture": {{ "index": 0 }} }} }},
    {{ "name": "b", "normalTexture": {{ "index": 1 }} }},
    {{ "name": "c" }},
    {{ "name": "d", "emissiveTexture": {{ "index": 0 }}, "occlusionTexture": {{ "index": 2 }} }},
    {{ "name": "e", "pbrMetallicRoughness": {{ "metallicRoughnessTexture": {{ "index": 2 }} }} }}
  ],
  "meshes": [ {{ "name": "many", "primitives": [
    {}
  ] }}, {{ "name": "one", "primitives": [ {{ {} }} ] }} ],
  "nodes": [ {{ "mesh": 0, "children": [1] }}, {{ "mesh": 1 }} ],
  "scenes": [ {{ "nodes": [0] }} ])json",
            pngDataUri(), base64(garbage), pngDataUri(), primitives, listPrimitive));
    }

    auto sameMesh(const assets::MeshData& a, const assets::MeshData& b) -> bool
    {
        return a.vertices.size() == b.vertices.size() && std::memcmp(a.vertices.data(), b.vertices.data(), a.vertices.size() * sizeof(assets::Vertex)) == 0 && a.indices == b.indices && a.meshlets.size() == b.meshlets.size() && std::memcmp(a.meshlets.data(), b.meshlets.data(), a.meshlets.size() * sizeof(assets::Meshlet)) == 0 && a.meshletVertices == b.meshletVertices && a.meshletPrimitives == b.meshletPrimitives;
    }

    TEST_CASE("imports the model the calling thread imports, with the same warnings and decodes")
    {
        const auto bytes = manyPrimitives();
        core::JobSystem jobs{ { .threads = 3 } };

        std::optional<LogCapture> log;
        log.emplace();
        auto decodes = assets::detail::decodedImageCount();
        const auto sequential = assets::importGltf(bytes, {}, "many");
        const auto sequentialDecodes = assets::detail::decodedImageCount() - decodes;
        const auto sequentialWarnings = log->warnings;
        log.emplace();
        decodes = assets::detail::decodedImageCount();
        const auto parallel = assets::importGltf(bytes, {}, "many", &jobs);
        const auto parallelDecodes = assets::detail::decodedImageCount() - decodes;
        const auto parallelWarnings = log->warnings;
        log.reset();

        REQUIRE(sequential.has_value());
        REQUIRE(parallel.has_value());
        CHECK(parallelDecodes == sequentialDecodes);
        CHECK(sequentialDecodes == 3);
        CHECK(parallelWarnings == sequentialWarnings);
        CHECK(std::ranges::any_of(parallelWarnings, [](const std::string& w) { return w.contains("normal"); }));

        REQUIRE(parallel->meshes.size() == sequential->meshes.size());
        REQUIRE(parallel->meshes.size() == 2);
        for (std::size_t m = 0; m < parallel->meshes.size(); ++m)
        {
            const auto& a = sequential->meshes[m];
            const auto& b = parallel->meshes[m];
            CHECK(b.name == a.name);
            REQUIRE(b.primitives.size() == a.primitives.size());
            for (std::size_t p = 0; p < a.primitives.size(); ++p)
            {
                CAPTURE(m);
                CAPTURE(p);
                CHECK_FALSE(b.primitives[p].mesh.vertices.empty());
                CHECK(sameMesh(b.primitives[p].mesh, a.primitives[p].mesh));
                CHECK(b.primitives[p].material == a.primitives[p].material);
            }
        }
        // Each primitive has its own data and material: the kinds tell the meshes apart (uvs, vertex colors, neither)
        for (std::size_t p = 0; p < parallel->meshes[0].primitives.size(); ++p)
        {
            CAPTURE(p);
            const auto& primitive = parallel->meshes[0].primitives[p];
            const auto& vertices = primitive.mesh.vertices;
            const bool hasUvs = std::ranges::any_of(vertices, [](const assets::Vertex& v) { return v.uv.x != 0.0f || v.uv.y != 0.0f; });
            const bool hasColors = std::ranges::any_of(vertices, [](const assets::Vertex& v) { return v.color.x != 1.0f; });
            CHECK(hasUvs == (p % 3 == 0));
            CHECK(hasColors == (p % 3 == 2));
            CHECK(primitive.material == p % 5);
        }

        REQUIRE(parallel->materials.size() == sequential->materials.size());
        for (std::size_t i = 0; i < parallel->materials.size(); ++i)
        {
            const auto& a = sequential->materials[i];
            const auto& b = parallel->materials[i];
            CHECK(b.name == a.name);
            CHECK(b.baseColorImage == a.baseColorImage);
            CHECK(b.metalRoughnessImage == a.metalRoughnessImage);
            CHECK(b.normalImage == a.normalImage);
            CHECK(b.occlusionImage == a.occlusionImage);
            CHECK(b.emissiveImage == a.emissiveImage);
        }
        REQUIRE(parallel->images.size() == sequential->images.size());
        REQUIRE(parallel->images.size() == 2); // The undecodable one is left out
        for (std::size_t i = 0; i < parallel->images.size(); ++i)
        {
            CHECK(parallel->images[i].name == sequential->images[i].name);
            CHECK(parallel->images[i].srgb == sequential->images[i].srgb);
            CHECK(parallel->images[i].encoded == sequential->images[i].encoded);
            CHECK(parallel->images[i].data.pixels == sequential->images[i].data.pixels);
            CHECK_FALSE(parallel->images[i].data.pixels.empty());
        }
    }

    TEST_CASE("the first primitive that fails to process is the error, as on the calling thread")
    {
        // A list of the four strip indices is no whole number of triangles; primitives 1 and 3 fail
        const auto bytes = document(R"json("meshes": [ { "name": "bad", "primitives": [
    { "attributes": { "POSITION": 0 }, "indices": 4 },
    { "attributes": { "POSITION": 0 }, "indices": 5 },
    { "attributes": { "POSITION": 0 }, "indices": 4 },
    { "attributes": { "POSITION": 0 }, "indices": 5 }
  ] } ],
  "nodes": [ { "mesh": 0 } ],
  "scenes": [ { "nodes": [0] } ])json");
        core::JobSystem jobs{ { .threads = 3 } };
        const auto sequential = assets::importGltf(bytes);
        const auto parallel = assets::importGltf(bytes, {}, {}, &jobs);
        REQUIRE_FALSE(sequential.has_value());
        REQUIRE_FALSE(parallel.has_value());
        CHECK(parallel.error().code == ErrorCode::InvalidData);
        CHECK(parallel.error().message == sequential.error().message);
        CHECK(parallel.error().message.contains("'bad_1'"));
    }
}

TEST_SUITE("assets::importObj")
{
    TEST_CASE("reads positions, normals and uvs into one mesh on the root")
    {
        const auto model = parseObj("v 0 0 0\nv 1 0 0\nv 0 1 0\nvt 0 0\nvt 1 0\nvt 0 1\nvn 0 0 1\nf 1/1/1 2/2/1 3/3/1\n", "tri");
        REQUIRE(model.has_value());
        CHECK(model->name == "tri");
        CHECK(model->nodes.empty());
        CHECK(model->rootMesh == 0);
        CHECK(model->rootRotation.w == 1.0f);
        REQUIRE(model->meshes.size() == 1);
        REQUIRE(model->meshes[0].primitives.size() == 1);
        CHECK(!model->meshes[0].primitives[0].material.has_value());

        const auto& mesh = model->meshes[0].primitives[0].mesh;
        CHECK(mesh.vertices.size() == 3);
        CHECK(mesh.indices.size() == 3);
        for (const auto& vertex : mesh.vertices)
            CHECK(same(vertex.normal, math::Float3{ 0, 0, 1 }));
    }

    TEST_CASE("flips v to a top-left origin")
    {
        const auto model = parseObj("v 0 0 0\nv 1 0 0\nv 0 1 0\nvt 0 0\nvt 1 0\nvt 0 1\nvn 0 0 1\nf 1/1/1 2/2/1 3/3/1\n");
        REQUIRE(model.has_value());
        for (const auto& vertex : model->meshes[0].primitives[0].mesh.vertices)
        {
            // The input uv equals the position; v comes out as 1 - y.
            CHECK(vertex.uv.x == doctest::Approx(vertex.position.x));
            CHECK(vertex.uv.y == doctest::Approx(1.0f - vertex.position.y));
        }
    }

    TEST_CASE("merges all shapes into one mesh")
    {
        const auto model = parseObj(
            "v 0 0 0\nv 1 0 0\nv 0 1 0\nv 0 0 1\nvn 0 0 1\n"
            "o first\nf 1//1 2//1 3//1\n"
            "o second\nf 1//1 3//1 4//1\n");
        REQUIRE(model.has_value());
        REQUIRE(model->meshes.size() == 1);
        CHECK(model->meshes[0].primitives[0].mesh.indices.size() == 6);
    }

    TEST_CASE("triangulates quads")
    {
        const auto model = parseObj("v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nvn 0 0 1\nf 1//1 2//1 3//1 4//1\n");
        REQUIRE(model.has_value());
        CHECK(model->meshes[0].primitives[0].mesh.indices.size() == 6);
    }

    TEST_CASE("generates flat normals for face corners without one")
    {
        const LogCapture log;
        const auto model = parseObj("v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n");
        REQUIRE(model.has_value());
        for (const auto& vertex : model->meshes[0].primitives[0].mesh.vertices)
            CHECK(vertex.normal.z == doctest::Approx(1.0f));
        CHECK(log.mentions("flat normals"));
    }

    TEST_CASE("rejects an OBJ without faces")
    {
        const auto model = parseObj("v 0 0 0\nv 1 0 0\n");
        REQUIRE(!model.has_value());
        CHECK(model.error().code == ErrorCode::InvalidData);
    }
}

TEST_SUITE("assets::importModel")
{
    TEST_CASE("reports a missing file")
    {
        const auto model = assets::importModel("no/such/model.gltf");
        REQUIRE(!model.has_value());
        CHECK(model.error().code == ErrorCode::FileNotFound);
    }

    TEST_CASE("rejects an unknown extension")
    {
        const test_support::TempFolder folder{ "aegis-model-import" };
        const auto path = folder.path() / "model.xyz";
        {
            std::ofstream file{ path };
            file << "x";
        }
        const auto model = assets::importModel(path);
        REQUIRE(!model.has_value());
        CHECK(model.error().code == ErrorCode::UnsupportedFormat);
    }

    TEST_CASE("imports a file by its extension")
    {
        const test_support::TempFolder folder{ "aegis-model-import" };
        const auto path = folder.path() / "triangle.OBJ";
        {
            std::ofstream file{ path };
            file << "v 0 0 0\nv 1 0 0\nv 0 1 0\nvn 0 0 1\nf 1//1 2//1 3//1\n";
        }
        const auto model = assets::importModel(path);
        REQUIRE(model.has_value());
        CHECK(model->name == "triangle");
    }

    // Imports a file 'name' with the content 'text'.
    auto importText(std::string_view name, std::string_view text) -> std::expected<assets::ModelData, assets::Error>
    {
        const test_support::TempFolder folder{ "aegis-model-import" };
        const auto path = folder.path() / name;
        std::ofstream{ path, std::ios::binary } << text;
        return assets::importModel(path);
    }

    TEST_CASE("an OBJ face index past its array is InvalidData naming the file")
    {
        constexpr std::string_view data{ "v 0 0 0\nv 1 0 0\nv 1 1 0\nv 0 1 0\nvt 0 0\nvn 0 0 1\n" };
        std::string text;
        SUBCASE("no data at all")
        {
            text = "f 1 2 99999\n";
        }
        SUBCASE("a position")
        {
            text = std::format("{}f 1/1/1 2/1/1 5/1/1\n", data);
        }
        SUBCASE("a texture coordinate")
        {
            text = std::format("{}f 1/1/1 2/2/1 3/1/1\n", data);
        }
        SUBCASE("a normal")
        {
            text = std::format("{}f 1/1/1 2/1/1 3/1/2\n", data);
        }
        // tinyobjloader drops this face: the one before it would import alone
        SUBCASE("a quad with one bad corner")
        {
            text = std::format("{}f 1/1/1 2/1/1 3/1/1\nf 1/1/1 2/1/1 3/1/1 5/1/1\n", data);
        }
        // Dropped too, as the position is not read yet when the face's group ends
        SUBCASE("a quad of an earlier group than its position")
        {
            text = std::format("{}f 1/1/1 2/1/1 3/1/1\nf 1/1/1 2/1/1 3/1/1 5/1/1\ng next\nv 2 2 0\n", data);
        }

        const auto model = importText("broken.obj", text);
        REQUIRE_FALSE(model);
        CHECK(model.error().code == ErrorCode::InvalidData);
        CHECK(model.error().message.contains("broken.obj"));
    }

    // A glTF whose mesh "tri" draws three positions, without indices, from a buffer that holds 64 bytes:
    //   0: three positions    36: the sparse indices 1 and 2 (unsigned short)    40: their two positions
    auto triangleGltf(std::string_view bufferViews, std::string_view accessors, std::string_view attributes = R"json("POSITION": 0)json",
        std::size_t byteLength = 64) -> std::string
    {
        std::vector<std::uint8_t> bytes;
        const auto put = [&bytes](auto value) {
            const auto raw = std::bit_cast<std::array<std::uint8_t, sizeof(value)>>(value);
            bytes.insert(bytes.end(), raw.begin(), raw.end());
        };
        for (const auto value : { 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f })
            put(value);
        put(std::uint16_t{ 1 });
        put(std::uint16_t{ 2 });
        for (const auto value : { 3.0f, 0.0f, 0.0f, 0.0f, 3.0f, 0.0f })
            put(value);
        return std::format(R"json({{ "asset": {{ "version": "2.0" }},
  "buffers": [ {{ "byteLength": {}, "uri": "data:application/octet-stream;base64,{}" }} ],
  "bufferViews": [ {} ],
  "accessors": [ {} ],
  "meshes": [ {{ "name": "tri", "primitives": [ {{ "attributes": {{ {} }} }} ] }} ],
  "nodes": [ {{ "mesh": 0 }} ],
  "scenes": [ {{ "nodes": [0] }} ] }})json",
            byteLength, base64(bytes), bufferViews, accessors, attributes);
    }

    TEST_CASE("a glTF accessor past its data is InvalidData naming the file and the primitive")
    {
        constexpr std::string_view positions{ R"json({ "bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3" })json" };
        // The views of the sparse accessors below: the base positions, the indices and the values
        constexpr std::string_view sparseViews{ R"json({ "buffer": 0, "byteLength": 36 }, { "buffer": 0, "byteOffset": 36, "byteLength": 4 },
    { "buffer": 0, "byteOffset": 40, "byteLength": 24 })json" };
        std::string text;
        SUBCASE("a view past its buffer")
        {
            text = triangleGltf(R"json({ "buffer": 0, "byteOffset": 32, "byteLength": 36 })json", positions);
        }
        SUBCASE("a view past the bytes its buffer holds, within its byteLength")
        {
            text = triangleGltf(R"json({ "buffer": 0, "byteOffset": 32, "byteLength": 36 })json", positions, R"json("POSITION": 0)json", 68);
        }
        SUBCASE("a view whose offset and length overflow")
        {
            text = triangleGltf(R"json({ "buffer": 0, "byteOffset": 18446744073709551612, "byteLength": 36 })json", positions);
        }
        SUBCASE("a missing view")
        {
            text = triangleGltf(R"json({ "buffer": 0, "byteLength": 36 })json", R"json({ "bufferView": 1, "componentType": 5126, "count": 3, "type": "VEC3" })json");
        }
        SUBCASE("a view of a missing buffer")
        {
            text = triangleGltf(R"json({ "buffer": 1, "byteLength": 36 })json", positions);
        }
        SUBCASE("an accessor past its view")
        {
            text = triangleGltf(R"json({ "buffer": 0, "byteLength": 35 })json", positions);
        }
        SUBCASE("an accessor whose stride takes it past its view")
        {
            text = triangleGltf(R"json({ "buffer": 0, "byteLength": 43, "byteStride": 16 })json", positions);
        }
        SUBCASE("an accessor whose offset is past its view")
        {
            text = triangleGltf(R"json({ "buffer": 0, "byteLength": 36 })json",
                R"json({ "bufferView": 0, "byteOffset": 40, "componentType": 5126, "count": 3, "type": "VEC3" })json");
        }
        SUBCASE("an accessor whose offset and size overflow")
        {
            text = triangleGltf(R"json({ "buffer": 0, "byteLength": 36 })json",
                R"json({ "bufferView": 0, "byteOffset": 18446744073709551580, "componentType": 5126, "count": 3, "type": "VEC3" })json");
        }
        SUBCASE("a huge count")
        {
            text = triangleGltf(R"json({ "buffer": 0, "byteLength": 36 })json",
                R"json({ "bufferView": 0, "componentType": 5126, "count": 4611686018427387904, "type": "VEC3" })json");
        }
        SUBCASE("a huge count of elements without a stride")
        {
            text = triangleGltf(R"json({ "buffer": 0, "byteLength": 36, "byteStride": 0 })json",
                R"json({ "bufferView": 0, "componentType": 5126, "count": 4611686018427387904, "type": "VEC3" })json");
        }
        SUBCASE("sparse indices past their view")
        {
            text = triangleGltf(sparseViews, R"json({ "bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3", "sparse": { "count": 2,
    "indices": { "bufferView": 1, "byteOffset": 2, "componentType": 5123 }, "values": { "bufferView": 2 } } })json");
        }
        SUBCASE("sparse values past their view")
        {
            text = triangleGltf(sparseViews, R"json({ "bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3", "sparse": { "count": 2,
    "indices": { "bufferView": 1, "componentType": 5123 }, "values": { "bufferView": 2, "byteOffset": 4 } } })json");
        }
        SUBCASE("sparse values past their view, without a base view")
        {
            text = triangleGltf(sparseViews, R"json({ "componentType": 5126, "count": 3, "type": "VEC3", "sparse": { "count": 2,
    "indices": { "bufferView": 1, "componentType": 5123 }, "values": { "bufferView": 2, "byteOffset": 4 } } })json");
        }

        const auto model = importText("broken.gltf", text);
        REQUIRE_FALSE(model);
        CHECK(model.error().code == ErrorCode::InvalidData);
        CHECK(model.error().message.contains("broken.gltf"));
        CHECK(model.error().message.contains("'tri_0': POSITION"));
    }

    TEST_CASE("a glTF accessor that ends with its data imports")
    {
        constexpr std::string_view positions{ R"json({ "bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3" })json" };
        std::string text;
        SUBCASE("packed")
        {
            text = triangleGltf(R"json({ "buffer": 0, "byteLength": 36 })json", positions);
        }
        // The last element needs its 12 bytes, not the stride's 16
        SUBCASE("with a stride")
        {
            text = triangleGltf(R"json({ "buffer": 0, "byteOffset": 20, "byteLength": 44, "byteStride": 16 })json", positions);
        }
        SUBCASE("with a second accessor of no elements")
        {
            text = triangleGltf(R"json({ "buffer": 0, "byteLength": 36 })json",
                std::format(R"json({}, {{ "bufferView": 0, "byteOffset": 36, "componentType": 5126, "count": 0, "type": "VEC2" }})json", positions),
                R"json("POSITION": 0, "TEXCOORD_0": 1)json");
        }
        const auto model = importText("whole.gltf", text);
        REQUIRE(model);
        CHECK(model->meshes.at(0).primitives.at(0).mesh.vertices.size() == 3);
    }

    TEST_CASE("a sparse glTF accessor without a base view reads zeros and its sparse values")
    {
        const auto model = importText("sparse.gltf", triangleGltf(R"json({ "buffer": 0, "byteOffset": 36, "byteLength": 4 }, { "buffer": 0, "byteOffset": 40, "byteLength": 24 })json",
                                                         R"json({ "componentType": 5126, "count": 3, "type": "VEC3", "sparse": { "count": 2,
    "indices": { "bufferView": 0, "componentType": 5123 }, "values": { "bufferView": 1 } } })json"));
        REQUIRE(model);
        const auto& vertices = model->meshes.at(0).primitives.at(0).mesh.vertices;
        REQUIRE(vertices.size() == 3);
        for (const auto& position : { math::Float3{ 0, 0, 0 }, math::Float3{ 3, 0, 0 }, math::Float3{ 0, 3, 0 } })
            CHECK(std::ranges::any_of(vertices, [&](const assets::Vertex& v) { return same(v.position, position); }));
    }

    TEST_CASE("a glTF image whose view's offset and length overflow is left out with a warning")
    {
        const LogCapture log;
        auto text = triangleGltf(R"json({ "buffer": 0, "byteLength": 36 }, { "buffer": 0, "byteOffset": 18446744073709551612, "byteLength": 36 })json",
            R"json({ "bufferView": 0, "componentType": 5126, "count": 3, "type": "VEC3" })json");
        text.replace(text.find(R"json("POSITION": 0 })json"), std::string_view{ R"json("POSITION": 0 })json" }.size(), R"json("POSITION": 0 }, "material": 0)json");
        text.insert(text.find(R"json("nodes")json"), R"json("images": [ { "name": "broken", "bufferView": 1, "mimeType": "image/png" } ], "textures": [ { "source": 0 } ],
  "materials": [ { "normalTexture": { "index": 0 } } ],
  )json");
        const auto model = importText("image.gltf", text);
        REQUIRE(model);
        CHECK(model->images.empty());
        CHECK_FALSE(model->materials.at(0).normalImage.has_value());
        CHECK(log.mentions("glTF image 'broken': buffer view 1 runs past its buffer"));
    }
}

namespace
{
// A scratch folder that removes itself, for the files modelImages reads.
struct ScratchFolder
{
    std::filesystem::path path;

    ScratchFolder()
    {
        static std::atomic<int> counter{ 0 };
        path = std::filesystem::temp_directory_path() / std::format("aegis-model-images-test-{}-{}", assets::AssetId::generate().toString(), counter++);
        std::filesystem::create_directories(path);
    }
    ~ScratchFolder()
    {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
    ScratchFolder(const ScratchFolder&) = delete;
    auto operator=(const ScratchFolder&) -> ScratchFolder& = delete;

    auto write(std::string_view name, std::span<const std::byte> bytes) const -> std::filesystem::path
    {
        const auto file = path / name;
        std::ofstream{ file, std::ios::binary }.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
        return file;
    }
    auto write(std::string_view name, std::string_view text) const -> std::filesystem::path
    {
        return write(name, std::as_bytes(std::span{ text }));
    }
};

// A .glb of the JSON chunk 'json' and the binary chunk 'bin', each padded to 4 bytes.
auto glb(std::string json, std::vector<std::byte> bin) -> std::vector<std::byte>
{
    json.resize((json.size() + 3) / 4 * 4, ' ');
    bin.resize((bin.size() + 3) / 4 * 4);
    std::vector<std::byte> bytes;
    const auto put = [&bytes](std::uint32_t value) {
        const auto raw = std::bit_cast<std::array<std::byte, 4>>(value);
        bytes.insert(bytes.end(), raw.begin(), raw.end());
    };
    put(0x46546C67); // "glTF"
    put(2);
    put(static_cast<std::uint32_t>(12 + 8 + json.size() + 8 + bin.size()));
    put(static_cast<std::uint32_t>(json.size()));
    put(0x4E4F534A); // "JSON"
    const auto text = std::as_bytes(std::span{ json });
    bytes.insert(bytes.end(), text.begin(), text.end());
    put(static_cast<std::uint32_t>(bin.size()));
    put(0x004E4942); // "BIN"
    bytes.insert(bytes.end(), bin.begin(), bin.end());
    return bytes;
}

// The URIs of a model's external images, as its import records them.
auto externalUris(const assets::ModelData& model) -> std::vector<std::string>
{
    return model.images | std::views::filter([](const auto& image) { return !image.uri.empty(); }) | std::views::transform(&assets::ModelImage::uri) | std::ranges::to<std::vector>();
}
}

TEST_SUITE("assets::modelImages")
{
    TEST_CASE("gives the external images of a .gltf as its import records them")
    {
        const ScratchFolder folder;
        const auto bytes = singleMesh(std::format(R"json({}, "material": 0)json", listPrimitive),
            std::format(R"json("images": [ {{ "uri": "textures/albedo.png" }}, {{ "uri": "normal%20map.png" }}, {{ "uri": "{}" }} ],
  "textures": [ {{ "source": 0 }}, {{ "source": 1 }}, {{ "source": 2 }} ],
  "materials": [ {{ "pbrMetallicRoughness": {{ "baseColorTexture": {{ "index": 0 }} }}, "normalTexture": {{ "index": 1 }},
    "occlusionTexture": {{ "index": 2 }} }} ])json",
                pngDataUri()));
        const auto path = folder.write("Helmet.gltf", bytes);

        const auto images = assets::modelImages(path);
        REQUIRE(images);
        CHECK(*images == std::vector<std::string>{ "textures/albedo.png", "normal map.png" });
        const auto model = assets::importModel(path);
        REQUIRE(model);
        CHECK(externalUris(*model) == *images);
    }

    TEST_CASE("reads none of a .gltf's buffers")
    {
        const ScratchFolder folder;
        const auto path = folder.write("Helmet.gltf", R"json({ "asset": { "version": "2.0" },
  "buffers": [ { "byteLength": 4, "uri": "missing.bin" } ],
  "bufferViews": [ { "buffer": 0, "byteLength": 4 } ],
  "images": [ { "uri": "albedo.png" }, { "bufferView": 0, "mimeType": "image/png" } ] })json");

        CHECK(assets::modelImages(path) == std::vector<std::string>{ "albedo.png" });
        const auto model = assets::importModel(path); // The import reads the buffer, which does not exist
        REQUIRE_FALSE(model);
        CHECK(model.error().code == ErrorCode::FileNotFound);
    }

    TEST_CASE("gives the external images of a .glb from its JSON chunk, leaving out the ones in its binary chunk")
    {
        const ScratchFolder folder;
        const auto bin = std::as_bytes(std::span{ pngBytes }) | std::ranges::to<std::vector>();
        const auto json = std::format(R"json({{ "asset": {{ "version": "2.0" }},
  "buffers": [ {{ "byteLength": {0} }} ],
  "bufferViews": [ {{ "buffer": 0, "byteLength": {0} }} ],
  "images": [ {{ "uri": "../textures/albedo.png" }}, {{ "bufferView": 0, "mimeType": "image/png" }}, {{ "uri": "normal.png" }} ] }})json",
            bin.size());
        const auto path = folder.write("Helmet.GLB", glb(json, bin));

        CHECK(assets::modelImages(path) == std::vector<std::string>{ "../textures/albedo.png", "normal.png" });
    }

    TEST_CASE("an .obj has none, though its .mtl names textures: its import reads no .mtl")
    {
        const ScratchFolder folder;
        folder.write("crate.mtl", "newmtl wood\nmap_Kd wood.png\nmap_Bump wood_normal.png\n");
        const auto path = folder.write("crate.obj", "mtllib crate.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nvn 0 0 1\nusemtl wood\nf 1//1 2//1 3//1\n");

        const auto images = assets::modelImages(path);
        REQUIRE(images);
        CHECK(images->empty());
        const auto model = assets::importModel(path);
        REQUIRE(model);
        CHECK(model->images.empty());
    }

    TEST_CASE("lists the images of a file that requires the emissive strength extension")
    {
        const ScratchFolder folder;
        const auto images = assets::modelImages(folder.write("lamp.gltf", R"json({ "asset": { "version": "2.0" },
  "extensionsUsed": [ "KHR_materials_emissive_strength" ], "extensionsRequired": [ "KHR_materials_emissive_strength" ],
  "images": [ { "uri": "lamp.png" } ] })json"));
        REQUIRE(images.has_value());
        CHECK(*images == std::vector<std::string>{ "lamp.png" });
    }

    TEST_CASE("reports a missing file, an unknown extension and a file it cannot parse")
    {
        const ScratchFolder folder;
        const auto missing = assets::modelImages(folder.path / "missing.gltf");
        REQUIRE_FALSE(missing);
        CHECK(missing.error().code == ErrorCode::FileNotFound);

        const auto unknown = assets::modelImages(folder.write("model.xyz", "x"));
        REQUIRE_FALSE(unknown);
        CHECK(unknown.error().code == ErrorCode::UnsupportedFormat);

        const auto broken = assets::modelImages(folder.write("broken.gltf", "this is not glTF"));
        REQUIRE_FALSE(broken);
        CHECK(broken.error().code == ErrorCode::DecodeFailed);

        // Cut inside its JSON chunk
        const auto whole = glb(R"({ "asset": { "version": "2.0" } })", {});
        const auto truncated = assets::modelImages(folder.write("truncated.glb", std::span{ whole }.first(24)));
        REQUIRE_FALSE(truncated);
        CHECK(truncated.error().code == ErrorCode::DecodeFailed);
    }
}

TEST_SUITE("assets::applyEmbeddedImageSettings")
{
    // A material with an embedded albedo, an embedded normal map and an external occlusion map.
    auto texturedModel() -> assets::ModelData
    {
        const auto bytes = singleMesh(std::format(R"json({}, "material": 0)json", listPrimitive),
            std::format(R"json("images": [ {{ "name": "albedo", "uri": "{0}" }}, {{ "name": "normal", "uri": "{0}" }}, {{ "uri": "occlusion.png" }} ],
  "textures": [ {{ "source": 0 }}, {{ "source": 1 }}, {{ "source": 2 }} ],
  "materials": [ {{ "pbrMetallicRoughness": {{ "baseColorTexture": {{ "index": 0 }} }}, "normalTexture": {{ "index": 1 }},
    "occlusionTexture": {{ "index": 2 }} }} ])json",
                pngDataUri()));
        auto model = assets::importGltf(bytes);
        REQUIRE(model.has_value());
        REQUIRE(model->images.size() == 3);
        return std::move(*model);
    }

    TEST_CASE("embedded images are keyed by name and external ones have no key")
    {
        const auto model = texturedModel();
        assets::SubAssetKeys keys;
        const auto imageKeys = assets::embeddedImageKeys(model, keys);
        REQUIRE(imageKeys.has_value());
        CHECK(*imageKeys == std::vector<std::string>{ "Texture/albedo", "Texture/normal", "" });
    }

    TEST_CASE("an embedded normal map reads as linear by default")
    {
        auto model = texturedModel();
        assets::SubAssetKeys keys;
        const auto imageKeys = assets::embeddedImageKeys(model, keys);
        REQUIRE(imageKeys.has_value());
        assets::applyEmbeddedImageSettings(assets::Sidecar{}, *imageKeys, model);
        CHECK_FALSE(assets::textureSrgb(model.images[1].settings, model.images[1].srgb));
        CHECK(assets::textureSrgb(model.images[0].settings, model.images[0].srgb));
    }

    TEST_CASE("an embedded normal map reads as sRGB when its entry says so")
    {
        auto model = texturedModel();
        assets::Sidecar sidecar;
        sidecar.id = assets::AssetId{ 1 };
        sidecar.partSettings["Texture/normal"].srgb = true;
        sidecar.partSettings["Texture/albedo"].srgb = false;
        assets::SubAssetKeys keys;
        const auto imageKeys = assets::embeddedImageKeys(model, keys);
        REQUIRE(imageKeys.has_value());
        assets::applyEmbeddedImageSettings(sidecar, *imageKeys, model);
        CHECK(assets::textureSrgb(model.images[1].settings, model.images[1].srgb));
        CHECK_FALSE(assets::textureSrgb(model.images[0].settings, model.images[0].srgb));
        CHECK(model.images[2].settings == assets::ImportSettings{}); // External: its own sidecar has its settings
    }
}
