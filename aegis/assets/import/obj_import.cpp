module;
#include <tiny_obj_loader.h>

module aegis.assets.importers;
import std;
import aegis.assets.data;
import aegis.core;
import aegis.math;

namespace aegis::assets
{
namespace
{
/// @brief Whether an array of 'size' numbers holds the 'components' ones of the element a face names by 'index'.
auto holds(std::size_t size, int index, std::size_t components) -> bool
{
    return index >= 0 && static_cast<std::size_t>(index) < size / components;
}
}

auto importObj(std::istream& stream, std::string_view name) -> std::expected<ModelData, Error>
{
    tinyobj::attrib_t attrib;
    std::vector<tinyobj::shape_t> shapes;
    std::vector<tinyobj::material_t> materials;
    std::string warning;
    std::string error;
    // No material reader: .mtl files are not read, every face gets the default material.
    if (!tinyobj::LoadObj(&attrib, &shapes, &materials, &warning, &error, &stream))
        return makeError(ErrorCode::DecodeFailed, std::format("Failed to load OBJ '{}': {}", name, error));

    // tinyobjloader only warns about an index past its array.
    const auto pastArray = [name](std::string_view what, int index, std::size_t count) {
        return makeError(ErrorCode::InvalidData, std::format("OBJ '{}': a face names {} {} of {}", name, what, std::int64_t{ index } + 1, count));
    };

    // Unindexed: one vertex per face corner. MeshPreprocessor deduplicates them.
    MeshPreprocessor::Input input;
    bool missingNormals{ false };
    for (const auto& shape : shapes)
    {
        for (const auto& index : shape.mesh.indices)
        {
            if (!holds(attrib.vertices.size(), index.vertex_index, 3))
                return pastArray("position", index.vertex_index, attrib.vertices.size() / 3);
            const auto vertex = static_cast<std::size_t>(index.vertex_index);
            input.positions.emplace_back(attrib.vertices[3 * vertex + 0], attrib.vertices[3 * vertex + 1],
                attrib.vertices[3 * vertex + 2]);
            input.colors.emplace_back(3 * vertex + 2 < attrib.colors.size()
                                          ? math::Float3{ attrib.colors[3 * vertex + 0], attrib.colors[3 * vertex + 1],
                                                attrib.colors[3 * vertex + 2] }
                                          : math::Float3{ 1.0f });

            if (index.normal_index < 0)
            {
                missingNormals = true;
                input.normals.emplace_back(0.0f);
            }
            else if (!holds(attrib.normals.size(), index.normal_index, 3))
            {
                return pastArray("normal", index.normal_index, attrib.normals.size() / 3);
            }
            else
            {
                const auto normal = static_cast<std::size_t>(index.normal_index);
                input.normals.emplace_back(attrib.normals[3 * normal + 0], attrib.normals[3 * normal + 1],
                    attrib.normals[3 * normal + 2]);
            }

            // OBJ's v runs up from the image's bottom row; the engine's (like glTF's) runs down from the top.
            const auto uv = index.texcoord_index;
            if (uv >= 0 && !holds(attrib.texcoords.size(), uv, 2))
                return pastArray("texture coordinate", uv, attrib.texcoords.size() / 2);
            input.uvs.emplace_back(uv < 0 ? math::Float2{ 0.0f }
                                          : math::Float2{ attrib.texcoords[2 * static_cast<std::size_t>(uv) + 0],
                                                1.0f - attrib.texcoords[2 * static_cast<std::size_t>(uv) + 1] });
        }
    }

    // tinyobjloader can drop a face of four or more corners that names such a position, and it drops a quad whose
    // position is read after the face's group
    if (warning.contains("indices out of bounds (line") || warning.contains("Face with invalid vertex index found"))
        return makeError(ErrorCode::InvalidData, std::format("OBJ '{}': a face is left out, as it names an index out of bounds", name));

    // A face corner without a normal: the whole mesh gets flat normals, as mixing would shade seams.
    if (missingNormals)
    {
        log::warn("OBJ '{}' has face corners without a normal; generating flat normals", name);
        input.normals.clear();
    }

    auto data = MeshPreprocessor::process(std::move(input));
    if (!data)
    {
        auto failure = data.error();
        failure.message = std::format("OBJ '{}': {}", name, failure.message);
        return std::unexpected{ std::move(failure) };
    }

    ModelData model{ .name = std::string{ name } };
    model.meshes.push_back(ModelMesh{ .name = std::string{ name }, .primitives = {} });
    model.meshes.back().primitives.push_back(ModelPrimitive{ .mesh = std::move(*data), .material = std::nullopt });
    model.rootMesh = 0;
    return model;
}
}
