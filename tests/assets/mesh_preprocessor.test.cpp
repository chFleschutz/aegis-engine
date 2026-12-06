#include <doctest/doctest.h>

import std;
import aegis.assets.data;
import aegis.math;

namespace math = aegis::math;

namespace
{
using aegis::assets::ErrorCode;
using aegis::assets::MeshPreprocessor;

// Two triangles of a unit quad, unindexed: 6 corners, 4 distinct vertices.
auto quad() -> MeshPreprocessor::Input
{
    MeshPreprocessor::Input input;
    const std::vector<math::Float3> corners{
        { 0, 0, 0 },
        { 1, 0, 0 },
        { 1, 1, 0 },
        { 0, 0, 0 },
        { 1, 1, 0 },
        { 0, 1, 0 },
    };
    input.positions = corners;
    input.normals.assign(corners.size(), math::Float3{ 0, 0, 1 });
    return input;
}

// Signed area (z of the cross product, halved) of each output triangle, in the XY plane.
// Positive is counterclockwise seen from +Z.
auto signedAreas(const aegis::assets::MeshData& mesh) -> std::vector<float>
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

TEST_SUITE("assets::MeshPreprocessor")
{
    TEST_CASE("merges identical vertices and indexes them")
    {
        auto mesh = MeshPreprocessor::process(quad());
        REQUIRE(mesh.has_value());
        CHECK(mesh->vertices.size() == 4);
        CHECK(mesh->indices.size() == 6);
        for (const auto index : mesh->indices)
            CHECK(index < mesh->vertices.size());
    }

    TEST_CASE("meshlets cover every triangle exactly once")
    {
        auto mesh = MeshPreprocessor::process(quad());
        REQUIRE(mesh.has_value());
        REQUIRE(!mesh->meshlets.empty());

        std::size_t triangles{ 0 };
        for (const auto& meshlet : mesh->meshlets)
            triangles += meshlet.primitiveCount;
        CHECK(triangles == mesh->indices.size() / 3);
        CHECK(mesh->meshletPrimitives.size() == 3 * triangles);
    }

    TEST_CASE("the bounding sphere contains every vertex")
    {
        auto mesh = MeshPreprocessor::process(quad());
        REQUIRE(mesh.has_value());
        for (const auto& vertex : mesh->vertices)
            CHECK(math::length(vertex.position - mesh->bounds.center) <= mesh->bounds.radius + 1e-4f);
    }

    TEST_CASE("missing uvs and colors get defaults")
    {
        auto mesh = MeshPreprocessor::process(quad());
        REQUIRE(mesh.has_value());
        for (const auto& vertex : mesh->vertices)
        {
            CHECK(vertex.uv.x == 0.0f);
            CHECK(vertex.uv.y == 0.0f);
            CHECK(vertex.color.x == 1.0f);
            CHECK(vertex.color.z == 1.0f);
        }
    }

    TEST_CASE("an indexed mesh keeps its triangles")
    {
        MeshPreprocessor::Input input;
        input.positions = { { 0, 0, 0 }, { 1, 0, 0 }, { 1, 1, 0 }, { 0, 1, 0 } };
        input.normals.assign(4, math::Float3{ 0, 0, 1 });
        input.indices = { 0, 1, 2, 0, 2, 3 };

        auto mesh = MeshPreprocessor::process(input);
        REQUIRE(mesh.has_value());
        CHECK(mesh->vertices.size() == 4);
        CHECK(mesh->indices.size() == 6);
    }

    TEST_CASE("a triangle strip becomes a list with one winding")
    {
        // A 2x1 ribbon in strip order: 6 vertices, 4 clockwise triangles. Read as a list, the same
        // indices would give 2 triangles of opposite winding.
        MeshPreprocessor::Input input;
        input.positions = { { 0, 0, 0 }, { 0, 1, 0 }, { 1, 0, 0 }, { 1, 1, 0 }, { 2, 0, 0 }, { 2, 1, 0 } };
        input.normals.assign(6, math::Float3{ 0, 0, -1 });
        input.topology = MeshPreprocessor::Topology::TriangleStrip;

        SUBCASE("unindexed") {}
        SUBCASE("indexed")
        {
            input.indices = { 0, 1, 2, 3, 4, 5 };
        }

        auto mesh = MeshPreprocessor::process(input);
        REQUIRE(mesh.has_value());
        const auto areas = signedAreas(*mesh);
        CHECK(areas.size() == 4);
        for (const auto area : areas)
            CHECK(area == doctest::Approx(-0.5f));
    }

    TEST_CASE("a triangle fan becomes a list around its first vertex")
    {
        MeshPreprocessor::Input input;
        input.positions = { { 0, 0, 0 }, { 1, 0, 0 }, { 1, 1, 0 }, { 0, 1, 0 }, { -1, 1, 0 } };
        input.normals.assign(5, math::Float3{ 0, 0, 1 });
        input.indices = { 0, 1, 2, 3, 4 };
        input.topology = MeshPreprocessor::Topology::TriangleFan;

        auto mesh = MeshPreprocessor::process(input);
        REQUIRE(mesh.has_value());
        const auto areas = signedAreas(*mesh);
        CHECK(areas.size() == 3);
        for (const auto area : areas)
            CHECK(area == doctest::Approx(0.5f));
    }

    TEST_CASE("generates flat normals when the input has none")
    {
        // An indexed quad whose two triangles share two vertices: flat normals split them from the other triangle's.
        MeshPreprocessor::Input input;
        input.positions = { { 0, 0, 0 }, { 1, 0, 0 }, { 1, 1, 0 }, { 0, 1, 1 } };
        input.indices = { 0, 1, 2, 0, 2, 3 };

        auto mesh = MeshPreprocessor::process(input);
        REQUIRE(mesh.has_value());
        CHECK(mesh->vertices.size() == 6);
        REQUIRE(mesh->indices.size() == 6);
        for (std::size_t i = 0; i < mesh->indices.size(); i += 3)
        {
            const auto& a = mesh->vertices[mesh->indices[i + 0]];
            const auto& b = mesh->vertices[mesh->indices[i + 1]];
            const auto& c = mesh->vertices[mesh->indices[i + 2]];
            const auto expected = math::normalize(math::cross(b.position - a.position, c.position - a.position));
            for (const auto* vertex : { &a, &b, &c })
            {
                CHECK(vertex->normal.x == doctest::Approx(expected.x));
                CHECK(vertex->normal.y == doctest::Approx(expected.y));
                CHECK(vertex->normal.z == doctest::Approx(expected.z));
            }
        }
    }

    TEST_CASE("a degenerate triangle gets a unit normal")
    {
        MeshPreprocessor::Input input;
        input.positions = { { 0, 0, 0 }, { 1, 0, 0 }, { 2, 0, 0 } };

        auto mesh = MeshPreprocessor::process(input);
        REQUIRE(mesh.has_value());
        for (const auto& vertex : mesh->vertices)
            CHECK(math::length(vertex.normal) == doctest::Approx(1.0f));
    }

    TEST_CASE("keeps authored tangents")
    {
        auto input = quad();
        input.tangents.assign(input.positions.size(), math::Float4{ 0, 1, 0, -1 });

        auto mesh = MeshPreprocessor::process(input);
        REQUIRE(mesh.has_value());
        CHECK(mesh->vertices.size() == 4);
        for (const auto& vertex : mesh->vertices)
        {
            CHECK(vertex.tangent.x == 0.0f);
            CHECK(vertex.tangent.y == 1.0f);
            CHECK(vertex.tangent.z == 0.0f);
            CHECK(vertex.tangent.w == -1.0f);
        }
    }

    TEST_CASE("generates MikkTSpace tangents from the uvs")
    {
        // An indexed quad facing +Z, its uv origin at the top left (v runs down the image, opposite to y), as glTF's.
        // The tangent follows u; the bitangent cross(normal, tangent) * w follows the image's up, which is +y here.
        MeshPreprocessor::Input input;
        input.positions = { { 0, 0, 0 }, { 1, 0, 0 }, { 1, 1, 0 }, { 0, 1, 0 } };
        input.normals.assign(4, math::Float3{ 0, 0, 1 });
        input.indices = { 0, 1, 2, 0, 2, 3 };

        SUBCASE("u along +x: the tangent is +x with w = 1")
        {
            input.uvs = { { 0, 1 }, { 1, 1 }, { 1, 0 }, { 0, 0 } };
            auto mesh = MeshPreprocessor::process(input);
            REQUIRE(mesh.has_value());
            CHECK(mesh->vertices.size() == 4); // The unindexed corners weld again
            for (const auto& vertex : mesh->vertices)
            {
                CHECK(vertex.tangent.x == doctest::Approx(1.0f));
                CHECK(vertex.tangent.y == doctest::Approx(0.0f));
                CHECK(vertex.tangent.z == doctest::Approx(0.0f));
                CHECK(vertex.tangent.w == 1.0f);
            }
        }

        SUBCASE("u mirrored along -x: the tangent is -x with w = -1")
        {
            input.uvs = { { 1, 1 }, { 0, 1 }, { 0, 0 }, { 1, 0 } };
            auto mesh = MeshPreprocessor::process(input);
            REQUIRE(mesh.has_value());
            CHECK(mesh->vertices.size() == 4);
            for (const auto& vertex : mesh->vertices)
            {
                CHECK(vertex.tangent.x == doctest::Approx(-1.0f));
                CHECK(vertex.tangent.y == doctest::Approx(0.0f));
                CHECK(vertex.tangent.z == doctest::Approx(0.0f));
                CHECK(vertex.tangent.w == -1.0f);
            }
        }
    }

    TEST_CASE("a vertex in triangles of opposite handedness splits")
    {
        // The second triangle's v runs up instead of down: its bitangent sign is the first's opposite, so the two
        // shared vertices get two tangents each.
        MeshPreprocessor::Input input;
        input.positions = { { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 }, { 1, 1, 0 } };
        input.normals.assign(4, math::Float3{ 0, 0, 1 });
        input.uvs = { { 0, 1 }, { 1, 1 }, { 0, 0 }, { 1, 2 } };
        input.indices = { 0, 1, 2, 1, 3, 2 };

        auto mesh = MeshPreprocessor::process(input);
        REQUIRE(mesh.has_value());
        CHECK(mesh->vertices.size() == 6);
        const auto mirrored = std::ranges::count_if(mesh->vertices, [](const auto& vertex) { return vertex.tangent.w < 0.0f; });
        CHECK(mirrored == 3);
    }

    TEST_CASE("a mesh without uvs gets unit tangents perpendicular to its normals")
    {
        // One triangle per normal: tilted, along each axis both ways, and a zero normal (counts as +Z).
        const std::vector<math::Float3> normals{
            math::normalize(math::Float3{ 1, 2, 3 }),
            { 0, 0, 1 },
            { 0, 0, -1 },
            { 1, 0, 0 },
            { 0, -1, 0 },
            math::normalize(math::Float3{ -0.3f, 0.1f, -0.9f }),
            { 0, 0, 0 },
        };
        MeshPreprocessor::Input input;
        for (std::size_t i = 0; i < normals.size(); ++i)
        {
            const auto offset = static_cast<float>(i);
            input.positions.insert(input.positions.end(), { { offset, 0, 0 }, { offset + 1, 0, 0 }, { offset, 1, 0 } });
            input.normals.insert(input.normals.end(), 3, normals[i]);
        }

        auto mesh = MeshPreprocessor::process(input);
        REQUIRE(mesh.has_value());
        for (const auto& vertex : mesh->vertices)
        {
            const auto tangent = vertex.tangent.xyz();
            CHECK(math::length(tangent) == doctest::Approx(1.0f));
            CHECK(math::dot(tangent, vertex.normal) == doctest::Approx(0.0f));
            CHECK(vertex.tangent.w == 1.0f);
        }
    }

    TEST_CASE("authored tangents are ignored without normals")
    {
        // glTF: tangents belong to the authored normals; flat normals get generated tangents.
        MeshPreprocessor::Input input;
        input.positions = { { 0, 0, 0 }, { 1, 0, 0 }, { 0, 1, 0 } };
        input.tangents.assign(3, math::Float4{ 0, 0, 1, 1 });

        auto mesh = MeshPreprocessor::process(input);
        REQUIRE(mesh.has_value());
        for (const auto& vertex : mesh->vertices)
            CHECK(math::dot(vertex.tangent.xyz(), vertex.normal) == doctest::Approx(0.0f));
    }

    TEST_CASE("rejects meshlet limits the mesh shader cannot hold")
    {
        // The mesh shader declares at most 64 vertices and 126 primitives per meshlet; a larger meshlet
        // would be undefined behavior on the GPU, and a count above 255 would wrap in the uint8 fields.
        const auto rejects = [](std::size_t maxVertices, std::size_t maxTriangles) {
            auto input = quad();
            input.maxVerticesPerMeshlet = maxVertices;
            input.maxTrianglesPerMeshlet = maxTriangles;
            auto result = MeshPreprocessor::process(input);
            return !result.has_value() && result.error().code == ErrorCode::InvalidData;
        };

        CHECK(rejects(64, 128)); // meshoptimizer's usual 128 triangles
        CHECK(rejects(64, 127));
        CHECK(rejects(65, 126));
        CHECK(rejects(256, 126));
        CHECK(rejects(64, 0));
        CHECK(rejects(0, 126));
        CHECK(rejects(2, 126)); // meshoptimizer needs room for a triangle's 3 vertices
    }

    TEST_CASE("accepts smaller meshlet limits")
    {
        auto input = quad();
        input.maxVerticesPerMeshlet = 32;
        input.maxTrianglesPerMeshlet = 32;
        auto mesh = MeshPreprocessor::process(input);
        REQUIRE(mesh.has_value());
        for (const auto& meshlet : mesh->meshlets)
        {
            CHECK(meshlet.vertexCount <= 32);
            CHECK(meshlet.primitiveCount <= 32);
        }
    }

    TEST_CASE("rejects input it cannot turn into triangles")
    {
        SUBCASE("no positions")
        {
            auto result = MeshPreprocessor::process({});
            REQUIRE(!result.has_value());
            CHECK(result.error().code == ErrorCode::InvalidData);
        }

        SUBCASE("a normal count that does not match the positions")
        {
            auto input = quad();
            input.normals.pop_back();
            auto result = MeshPreprocessor::process(input);
            REQUIRE(!result.has_value());
            CHECK(result.error().code == ErrorCode::InvalidData);
        }

        SUBCASE("a tangent count that does not match the positions")
        {
            auto input = quad();
            input.tangents.assign(input.positions.size() - 1, math::Float4{ 1, 0, 0, 1 });
            auto result = MeshPreprocessor::process(input);
            REQUIRE(!result.has_value());
            CHECK(result.error().code == ErrorCode::InvalidData);
        }

        SUBCASE("an index count that is not a multiple of 3")
        {
            auto input = quad();
            input.indices = { 0, 1, 2, 3 };
            auto result = MeshPreprocessor::process(input);
            REQUIRE(!result.has_value());
            CHECK(result.error().code == ErrorCode::InvalidData);
        }

        SUBCASE("a strip with fewer than 3 indices")
        {
            auto input = quad();
            input.indices = { 0, 1 };
            input.topology = MeshPreprocessor::Topology::TriangleStrip;
            auto result = MeshPreprocessor::process(input);
            REQUIRE(!result.has_value());
            CHECK(result.error().code == ErrorCode::InvalidData);
        }

        SUBCASE("an index past the last vertex")
        {
            auto input = quad();
            input.indices = { 0, 1, 6 };
            auto result = MeshPreprocessor::process(input);
            REQUIRE(!result.has_value());
            CHECK(result.error().code == ErrorCode::InvalidData);
        }
    }
}
