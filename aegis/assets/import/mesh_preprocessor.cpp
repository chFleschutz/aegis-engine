module;
#include <meshoptimizer.h>
#include <mikktspace.h>

module aegis.assets.importers;
import std;
import aegis.assets.data;
import aegis.math;

namespace aegis::assets
{
namespace
{
auto interleave(const MeshPreprocessor::Input& input) -> std::vector<Vertex>
{
    std::vector<Vertex> vertices(input.positions.size());
    for (std::size_t i = 0; i < input.positions.size(); ++i)
    {
        vertices[i].position = input.positions[i];
        vertices[i].normal = input.normals[i];
        vertices[i].uv = i < input.uvs.size() ? input.uvs[i] : math::Float2{ 0.0f };
        vertices[i].color = i < input.colors.size() ? input.colors[i] : math::Float3{ 1.0f };
        vertices[i].tangent = input.tangents[i];
    }
    return vertices;
}

auto validate(const MeshPreprocessor::Input& input) -> std::expected<void, Error>
{
    // The mesh shader's output arrays hold meshletMaxVertices / meshletMaxPrimitives, and meshoptimizer
    // needs room for one triangle. Larger meshlets would be undefined behavior on the GPU.
    if (input.maxVerticesPerMeshlet < 3 || input.maxVerticesPerMeshlet > meshletMaxVertices)
    {
        return makeError(ErrorCode::InvalidData, std::format("Meshlet vertex limit {} is outside [3, {}]",
                                                     input.maxVerticesPerMeshlet, meshletMaxVertices));
    }
    if (input.maxTrianglesPerMeshlet < 1 || input.maxTrianglesPerMeshlet > meshletMaxPrimitives)
    {
        return makeError(ErrorCode::InvalidData, std::format("Meshlet triangle limit {} is outside [1, {}]",
                                                     input.maxTrianglesPerMeshlet, meshletMaxPrimitives));
    }

    if (input.positions.empty())
        return makeError(ErrorCode::InvalidData, "Mesh has no positions");
    if (!input.normals.empty() && input.normals.size() != input.positions.size())
    {
        return makeError(ErrorCode::InvalidData,
            std::format("Mesh has {} normals for {} positions", input.normals.size(), input.positions.size()));
    }
    if (!input.tangents.empty() && input.tangents.size() != input.positions.size())
    {
        return makeError(ErrorCode::InvalidData,
            std::format("Mesh has {} tangents for {} positions", input.tangents.size(), input.positions.size()));
    }
    if (!input.skinWeights.empty() && input.skinWeights.size() != input.positions.size())
    {
        return makeError(ErrorCode::InvalidData,
            std::format("Mesh has {} skin weights for {} positions", input.skinWeights.size(), input.positions.size()));
    }

    const auto indexCount = input.indices.empty() ? input.positions.size() : input.indices.size();
    if (input.topology == MeshPreprocessor::Topology::TriangleList && indexCount % 3 != 0)
        return makeError(ErrorCode::InvalidData, std::format("Mesh index count {} is not a multiple of 3", indexCount));
    if (input.topology != MeshPreprocessor::Topology::TriangleList && indexCount < 3)
        return makeError(ErrorCode::InvalidData, std::format("Mesh strip or fan has {} indices, fewer than 3", indexCount));

    const auto outOfRange = std::ranges::find_if(input.indices,
        [count = input.positions.size()](std::uint32_t index) { return index >= count; });
    if (outOfRange != input.indices.end())
    {
        return makeError(ErrorCode::InvalidData,
            std::format("Mesh index {} is out of range for {} vertices", *outOfRange, input.positions.size()));
    }
    return {};
}

// Expands a strip or fan of at least 3 indices into a list, with glTF's winding: strip triangle i
// is {v[i], v[i + 1 + i % 2], v[i + 2 - i % 2]}, fan triangle i is {v[i + 1], v[i + 2], v[0]}.
auto toTriangleList(const MeshPreprocessor::Input& input) -> std::vector<std::uint32_t>
{
    std::vector<std::uint32_t> sequential;
    if (input.indices.empty())
    {
        sequential.resize(input.positions.size());
        std::ranges::iota(sequential, 0u);
    }
    const auto& v = input.indices.empty() ? sequential : input.indices;

    const auto triangleCount = v.size() - 2;
    std::vector<std::uint32_t> list;
    list.reserve(3 * triangleCount);
    for (std::size_t i = 0; i < triangleCount; ++i)
    {
        if (input.topology == MeshPreprocessor::Topology::TriangleStrip)
            list.insert(list.end(), { v[i], v[i + 1 + i % 2], v[i + 2 - i % 2] });
        else
            list.insert(list.end(), { v[i + 1], v[i + 2], v[0] });
    }
    return list;
}

// Replaces indexed vertices by three per triangle, one per corner, so per-corner data (flat normals, MikkTSpace
// tangents) can be written; the deduplication welds equal corners again. The input must be a triangle list. Streams
// shorter than the positions get their defaults; empty ones stay empty.
auto unindex(MeshPreprocessor::Input& input) -> void
{
    if (input.indices.empty())
        return;

    const auto expand = [&input]<typename T>(const std::vector<T>& stream, T fallback) {
        std::vector<T> expanded;
        if (stream.empty())
            return expanded;
        expanded.reserve(input.indices.size());
        for (const auto index : input.indices)
            expanded.push_back(index < stream.size() ? stream[index] : fallback);
        return expanded;
    };
    input.positions = expand(input.positions, math::Float3{ 0.0f });
    input.normals = expand(input.normals, math::Float3{ 0.0f });
    input.uvs = expand(input.uvs, math::Float2{ 0.0f });
    input.colors = expand(input.colors, math::Float3{ 1.0f });
    input.tangents = expand(input.tangents, math::Float4{ 0.0f });
    input.skinWeights = expand(input.skinWeights, SkinWeights{});
    input.indices.clear();
}

// Gives every corner its triangle's normal (the glTF fallback for a missing NORMAL). The input must be a triangle
// list. A degenerate triangle gets +Z.
auto generateFlatNormals(MeshPreprocessor::Input& input) -> void
{
    unindex(input);
    input.normals.clear();
    input.normals.reserve(input.positions.size());
    for (std::size_t corner = 0; corner < input.positions.size(); corner += 3)
    {
        const auto& a = input.positions[corner];
        const auto cross = math::cross(input.positions[corner + 1] - a, input.positions[corner + 2] - a);
        const auto length = math::length(cross);
        // Adding 0 turns -0 into +0, so equal normals are bitwise equal and the vertices merge.
        const auto normal = (length > 1e-20f ? cross / length : math::Float3{ 0.0f, 0.0f, 1.0f }) + math::Float3{ 0.0f };
        input.normals.insert(input.normals.end(), 3, normal);
    }
}

// A unit tangent perpendicular to 'normal', with w = 1: the basis of Duff et al., "Building an Orthonormal Basis,
// Revisited" (2017). A zero normal counts as +Z.
auto perpendicularTangent(math::Float3 normal) -> math::Float4
{
    const auto length = math::length(normal);
    const auto n = length > 1e-20f ? normal / length : math::Float3{ 0.0f, 0.0f, 1.0f };
    const auto sign = std::copysign(1.0f, n.z);
    const auto a = -1.0f / (sign + n.z);
    const auto b = n.x * n.y * a;
    // Adding 0 turns -0 into +0, so equal tangents are bitwise equal and the vertices merge.
    const auto tangent = math::normalize(math::Float3{ 1.0f + sign * n.x * n.x * a, sign * b, -sign * n.x }) + math::Float3{ 0.0f };
    return { tangent.x, tangent.y, tangent.z, 1.0f };
}

// MikkTSpace's view of an unindexed triangle list: corner 'vertex' of triangle 'face' is element 3 * face + vertex.
auto mikkInput(const SMikkTSpaceContext* context) -> MeshPreprocessor::Input&
{
    return *static_cast<MeshPreprocessor::Input*>(context->m_pUserData);
}

auto mikkCorner(int face, int vertex) -> std::size_t
{
    return 3 * static_cast<std::size_t>(face) + static_cast<std::size_t>(vertex);
}

// Writes MikkTSpace tangents for an unindexed triangle list with normals and uvs. MikkTSpace's bitangent follows
// increasing v; glTF's (that of normal maps, whose +Y is up) points up the image, toward decreasing v, so MikkTSpace
// reads v flipped. Returns false if MikkTSpace fails, which it does only when out of memory.
auto generateMikkTSpaceTangents(MeshPreprocessor::Input& input) -> bool
{
    input.tangents.assign(input.positions.size(), math::Float4{ 0.0f });

    SMikkTSpaceInterface callbacks{};
    callbacks.m_getNumFaces = [](const SMikkTSpaceContext* context) {
        return static_cast<int>(mikkInput(context).positions.size() / 3);
    };
    callbacks.m_getNumVerticesOfFace = [](const SMikkTSpaceContext*, const int) { return 3; };
    callbacks.m_getPosition = [](const SMikkTSpaceContext* context, float out[], const int face, const int vertex) {
        const auto& position = mikkInput(context).positions[mikkCorner(face, vertex)];
        out[0] = position.x;
        out[1] = position.y;
        out[2] = position.z;
    };
    callbacks.m_getNormal = [](const SMikkTSpaceContext* context, float out[], const int face, const int vertex) {
        const auto& normal = mikkInput(context).normals[mikkCorner(face, vertex)];
        out[0] = normal.x;
        out[1] = normal.y;
        out[2] = normal.z;
    };
    callbacks.m_getTexCoord = [](const SMikkTSpaceContext* context, float out[], const int face, const int vertex) {
        const auto& uvs = mikkInput(context).uvs;
        const auto corner = mikkCorner(face, vertex);
        const auto uv = corner < uvs.size() ? uvs[corner] : math::Float2{ 0.0f };
        out[0] = uv.x;
        out[1] = 1.0f - uv.y;
    };
    callbacks.m_setTSpaceBasic = [](const SMikkTSpaceContext* context, const float tangent[], const float sign,
                                     const int face, const int vertex) {
        mikkInput(context).tangents[mikkCorner(face, vertex)] = { tangent[0], tangent[1], tangent[2], sign };
    };

    SMikkTSpaceContext context{};
    context.m_pInterface = &callbacks;
    context.m_pUserData = &input;
    return genTangSpaceDefault(&context) != 0;
}

// Gives every vertex a tangent: MikkTSpace ones with uvs, else (or where MikkTSpace finds no direction, as on a
// triangle without uv area) one perpendicular to the normal. The input must be a triangle list with normals. MikkTSpace
// runs on the corners; the deduplication welds them again in the order the indices first use them, as it would the
// indexed vertices.
auto generateTangents(MeshPreprocessor::Input& input) -> void
{
    if (!input.uvs.empty())
    {
        unindex(input);
        if (generateMikkTSpaceTangents(input))
        {
            for (std::size_t i = 0; i < input.tangents.size(); ++i)
            {
                auto& tangent = input.tangents[i];
                const auto length = math::length(tangent.xyz());
                if (!std::isfinite(length) || length < 1e-6f)
                {
                    tangent = perpendicularTangent(input.normals[i]);
                    continue;
                }
                // Adding 0 turns -0 into +0, so equal tangents are bitwise equal and the vertices merge.
                const auto direction = tangent.xyz() / length + math::Float3{ 0.0f };
                tangent = { direction.x, direction.y, direction.z, tangent.w < 0.0f ? -1.0f : 1.0f };
            }
            return;
        }
    }

    input.tangents.resize(input.normals.size());
    std::ranges::transform(input.normals, input.tangents.begin(), perpendicularTangent);
}
}

auto MeshPreprocessor::process(Input input) -> std::expected<MeshData, Error>
{
    if (auto valid = validate(input); !valid)
        return std::unexpected{ valid.error() };

    if (input.topology != Topology::TriangleList)
    {
        input.indices = toTriangleList(input);
        input.topology = Topology::TriangleList;
    }

    // glTF: without normals, authored tangents are ignored, as they belong to the normals.
    if (input.normals.empty())
    {
        input.tangents.clear();
        generateFlatNormals(input);
    }
    if (input.tangents.empty())
        generateTangents(input);

    auto vertices = interleave(input);
    auto skinWeights = std::move(input.skinWeights);
    const bool skinned = !skinWeights.empty();
    const auto initialVertexCount = vertices.size();
    const bool hasIndices = !input.indices.empty();
    const auto indexCount = hasIndices ? input.indices.size() : initialVertexCount;

    // Rewrites the vertex streams through a remap table, keeping 'count' vertices (~0u in it marks one left out).
    const auto remapVertices = [&](const std::vector<std::uint32_t>& remap, std::size_t count) {
        meshopt_remapVertexBuffer(vertices.data(), vertices.data(), vertices.size(), sizeof(Vertex), remap.data());
        vertices.resize(count);
        if (skinned)
        {
            meshopt_remapVertexBuffer(skinWeights.data(), skinWeights.data(), skinWeights.size(), sizeof(SkinWeights), remap.data());
            skinWeights.resize(count);
        }
    };

    // Vertex deduplication: remap, then rewrite the indices and the vertex streams through the remap table. Vertices
    // that differ only in their skin weights stay apart.

    const std::array streams{
        meshopt_Stream{ vertices.data(), sizeof(Vertex), sizeof(Vertex) },
        meshopt_Stream{ skinWeights.data(), sizeof(SkinWeights), sizeof(SkinWeights) },
    };
    std::vector<std::uint32_t> remap(initialVertexCount);
    const auto vertexCount = meshopt_generateVertexRemapMulti(remap.data(), hasIndices ? input.indices.data() : nullptr, indexCount,
        initialVertexCount, streams.data(), skinned ? streams.size() : std::size_t{ 1 });

    std::vector<std::uint32_t> indices(indexCount);
    meshopt_remapIndexBuffer(indices.data(), hasIndices ? input.indices.data() : nullptr, indexCount,
        remap.data());
    remapVertices(remap, vertexCount);

    // Optimizations

    meshopt_optimizeVertexCache(indices.data(), indices.data(), indices.size(), vertices.size());
    meshopt_optimizeOverdraw(indices.data(), indices.data(), indices.size(), &vertices[0].position.x,
        vertices.size(), sizeof(Vertex), input.overdrawThreshold);
    // The order meshopt_optimizeVertexFetch gives, as a remap the skin weights follow too
    std::vector<std::uint32_t> fetchRemap(vertices.size());
    const auto fetchedCount = meshopt_optimizeVertexFetchRemap(fetchRemap.data(), indices.data(), indices.size(), vertices.size());
    meshopt_remapIndexBuffer(indices.data(), indices.data(), indices.size(), fetchRemap.data());
    remapVertices(fetchRemap, fetchedCount);

    // Bounds

    const auto sphere = meshopt_computeSphereBounds(&vertices[0].position.x, vertices.size(), sizeof(Vertex),
        nullptr, 0);
    const BoundingSphere bounds{
        .center = { sphere.center[0], sphere.center[1], sphere.center[2] },
        .radius = sphere.radius,
    };

    // Meshlets, sized by meshoptimizer's documented worst case

    const auto maxMeshlets = meshopt_buildMeshletsBound(indices.size(), input.maxVerticesPerMeshlet,
        input.maxTrianglesPerMeshlet);
    std::vector<meshopt_Meshlet> meshoptMeshlets(maxMeshlets);
    std::vector<std::uint32_t> meshletVertices(maxMeshlets * input.maxVerticesPerMeshlet);
    std::vector<std::uint8_t> meshletPrimitives(maxMeshlets * input.maxTrianglesPerMeshlet * 3);

    const auto meshletCount = meshopt_buildMeshlets(meshoptMeshlets.data(), meshletVertices.data(),
        meshletPrimitives.data(), indices.data(), indices.size(), &vertices[0].position.x, vertices.size(),
        sizeof(Vertex), input.maxVerticesPerMeshlet, input.maxTrianglesPerMeshlet, input.coneWeight);
    if (meshletCount == 0)
        return makeError(ErrorCode::InvalidData, "Mesh produced no meshlets");

    const auto& last = meshoptMeshlets[meshletCount - 1];
    meshoptMeshlets.resize(meshletCount);
    meshletVertices.resize(last.vertex_offset + last.vertex_count);
    meshletPrimitives.resize(last.triangle_offset + last.triangle_count * 3);

    std::vector<Meshlet> meshlets;
    meshlets.reserve(meshletCount);
    for (const auto& meshlet : meshoptMeshlets)
    {
        meshopt_optimizeMeshlet(&meshletVertices[meshlet.vertex_offset], &meshletPrimitives[meshlet.triangle_offset],
            meshlet.triangle_count, meshlet.vertex_count);

        const auto cone = meshopt_computeMeshletBounds(&meshletVertices[meshlet.vertex_offset],
            &meshletPrimitives[meshlet.triangle_offset], meshlet.triangle_count, &vertices[0].position.x,
            vertices.size(), sizeof(Vertex));

        meshlets.emplace_back(Meshlet{
            .bounds = { math::Float3{ cone.center[0], cone.center[1], cone.center[2] }, cone.radius },
            .coneAxis = { cone.cone_axis_s8[0], cone.cone_axis_s8[1], cone.cone_axis_s8[2] },
            .coneCutoff = cone.cone_cutoff_s8,
            .vertexOffset = meshlet.vertex_offset,
            .primitiveOffset = meshlet.triangle_offset,
            .vertexCount = static_cast<std::uint8_t>(meshlet.vertex_count),
            .primitiveCount = static_cast<std::uint8_t>(meshlet.triangle_count),
        });
    }

    return MeshData{
        .vertices = std::move(vertices),
        .skinWeights = std::move(skinWeights),
        .indices = std::move(indices),
        .meshlets = std::move(meshlets),
        .meshletVertices = std::move(meshletVertices),
        .meshletPrimitives = std::move(meshletPrimitives),
        .bounds = bounds,
    };
}
}
