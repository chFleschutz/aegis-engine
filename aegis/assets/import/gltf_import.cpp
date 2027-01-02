module;
#include <fastgltf/core.hpp>
#include <fastgltf/tools.hpp>
#include <fastgltf/types.hpp>

module aegis.assets.importers;
import std;
import aegis.assets.data;
import aegis.core;
import aegis.math;

namespace aegis::assets
{
namespace
{
// The extensions the parsers read. A file that requires another one fails to parse.
constexpr auto gltfExtensions = fastgltf::Extensions::KHR_materials_emissive_strength;

auto toTopology(fastgltf::PrimitiveType type) -> std::optional<MeshPreprocessor::Topology>
{
    switch (type)
    {
    case fastgltf::PrimitiveType::Triangles:
        return MeshPreprocessor::Topology::TriangleList;
    case fastgltf::PrimitiveType::TriangleStrip:
        return MeshPreprocessor::Topology::TriangleStrip;
    case fastgltf::PrimitiveType::TriangleFan:
        return MeshPreprocessor::Topology::TriangleFan;
    default:
        return std::nullopt;
    }
}

auto topologyName(fastgltf::PrimitiveType type) -> std::string_view
{
    switch (type)
    {
    case fastgltf::PrimitiveType::Points:
        return "POINTS";
    case fastgltf::PrimitiveType::Lines:
        return "LINES";
    case fastgltf::PrimitiveType::LineLoop:
        return "LINE_LOOP";
    case fastgltf::PrimitiveType::LineStrip:
        return "LINE_STRIP";
    case fastgltf::PrimitiveType::Triangles:
        return "TRIANGLES";
    case fastgltf::PrimitiveType::TriangleStrip:
        return "TRIANGLE_STRIP";
    case fastgltf::PrimitiveType::TriangleFan:
        return "TRIANGLE_FAN";
    }
    return "unknown";
}

auto toAlphaMode(fastgltf::AlphaMode mode) -> AlphaMode
{
    switch (mode)
    {
    case fastgltf::AlphaMode::Opaque:
        return AlphaMode::Opaque;
    case fastgltf::AlphaMode::Mask:
        return AlphaMode::Mask;
    case fastgltf::AlphaMode::Blend:
        return AlphaMode::Blend;
    }
    return AlphaMode::Opaque;
}

auto toWrap(fastgltf::Wrap wrap) -> TextureWrap
{
    switch (wrap)
    {
    case fastgltf::Wrap::ClampToEdge:
        return TextureWrap::ClampToEdge;
    case fastgltf::Wrap::MirroredRepeat:
        return TextureWrap::MirroredRepeat;
    case fastgltf::Wrap::Repeat:
        return TextureWrap::Repeat;
    }
    return TextureWrap::Repeat;
}

/// @brief The filter within a mip level: the first half of a glTF minFilter, or a magFilter.
auto toFilter(fastgltf::Filter filter) -> TextureFilter
{
    switch (filter)
    {
    case fastgltf::Filter::Nearest:
    case fastgltf::Filter::NearestMipMapNearest:
    case fastgltf::Filter::NearestMipMapLinear:
        return TextureFilter::Nearest;
    case fastgltf::Filter::Linear:
    case fastgltf::Filter::LinearMipMapNearest:
    case fastgltf::Filter::LinearMipMapLinear:
        return TextureFilter::Linear;
    }
    return TextureFilter::Linear;
}

/// @brief The filter between mip levels a glTF minFilter names; none for NEAREST and LINEAR, which read the base level.
auto toMipmapFilter(fastgltf::Filter filter) -> std::optional<TextureFilter>
{
    switch (filter)
    {
    case fastgltf::Filter::NearestMipMapNearest:
    case fastgltf::Filter::LinearMipMapNearest:
        return TextureFilter::Nearest;
    case fastgltf::Filter::NearestMipMapLinear:
    case fastgltf::Filter::LinearMipMapLinear:
        return TextureFilter::Linear;
    case fastgltf::Filter::Nearest:
    case fastgltf::Filter::Linear:
        return std::nullopt;
    }
    return std::nullopt;
}

/// @brief 'path' as UTF-8 text with '/', as ModelData::dependencies holds it.
auto utf8(const std::filesystem::path& path) -> std::string
{
    const auto text = path.generic_u8string();
    return { reinterpret_cast<const char*>(text.data()), text.size() };
}

/// @brief The start of a glTF file for fastgltf, which parses its JSON and never needs its buffers' bytes: all of a
///        .gltf, a .glb's header and JSON chunk. Reads past them (a .glb's binary chunk, which fastgltf reads into the
///        memory a BufferMapCallback gives) read nothing.
class GltfJsonGetter final : public fastgltf::GltfDataGetter
{
public:
    GltfJsonGetter(std::vector<std::byte> bytes, std::size_t fileSize) :
        m_bytes{ std::move(bytes) },
        m_size{ m_bytes.size() },
        m_fileSize{ fileSize }
    {
    }

    void read(void* ptr, std::size_t count) override
    {
        if (m_index < m_size)
            std::memcpy(ptr, m_bytes.data() + m_index, std::min(count, m_size - m_index));
        m_index += count;
    }

    [[nodiscard]] auto read(std::size_t count, std::size_t padding) -> fastgltf::span<std::byte> override
    {
        // Only the JSON is read this way, which lies within the bytes; the padding may hold anything
        if (m_bytes.size() < m_index + count + padding)
            m_bytes.resize(m_index + count + padding);
        const auto start = std::min(m_index, m_size);
        m_index += count;
        return fastgltf::span<std::byte>{ m_bytes.data() + start, std::min(count, m_size - start) };
    }

    void reset() override { m_index = 0; }
    [[nodiscard]] auto bytesRead() -> std::size_t override { return m_index; }
    [[nodiscard]] auto totalSize() -> std::size_t override { return m_fileSize; }

private:
    std::vector<std::byte> m_bytes; // The bytes read from the file, then the padding of the last read
    std::size_t m_size;             // How many of them the file holds
    std::size_t m_fileSize;
    std::size_t m_index{ 0 };
};

/// @brief 'count' bytes of 'file' from 'offset' on; none if it holds fewer.
auto readBytes(std::ifstream& file, std::size_t offset, std::size_t count) -> std::optional<std::vector<std::byte>>
{
    std::vector<std::byte> bytes(count);
    if (!file.seekg(static_cast<std::streamoff>(offset)) || !file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(count)))
        return std::nullopt;
    return bytes;
}

/// @brief Reads the buffers 'gltf' keeps in files into memory, as fastgltf's Options::LoadExternalBuffers would,
///        and returns their URIs, which fastgltf would forget (the import cache hashes these files).
auto loadExternalBuffers(fastgltf::Asset& gltf, const std::filesystem::path& directory, std::string_view name)
    -> std::expected<std::vector<std::string>, Error>
{
    std::vector<std::string> uris;
    for (auto& buffer : gltf.buffers)
    {
        const auto* uri = std::get_if<fastgltf::sources::URI>(&buffer.data);
        if (!uri)
            continue;
        const auto path = directory / uri->uri.fspath();
        std::ifstream file{ path, std::ios::binary };
        if (!file)
            return makeError(ErrorCode::FileNotFound, std::format("glTF buffer '{}' does not exist: '{}'", uri->uri.path(), name));
        fastgltf::StaticVector<std::byte> bytes(buffer.byteLength);
        file.seekg(static_cast<std::streamoff>(uri->fileByteOffset));
        if (!file.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size())))
            return makeError(ErrorCode::DecodeFailed, std::format("glTF buffer '{}' is shorter than its byteLength: '{}'", uri->uri.path(), name));
        uris.push_back(utf8(uri->uri.fspath()));
        buffer.data = fastgltf::sources::Array{ .bytes = std::move(bytes), .mimeType = uri->mimeType };
    }
    return uris;
}

class GltfImport
{
public:
    GltfImport(const fastgltf::Asset& gltf, std::string_view name, std::vector<std::string> externalBuffers, core::JobSystem* jobs) :
        m_gltf{ gltf },
        m_name{ name },
        m_jobs{ jobs }
    {
        m_model.dependencies = std::move(externalBuffers);
    }

    // The decode jobs write into this import: an import that failed early waits for the ones still running.
    GltfImport(const GltfImport&) = delete;
    auto operator=(const GltfImport&) -> GltfImport& = delete;
    ~GltfImport()
    {
        for (const auto& job : m_decodeJobs)
            core::wait(m_jobs, job);
    }

    auto run() -> std::expected<ModelData, Error>
    {
        if (m_gltf.scenes.empty())
            return makeError(ErrorCode::InvalidData, std::format("glTF has no scenes: '{}'", m_name));

        // Only the default scene is imported (the first one if the file names none).
        const auto sceneIndex = m_gltf.defaultScene.value_or(0);
        if (sceneIndex >= m_gltf.scenes.size())
            return makeError(ErrorCode::InvalidData, std::format("glTF default scene {} does not exist: '{}'", sceneIndex, m_name));
        const auto walk = walkScene(sceneIndex);
        if (!walk)
        {
            auto error = walk.error();
            error.message = std::format("{}: '{}'", error.message, m_name);
            return std::unexpected{ std::move(error) };
        }

        if (auto skins = importSkins(*walk); !skins)
        {
            auto error = std::move(skins.error());
            error.message = std::format("{}: '{}'", error.message, m_name);
            return std::unexpected{ std::move(error) };
        }

        classifyImages();
        m_meshIndices.assign(m_gltf.meshes.size(), std::nullopt);
        m_materialIndices.assign(m_gltf.materials.size(), std::nullopt);
        m_imageIndices.assign(m_gltf.images.size(), std::nullopt);
        m_imageAttempted.assign(m_gltf.images.size(), false);
        m_samplerConflictWarned.assign(m_gltf.images.size(), false);
        m_samplers.assign(m_gltf.samplers.size(), std::nullopt);
        decodeImages(*walk);

        const auto& sceneName = m_gltf.scenes[sceneIndex].name;
        m_model.name = sceneName.empty() ? m_name : std::string{ sceneName };
        // glTF is Y-up; the engine is Z-up.
        m_model.rootRotation = math::Quat::fromEuler(math::radians(math::Float3{ 90.0f, 0.0f, 0.0f }));

        for (const auto& [i, parent] : *walk)
        {
            const auto& node = m_gltf.nodes[i];

            // Options::DecomposeNodeMatrices turns every matrix into TRS.
            const auto& trs = std::get<fastgltf::TRS>(node.transform);
            ModelNode out{
                .name = nodeName(i),
                .translation = { trs.translation.x(), trs.translation.y(), trs.translation.z() },
                .rotation = math::Quat::fromXyzw(trs.rotation.x(), trs.rotation.y(), trs.rotation.z(), trs.rotation.w()),
                .scale = { trs.scale.x(), trs.scale.y(), trs.scale.z() },
                .joint = m_jointNodes[i],
            };
            if (parent != noParent)
                out.parent = static_cast<std::uint32_t>(parent);
            if (node.meshIndex)
            {
                auto mesh = importMesh(*node.meshIndex);
                if (!mesh)
                    return std::unexpected{ mesh.error() };
                out.mesh = *mesh;
                if (node.skinIndex)
                    out.skeleton = drawnSkeleton(*node.meshIndex, *node.skinIndex);
            }
            m_model.nodes.push_back(std::move(out));
        }
        if (auto processed = processMeshes(); !processed)
            return std::unexpected{ std::move(processed.error()) };
        measureJointRadii();
        if (auto animations = importAnimations(*walk); !animations)
        {
            auto error = std::move(animations.error());
            error.message = std::format("{}: '{}'", error.message, m_name);
            return std::unexpected{ std::move(error) };
        }
        return std::move(m_model);
    }

private:
    struct SceneNode
    {
        std::size_t node;   // Index into the glTF nodes
        std::size_t parent; // Position of the parent in the walk, or noParent for a scene root
    };
    static constexpr auto noParent = std::numeric_limits<std::size_t>::max();

    // An imported skin: its skeleton, and where each of its joints, in the file's order (the order JOINTS_n index), is
    // in the skeleton's.
    struct SkinImport
    {
        std::uint32_t skeleton; // Index into ModelData::skeletons
        std::vector<std::uint16_t> palette;
    };

    auto nodeName(std::size_t node) const -> std::string
    {
        const auto& name = m_gltf.nodes[node].name;
        return name.empty() ? std::format("Node_{}", node) : std::string{ name };
    }

    /// @brief The bytes of buffer view 'viewIndex', checked against the bytes its buffer holds, which may be fewer than
    ///        its byteLength. 'what' names the reader in errors.
    /// @return ErrorCode::InvalidData if the view or its buffer does not exist or the view runs past the buffer,
    ///         ErrorCode::UnsupportedFormat if the buffer's bytes are not in memory.
    auto viewBytes(std::size_t viewIndex, std::string_view what) const -> std::expected<std::span<const std::byte>, Error>
    {
        if (viewIndex >= m_gltf.bufferViews.size())
            return makeError(ErrorCode::InvalidData, std::format("{} refers to missing buffer view {}", what, viewIndex));
        const auto& view = m_gltf.bufferViews[viewIndex];
        if (view.bufferIndex >= m_gltf.buffers.size())
            return makeError(ErrorCode::InvalidData, std::format("{}: buffer view {} refers to missing buffer {}", what, viewIndex, view.bufferIndex));
        const auto* buffer = std::get_if<fastgltf::sources::Array>(&m_gltf.buffers[view.bufferIndex].data);
        if (!buffer)
            return makeError(ErrorCode::UnsupportedFormat, std::format("{}: buffer {} is not loaded into memory", what, view.bufferIndex));
        const std::span<const std::byte> bytes{ buffer->bytes.data(), buffer->bytes.size() };
        if (view.byteOffset > bytes.size() || view.byteLength > bytes.size() - view.byteOffset)
        {
            return makeError(ErrorCode::InvalidData, std::format("{}: buffer view {} runs past its buffer ({} bytes from byte {} on, of {})", what,
                                                         viewIndex, view.byteLength, view.byteOffset, bytes.size()));
        }
        return bytes.subspan(view.byteOffset, view.byteLength);
    }

    /// @brief Whether 'count' elements of 'size' bytes, 'stride' apart from 'offset' on, lie within 'available' bytes.
    ///        Several elements with a stride of 0 don't: the bytes would not limit their count.
    static auto fits(std::size_t available, std::size_t offset, std::size_t stride, std::size_t size, std::size_t count) -> bool
    {
        if (offset > available)
            return false;
        if (count == 0)
            return true;
        const auto rest = available - offset;
        return size <= rest && (count == 1 || (stride > 0 && count - 1 <= (rest - size) / stride));
    }

    /// @brief Checks that the elements of 'accessor', its sparse ones included, lie within their buffer views and the
    ///        bytes held. fastgltf checks none of it, so this comes before every iterateAccessor and before reserving
    ///        memory for the accessor's count. 'what' names the reader in errors.
    /// @return The errors of viewBytes, and ErrorCode::InvalidData for elements past their view.
    auto checkAccessor(const fastgltf::Accessor& accessor, std::string_view what) const -> std::expected<void, Error>
    {
        const auto check = [&](std::size_t viewIndex, std::size_t offset, std::size_t stride, std::size_t size, std::size_t count,
                               std::string_view elements) -> std::expected<void, Error> {
            const auto bytes = viewBytes(viewIndex, what);
            if (!bytes)
                return std::unexpected{ bytes.error() };
            if (!fits(bytes->size(), offset, stride, size, count))
            {
                return makeError(ErrorCode::InvalidData, std::format("{}: its {} {} of {} bytes, {} apart from byte {} on, run past the {} bytes of buffer view {}",
                                                             what, count, elements, size, stride, offset, bytes->size(), viewIndex));
            }
            return {};
        };

        const auto elementSize = fastgltf::getElementByteSize(accessor.type, accessor.componentType);
        if (accessor.bufferViewIndex) // Without one the elements are zeros
        {
            const auto view = *accessor.bufferViewIndex;
            const auto stride = view < m_gltf.bufferViews.size() ? m_gltf.bufferViews[view].byteStride.value_or(elementSize) : elementSize;
            if (auto checked = check(view, accessor.byteOffset, stride, elementSize, accessor.count, "elements"); !checked)
                return checked;
        }
        if (accessor.sparse && accessor.sparse->count > 0) // Its views have no stride
        {
            const auto& sparse = *accessor.sparse;
            const auto indexSize = fastgltf::getElementByteSize(fastgltf::AccessorType::Scalar, sparse.indexComponentType);
            if (auto checked = check(sparse.indicesBufferView, sparse.indicesByteOffset, indexSize, indexSize, sparse.count, "sparse indices"); !checked)
                return checked;
            if (auto checked = check(sparse.valuesBufferView, sparse.valuesByteOffset, elementSize, elementSize, sparse.count, "sparse values"); !checked)
                return checked;
        }
        return {};
    }

    /// @brief Appends every element of an accessor to 'out', converted by 'convert'. fastgltf asserts that
    ///        the accessor type matches T (and misreads in release), so a mismatch is checked here and
    ///        returned as InvalidData.
    template<typename T, typename Out, typename Convert>
    auto readAccessor(std::size_t accessorIndex, std::string_view primitiveName, std::string_view semantic,
        std::vector<Out>& out, Convert convert) const -> std::expected<void, Error>
    {
        if (accessorIndex >= m_gltf.accessors.size())
        {
            return makeError(ErrorCode::InvalidData,
                std::format("glTF primitive '{}': {} refers to missing accessor {}", primitiveName, semantic, accessorIndex));
        }
        const auto& accessor = m_gltf.accessors[accessorIndex];
        constexpr auto wanted = fastgltf::ElementTraits<T>::type;
        if (accessor.type != wanted)
        {
            return makeError(ErrorCode::InvalidData, std::format("glTF primitive '{}': {} accessor is {}, expected {}",
                                                         primitiveName, semantic, fastgltf::getAccessorTypeName(accessor.type),
                                                         fastgltf::getAccessorTypeName(wanted)));
        }

        if (auto checked = checkAccessor(accessor, std::format("glTF primitive '{}': {}", primitiveName, semantic)); !checked)
            return checked;
        out.reserve(out.size() + accessor.count);
        fastgltf::iterateAccessor<T>(m_gltf, accessor, [&](T value) { out.emplace_back(convert(value)); });
        return {};
    }

    /// @brief Primitive 'primitiveIndex' of 'mesh', which becomes ModelData::meshes['modelMesh']: its material now,
    ///        its mesh data by processMeshes, from the vertex streams read here.
    auto importPrimitive(std::size_t meshIndex, std::size_t primitiveIndex, std::uint32_t modelMesh) -> std::expected<ModelPrimitive, Error>
    {
        const auto& mesh = m_gltf.meshes[meshIndex];
        const auto& primitive = mesh.primitives[primitiveIndex];
        const auto name = std::format("{}_{}", mesh.name, primitiveIndex);

        MeshPreprocessor::Input input;
        auto topology = toTopology(primitive.type);
        if (!topology)
        {
            return makeError(ErrorCode::UnsupportedFormat,
                std::format("glTF primitive '{}' has {} topology; only triangle lists, strips and fans are supported",
                    name, topologyName(primitive.type)));
        }
        input.topology = *topology;

        const auto* position = primitive.findAttribute("POSITION");
        if (position == primitive.attributes.end())
            return makeError(ErrorCode::InvalidData, std::format("glTF primitive '{}' lacks POSITION", name));

        const auto toVec3 = [](fastgltf::math::fvec3 v) { return math::Float3{ v.x(), v.y(), v.z() }; };
        if (auto read = readAccessor<fastgltf::math::fvec3>(position->accessorIndex, name, "POSITION", input.positions, toVec3); !read)
            return std::unexpected{ read.error() };

        // NORMAL is optional; MeshPreprocessor generates flat normals without it.
        if (const auto* normal = primitive.findAttribute("NORMAL"); normal != primitive.attributes.end())
        {
            if (auto read = readAccessor<fastgltf::math::fvec3>(normal->accessorIndex, name, "NORMAL", input.normals, toVec3); !read)
                return std::unexpected{ read.error() };
        }

        // TANGENT is optional; MeshPreprocessor generates tangents without it (and ignores it without NORMAL).
        if (const auto* tangent = primitive.findAttribute("TANGENT"); tangent != primitive.attributes.end())
        {
            const auto toVec4 = [](fastgltf::math::fvec4 v) { return math::Float4{ v.x(), v.y(), v.z(), v.w() }; };
            if (auto read = readAccessor<fastgltf::math::fvec4>(tangent->accessorIndex, name, "TANGENT", input.tangents, toVec4); !read)
                return std::unexpected{ read.error() };
        }

        if (const auto* uv = primitive.findAttribute("TEXCOORD_0"); uv != primitive.attributes.end())
        {
            const auto toVec2 = [](fastgltf::math::fvec2 v) { return math::Float2{ v.x(), v.y() }; };
            if (auto read = readAccessor<fastgltf::math::fvec2>(uv->accessorIndex, name, "TEXCOORD_0", input.uvs, toVec2); !read)
                return std::unexpected{ read.error() };
        }

        // COLOR_0 is VEC3 or VEC4 (exporters usually write VEC4). Vertex colors are RGB, so alpha is dropped.
        if (const auto* color = primitive.findAttribute("COLOR_0"); color != primitive.attributes.end())
        {
            if (color->accessorIndex >= m_gltf.accessors.size())
                return makeError(ErrorCode::InvalidData, std::format("glTF primitive '{}': COLOR_0 refers to a missing accessor", name));
            auto read = m_gltf.accessors[color->accessorIndex].type == fastgltf::AccessorType::Vec4
                            ? readAccessor<fastgltf::math::fvec4>(color->accessorIndex, name, "COLOR_0", input.colors,
                                  [](fastgltf::math::fvec4 v) { return math::Float3{ v.x(), v.y(), v.z() }; })
                            : readAccessor<fastgltf::math::fvec3>(color->accessorIndex, name, "COLOR_0", input.colors, toVec3);
            if (!read)
                return std::unexpected{ read.error() };
        }

        if (primitive.indicesAccessor)
        {
            if (auto read = readAccessor<std::uint32_t>(*primitive.indicesAccessor, name, "indices", input.indices, std::identity{}); !read)
                return std::unexpected{ read.error() };
        }

        // A mesh no node skins is static: its weights would index no skeleton.
        if (const auto& skin = m_meshSkins[meshIndex])
        {
            if (auto read = readSkinWeights(primitive, name, *m_skins[*skin], input); !read)
                return std::unexpected{ read.error() };
        }

        m_pendingMeshes.push_back({
            .mesh = modelMesh,
            .primitive = static_cast<std::uint32_t>(primitiveIndex),
            .name = name,
            .input = std::move(input),
        });

        ModelPrimitive result;
        if (primitive.materialIndex)
        {
            auto material = importMaterial(*primitive.materialIndex);
            if (!material)
                return std::unexpected{ material.error() };
            result.material = *material;
        }
        return result;
    }

    /// @brief The index in ModelData::meshes of glTF mesh 'meshIndex', imported on first use.
    auto importMesh(std::size_t meshIndex) -> std::expected<std::uint32_t, Error>
    {
        if (meshIndex >= m_gltf.meshes.size())
            return makeError(ErrorCode::InvalidData, std::format("glTF node refers to missing mesh {}: '{}'", meshIndex, m_name));
        if (m_meshIndices[meshIndex])
            return *m_meshIndices[meshIndex];

        const auto& mesh = m_gltf.meshes[meshIndex];
        if (mesh.primitives.empty())
            return makeError(ErrorCode::InvalidData, std::format("glTF mesh {} has no primitives: '{}'", meshIndex, m_name));

        ModelMesh result{ .name = std::string{ mesh.name } };
        for (std::size_t i = 0; i < mesh.primitives.size(); ++i)
        {
            auto primitive = importPrimitive(meshIndex, i, static_cast<std::uint32_t>(m_model.meshes.size()));
            if (!primitive)
                return std::unexpected{ primitive.error() };
            result.primitives.push_back(std::move(*primitive));
        }

        const auto index = static_cast<std::uint32_t>(m_model.meshes.size());
        m_model.meshes.push_back(std::move(result));
        m_meshIndices[meshIndex] = index;
        return index;
    }

    /// @brief Reads a primitive's JOINTS_n / WEIGHTS_n sets into the skin weights of 'input', its joints as indices into
    ///        the skeleton of 'skin'. With more than one set each vertex keeps its four largest weights, with a warning.
    ///        A primitive without JOINTS_0 is left static.
    auto readSkinWeights(const fastgltf::Primitive& primitive, std::string_view name, const SkinImport& skin, MeshPreprocessor::Input& input) const
        -> std::expected<void, Error>
    {
        const auto vertexCount = input.positions.size();
        std::vector<std::vector<JointWeight>> sets; // Per set, four per vertex
        while (true)
        {
            const auto jointsName = std::format("JOINTS_{}", sets.size());
            const auto weightsName = std::format("WEIGHTS_{}", sets.size());
            const auto* joints = primitive.findAttribute(jointsName);
            if (joints == primitive.attributes.end())
                break;
            const auto* weights = primitive.findAttribute(weightsName);
            if (weights == primitive.attributes.end())
                return makeError(ErrorCode::InvalidData, std::format("glTF primitive '{}' has {} but no {}", name, jointsName, weightsName));

            std::vector<fastgltf::math::u16vec4> jointValues;
            std::vector<fastgltf::math::fvec4> weightValues;
            if (auto read = readAccessor<fastgltf::math::u16vec4>(joints->accessorIndex, name, jointsName, jointValues, std::identity{}); !read)
                return std::unexpected{ read.error() };
            if (auto read = readAccessor<fastgltf::math::fvec4>(weights->accessorIndex, name, weightsName, weightValues, std::identity{}); !read)
                return std::unexpected{ read.error() };
            if (jointValues.size() != vertexCount || weightValues.size() != vertexCount)
            {
                return makeError(ErrorCode::InvalidData, std::format("glTF primitive '{}' has {} {} and {} {} for {} positions", name,
                                                             jointValues.size(), jointsName, weightValues.size(), weightsName, vertexCount));
            }

            auto& set = sets.emplace_back();
            set.reserve(4 * vertexCount);
            for (std::size_t v = 0; v < vertexCount; ++v)
            {
                for (std::size_t k = 0; k < 4; ++k)
                {
                    const auto joint = jointValues[v][k];
                    const auto weight = weightValues[v][k];
                    // A joint without weight does not matter; glTF still asks for a valid one, but exporters pad with anything
                    if (joint >= skin.palette.size() && weight > 0.0f)
                    {
                        return makeError(ErrorCode::InvalidData, std::format("glTF primitive '{}': {} names joint {} of a skin with {} joints",
                                                                     name, jointsName, joint, skin.palette.size()));
                    }
                    set.push_back({ .joint = joint < skin.palette.size() ? skin.palette[joint] : std::uint16_t{ 0 }, .weight = weight });
                }
            }
        }
        if (sets.empty())
            return {};
        if (sets.size() > 1)
            log::warn("glTF primitive '{}' has {} sets of joints; each vertex keeps its four largest weights", name, sets.size());

        input.skinWeights.reserve(vertexCount);
        std::vector<JointWeight> influences;
        for (std::size_t v = 0; v < vertexCount; ++v)
        {
            influences.clear();
            for (const auto& set : sets)
                influences.insert(influences.end(), set.begin() + static_cast<std::ptrdiff_t>(4 * v), set.begin() + static_cast<std::ptrdiff_t>(4 * v + 4));
            input.skinWeights.push_back(quantizeSkinWeights(influences));
        }
        return {};
    }

    /// @brief Imports the skins the walked nodes' meshes use, in file order, as skeletons without their radii (see
    ///        measureJointRadii), and picks the skin each glTF mesh's weights are read for: that of the first node that
    ///        skins it. Warns about a node that skins the mesh with a skin those weights can't index (see drawnSkeleton).
    auto importSkins(const std::vector<SceneNode>& walk) -> std::expected<void, Error>
    {
        std::vector<std::optional<std::size_t>> positions(m_gltf.nodes.size()); // Per glTF node, its position in the walk
        for (std::size_t i = 0; i < walk.size(); ++i)
            positions[walk[i].node] = i;

        m_meshSkins.assign(m_gltf.meshes.size(), std::nullopt);
        std::vector<bool> used(m_gltf.skins.size(), false);
        for (const auto& sceneNode : walk)
        {
            const auto& node = m_gltf.nodes[sceneNode.node];
            if (!node.skinIndex || !node.meshIndex)
                continue;
            const auto skin = *node.skinIndex;
            if (skin >= m_gltf.skins.size())
                return makeError(ErrorCode::InvalidData, std::format("glTF node {} refers to missing skin {}", sceneNode.node, skin));
            used[skin] = true;
            if (*node.meshIndex >= m_gltf.meshes.size())
                continue; // importMesh reports it
            auto& meshSkin = m_meshSkins[*node.meshIndex];
            if (!meshSkin)
                meshSkin = skin;
        }

        m_skins.assign(m_gltf.skins.size(), std::nullopt);
        m_jointNodes.assign(m_gltf.nodes.size(), std::nullopt);
        for (std::size_t skin = 0; skin < m_gltf.skins.size(); ++skin)
        {
            if (!used[skin])
                continue;
            if (auto imported = importSkin(skin, walk, positions); !imported)
                return std::unexpected{ std::move(imported.error()) };
        }

        for (const auto& sceneNode : walk)
        {
            const auto& node = m_gltf.nodes[sceneNode.node];
            if (!node.skinIndex || !node.meshIndex || *node.meshIndex >= m_gltf.meshes.size())
                continue;
            const auto meshSkin = *m_meshSkins[*node.meshIndex];
            if (!sharesWeights(meshSkin, *node.skinIndex))
            {
                log::warn("glTF mesh {} is skinned with skins {} and {}, which order their joints differently; its weights are read for skin {}, whose skeleton both nodes name: '{}'",
                    *node.meshIndex, meshSkin, *node.skinIndex, meshSkin, m_name);
            }
        }
        return {};
    }

    /// @brief Whether the weights read for glTF skin 'read' index the skeleton of glTF skin 'other' alike: both remap
    ///        the file's joint indices to the same skeleton indices. Both are imported.
    auto sharesWeights(std::size_t read, std::size_t other) const -> bool
    {
        return m_skins[read]->palette == m_skins[other]->palette;
    }

    /// @brief The skeleton a node that skins glTF mesh 'mesh' with glTF skin 'skin' draws with: its own skin's when the
    ///        mesh's weights index it alike (see sharesWeights), so each copy of a shared mesh has its own Pose; else the
    ///        skeleton of the skin the weights are read for.
    auto drawnSkeleton(std::size_t mesh, std::size_t skin) const -> std::uint32_t
    {
        const auto read = *m_meshSkins[mesh];
        return m_skins[sharesWeights(read, skin) ? skin : read]->skeleton;
    }

    /// @brief Adds the skeleton of glTF skin 'skinIndex' to the model: its joints in the order of the walk, so a parent
    ///        precedes its children, each joint's parent its nearest ancestor among them.
    auto importSkin(std::size_t skinIndex, const std::vector<SceneNode>& walk, std::span<const std::optional<std::size_t>> positions)
        -> std::expected<void, Error>
    {
        const auto& skin = m_gltf.skins[skinIndex];
        const auto count = skin.joints.size();
        if (count == 0)
            return makeError(ErrorCode::InvalidData, std::format("glTF skin {} has no joints", skinIndex));
        if (count > std::size_t{ std::numeric_limits<std::uint16_t>::max() } + 1)
            return makeError(ErrorCode::InvalidData, std::format("glTF skin {} has {} joints; at most 65536 are supported", skinIndex, count));

        std::vector<std::size_t> jointPositions; // Per joint in the file's order, its node's position in the walk
        for (const auto node : skin.joints)
        {
            if (node >= positions.size() || !positions[node])
                return makeError(ErrorCode::InvalidData, std::format("glTF skin {} has joint node {}, which is not in the imported scene", skinIndex, node));
            jointPositions.push_back(*positions[node]);
        }
        std::vector<std::size_t> order(count); // The file's joints in walk order
        std::ranges::iota(order, std::size_t{ 0 });
        std::ranges::sort(order, {}, [&](std::size_t joint) { return jointPositions[joint]; });
        for (std::size_t i = 1; i < count; ++i)
        {
            if (jointPositions[order[i]] == jointPositions[order[i - 1]])
                return makeError(ErrorCode::InvalidData, std::format("glTF skin {} lists joint node {} twice", skinIndex, skin.joints[order[i]]));
        }

        std::vector<math::Float4x4> inverseBinds(count, math::Float4x4::identity());
        if (skin.inverseBindMatrices)
        {
            const auto accessorIndex = *skin.inverseBindMatrices;
            if (accessorIndex >= m_gltf.accessors.size())
                return makeError(ErrorCode::InvalidData, std::format("glTF skin {} refers to missing accessor {}", skinIndex, accessorIndex));
            const auto& accessor = m_gltf.accessors[accessorIndex];
            if (accessor.type != fastgltf::AccessorType::Mat4 || accessor.count < count)
            {
                return makeError(ErrorCode::InvalidData, std::format("glTF skin {}: its inverse bind matrices are {} {}, expected {} MAT4", skinIndex,
                                                             accessor.count, fastgltf::getAccessorTypeName(accessor.type), count));
            }
            if (auto checked = checkAccessor(accessor, std::format("glTF skin {}: inverse bind matrices", skinIndex)); !checked)
                return checked;
            std::size_t joint{ 0 };
            fastgltf::iterateAccessor<fastgltf::math::fmat4x4>(m_gltf, accessor, [&](const fastgltf::math::fmat4x4& m) {
                if (joint < count) // glTF column-major, as fromColumns takes it
                {
                    inverseBinds[joint] = math::Float4x4::fromColumns(math::Float4{ m[0][0], m[0][1], m[0][2], m[0][3] },
                        math::Float4{ m[1][0], m[1][1], m[1][2], m[1][3] }, math::Float4{ m[2][0], m[2][1], m[2][2], m[2][3] },
                        math::Float4{ m[3][0], m[3][1], m[3][2], m[3][3] });
                }
                ++joint;
            });
        }

        const auto skeletonIndex = static_cast<std::uint32_t>(m_model.skeletons.size());
        SkinImport imported{ .skeleton = skeletonIndex, .palette = std::vector<std::uint16_t>(count) };
        std::vector<std::optional<std::uint32_t>> jointAt(walk.size()); // Per walk position, its joint in the skeleton
        Skeleton skeleton{ .name = std::string{ skin.name }, .joints = {} };
        auto& jointNodes = m_model.skeletonJointNodes.emplace_back();
        for (std::size_t i = 0; i < count; ++i)
        {
            const auto fileJoint = order[i];
            const auto node = skin.joints[fileJoint];
            imported.palette[fileJoint] = static_cast<std::uint16_t>(i);
            jointAt[jointPositions[fileJoint]] = static_cast<std::uint32_t>(i);
            if (!m_jointNodes[node])
                m_jointNodes[node] = skeletonIndex;
            jointNodes.push_back(static_cast<std::uint32_t>(jointPositions[fileJoint])); // Walk positions index the model's nodes

            const auto& trs = std::get<fastgltf::TRS>(m_gltf.nodes[node].transform);
            Joint joint{
                .name = nodeName(node),
                .parent = std::nullopt,
                .translation = { trs.translation.x(), trs.translation.y(), trs.translation.z() },
                .rotation = math::Quat::fromXyzw(trs.rotation.x(), trs.rotation.y(), trs.rotation.z(), trs.rotation.w()),
                .scale = { trs.scale.x(), trs.scale.y(), trs.scale.z() },
                .inverseBind = inverseBinds[fileJoint],
            };
            // Ancestors come earlier in the walk, so theirs are already in jointAt. The non-joint nodes passed on the way
            // to the parent joint make up its parent offset; a root's are the model scene's entities above the Pose, so
            // the offset gathered on its way to the scene root is dropped.
            auto offset = math::Float4x4::identity();
            for (auto ancestor = walk[jointPositions[fileJoint]].parent; ancestor != noParent; ancestor = walk[ancestor].parent)
            {
                joint.parent = jointAt[ancestor];
                if (joint.parent)
                    break;
                const auto& between = std::get<fastgltf::TRS>(m_gltf.nodes[walk[ancestor].node].transform);
                const auto local = math::transformMatrix(math::Float3{ between.translation.x(), between.translation.y(), between.translation.z() },
                    math::Quat::fromXyzw(between.rotation.x(), between.rotation.y(), between.rotation.z(), between.rotation.w()),
                    math::Float3{ between.scale.x(), between.scale.y(), between.scale.z() });
                offset = local * offset;
            }
            if (joint.parent)
                joint.parentOffset = offset;
            skeleton.joints.push_back(std::move(joint));
        }
        m_model.skeletons.push_back(std::move(skeleton));
        m_skins[skinIndex] = std::move(imported);
        return {};
    }

    /// @brief Gives each joint its radius: how far the vertices it weights are from its bind position, over every mesh a
    ///        node skins with its skeleton.
    auto measureJointRadii() -> void
    {
        std::vector<std::vector<math::Float3>> bindPositions;
        for (const auto& skeleton : m_model.skeletons)
        {
            auto& positions = bindPositions.emplace_back();
            for (const auto& joint : skeleton.joints)
                positions.push_back(math::inverse(joint.inverseBind).column(3).xyz());
        }
        for (const auto& node : m_model.nodes)
        {
            if (!node.mesh || !node.skeleton)
                continue;
            auto& joints = m_model.skeletons[*node.skeleton].joints;
            const auto& positions = bindPositions[*node.skeleton];
            for (const auto& primitive : m_model.meshes[*node.mesh].primitives)
            {
                const auto& mesh = primitive.mesh;
                for (std::size_t v = 0; v < mesh.skinWeights.size(); ++v)
                {
                    const auto& weights = mesh.skinWeights[v];
                    for (std::size_t k = 0; k < 4; ++k)
                    {
                        const auto joint = weights.joints[k];
                        if (weights.weights[k] == 0 || joint >= joints.size())
                            continue;
                        joints[joint].radius = std::max(joints[joint].radius, math::length(mesh.vertices[v].position - positions[joint]));
                    }
                }
            }
        }
    }

    /// @brief Imports every animation of the file as an AnimationClip, its channels in file order. A channel on a node
    ///        outside the walked scene is left out with a warning, morph-target weights channels with one warning per
    ///        clip, and a channel without a node (KHR_animation_pointer) silently, as glTF asks.
    auto importAnimations(const std::vector<SceneNode>& walk) -> std::expected<void, Error>
    {
        std::vector<bool> inScene(m_gltf.nodes.size(), false);
        for (const auto& sceneNode : walk)
            inScene[sceneNode.node] = true;

        for (std::size_t a = 0; a < m_gltf.animations.size(); ++a)
        {
            const auto& animation = m_gltf.animations[a];
            const auto clipName = animation.name.empty() ? std::format("#{}", a) : std::string{ animation.name };
            AnimationClip clip{ .name = std::string{ animation.name }, .duration = 0.0f, .channels = {} };
            bool weightsWarned{ false };
            for (std::size_t c = 0; c < animation.channels.size(); ++c)
            {
                const auto& channel = animation.channels[c];
                if (!channel.nodeIndex)
                    continue;
                if (channel.path == fastgltf::AnimationPath::Weights)
                {
                    if (!std::exchange(weightsWarned, true))
                        log::warn("glTF animation '{}' drives morph-target weights, which are not imported; those channels are left out: '{}'", clipName, m_name);
                    continue;
                }
                const auto node = *channel.nodeIndex;
                if (node >= inScene.size() || !inScene[node])
                {
                    log::warn("glTF animation '{}': channel {} drives node {}, which is not in the imported scene; it is left out: '{}'", clipName, c, node, m_name);
                    continue;
                }
                if (channel.samplerIndex >= animation.samplers.size())
                    return makeError(ErrorCode::InvalidData, std::format("glTF animation '{}': channel {} refers to missing sampler {}", clipName, c, channel.samplerIndex));

                auto imported = importChannel(animation.samplers[channel.samplerIndex], channel.path, std::format("glTF animation '{}', channel {}", clipName, c));
                if (!imported)
                    return std::unexpected{ std::move(imported.error()) };
                imported->target = nodeName(node);
                clip.duration = std::max(clip.duration, imported->times.back());
                clip.channels.push_back(std::move(*imported));
            }
            m_model.animations.push_back(std::move(clip));
        }
        return {};
    }

    /// @brief The keys of 'sampler' for a channel that drives 'path' (translation, rotation or scale), without its
    ///        target. 'what' names the channel in errors.
    auto importChannel(const fastgltf::AnimationSampler& sampler, fastgltf::AnimationPath path, std::string_view what) const
        -> std::expected<AnimationChannel, Error>
    {
        AnimationChannel channel;
        switch (sampler.interpolation)
        {
        case fastgltf::AnimationInterpolation::Step: channel.interpolation = AnimationInterpolation::Step; break;
        case fastgltf::AnimationInterpolation::Linear: channel.interpolation = AnimationInterpolation::Linear; break;
        case fastgltf::AnimationInterpolation::CubicSpline: channel.interpolation = AnimationInterpolation::CubicSpline; break;
        }

        if (sampler.inputAccessor >= m_gltf.accessors.size() || sampler.outputAccessor >= m_gltf.accessors.size())
            return makeError(ErrorCode::InvalidData, std::format("{} refers to a missing accessor", what));
        const auto& input = m_gltf.accessors[sampler.inputAccessor];
        if (input.type != fastgltf::AccessorType::Scalar || input.componentType != fastgltf::ComponentType::Float)
            return makeError(ErrorCode::InvalidData, std::format("{}: its key times are not float scalars", what));
        if (input.count == 0)
            return makeError(ErrorCode::InvalidData, std::format("{} has no keys", what));
        if (auto checked = checkAccessor(input, std::format("{}: key times", what)); !checked)
            return std::unexpected{ std::move(checked.error()) };
        channel.times.reserve(input.count);
        fastgltf::iterateAccessor<float>(m_gltf, input, [&](float time) { channel.times.push_back(time); });
        for (std::size_t i = 0; i < channel.times.size(); ++i)
        {
            if (!std::isfinite(channel.times[i]) || channel.times[i] < 0.0f || (i > 0 && channel.times[i] < channel.times[i - 1]))
                return makeError(ErrorCode::InvalidData, std::format("{}: its key times decrease or are negative (key {} is {})", what, i, channel.times[i]));
        }

        const auto& output = m_gltf.accessors[sampler.outputAccessor];
        const auto perKey = channel.interpolation == AnimationInterpolation::CubicSpline ? std::size_t{ 3 } : std::size_t{ 1 };
        const auto expected = input.count * perKey;
        const auto rotation = path == fastgltf::AnimationPath::Rotation;
        const auto wanted = rotation ? fastgltf::AccessorType::Vec4 : fastgltf::AccessorType::Vec3;
        if (output.type != wanted || output.count != expected)
        {
            return makeError(ErrorCode::InvalidData, std::format("{}: its values are {} {}, expected {} {}", what, output.count,
                                                         fastgltf::getAccessorTypeName(output.type), expected, fastgltf::getAccessorTypeName(wanted)));
        }
        if (auto checked = checkAccessor(output, std::format("{}: values", what)); !checked)
            return std::unexpected{ std::move(checked.error()) };
        if (rotation)
        {
            channel.property = AnimationProperty::Rotation;
            channel.rotations.reserve(expected);
            // A normalized integer accessor (KHR_mesh_quantization) reads as floats in [-1, 1]
            fastgltf::iterateAccessor<fastgltf::math::fvec4>(m_gltf, output, [&](fastgltf::math::fvec4 q) {
                channel.rotations.push_back(math::Quat::fromXyzw(q.x(), q.y(), q.z(), q.w()));
            });
        }
        else
        {
            channel.property = path == fastgltf::AnimationPath::Scale ? AnimationProperty::Scale : AnimationProperty::Translation;
            channel.vectors.reserve(expected);
            fastgltf::iterateAccessor<fastgltf::math::fvec3>(m_gltf, output, [&](fastgltf::math::fvec3 v) {
                channel.vectors.push_back(math::Float3{ v.x(), v.y(), v.z() });
            });
        }
        return channel;
    }

    /// @brief Preprocesses the meshes of the primitives importPrimitive read, in parallel, and gives each primitive its
    ///        own. The first that fails, in import order, is the error; it runs after the walk, so an error the walk
    ///        found (an accessor, a topology, a material) wins over it.
    auto processMeshes() -> std::expected<void, Error>
    {
        std::vector<std::optional<std::expected<MeshData, Error>>> processed(m_pendingMeshes.size());
        core::parallelFor(m_jobs, static_cast<std::uint32_t>(m_pendingMeshes.size()), [&](std::uint32_t i) {
            processed[i] = MeshPreprocessor::process(std::move(m_pendingMeshes[i].input));
        });
        for (std::size_t i = 0; i < processed.size(); ++i)
        {
            auto& data = *processed[i];
            const auto& pending = m_pendingMeshes[i];
            if (!data)
            {
                auto error = std::move(data.error());
                error.message = std::format("glTF primitive '{}': {}", pending.name, error.message);
                return std::unexpected{ std::move(error) };
            }
            m_model.meshes[pending.mesh].primitives[pending.primitive].mesh = std::move(*data);
        }
        return {};
    }

    /// @brief Starts decoding the embedded images that the materials of the walked nodes' primitives read, each in a
    ///        job of its own; importImage waits for the one it imports. An image whose bytes cannot be found is left
    ///        to importImage, which reports it.
    auto decodeImages(const std::vector<SceneNode>& walk) -> void
    {
        std::vector<bool> used(m_gltf.images.size(), false);
        const auto mark = [&](const auto& info) {
            if (!info || info->textureIndex >= m_gltf.textures.size())
                return;
            if (const auto image = m_gltf.textures[info->textureIndex].imageIndex; image && *image < used.size())
                used[*image] = true;
        };
        for (const auto& sceneNode : walk)
        {
            const auto& meshIndex = m_gltf.nodes[sceneNode.node].meshIndex;
            if (!meshIndex || *meshIndex >= m_gltf.meshes.size())
                continue;
            for (const auto& primitive : m_gltf.meshes[*meshIndex].primitives)
            {
                if (!primitive.materialIndex || *primitive.materialIndex >= m_gltf.materials.size())
                    continue;
                const auto& material = m_gltf.materials[*primitive.materialIndex];
                mark(material.pbrData.baseColorTexture);
                mark(material.pbrData.metallicRoughnessTexture);
                mark(material.normalTexture);
                mark(material.occlusionTexture);
                mark(material.emissiveTexture);
            }
        }

        m_decoded.resize(m_gltf.images.size());
        m_decodeJobs.resize(m_gltf.images.size());
        for (std::size_t i = 0; i < used.size(); ++i)
        {
            const auto& image = m_gltf.images[i];
            if (!used[i] || std::holds_alternative<fastgltf::sources::URI>(image.data))
                continue;
            const auto encoded = encodedImage(image);
            if (!encoded)
                continue;
            m_decodeJobs[i] = core::submit(m_jobs, [this, i, encoded = *encoded] {
                m_decoded[i] = decodeImage(encoded, m_gltf.images[i].name, PixelFormat::RGBA8);
            });
        }
    }

    /// @brief Which images the materials read as color (sRGB) and which as data (linear). An image used both
    ///        ways is sRGB, with a warning.
    auto classifyImages() -> void
    {
        m_srgb.assign(m_gltf.images.size(), false);
        std::vector linear(m_gltf.images.size(), false);
        const auto mark = [&](const auto& info, std::vector<bool>& target) {
            if (!info || info->textureIndex >= m_gltf.textures.size())
                return;
            if (const auto image = m_gltf.textures[info->textureIndex].imageIndex; image && *image < target.size())
                target[*image] = true;
        };
        for (const auto& material : m_gltf.materials)
        {
            mark(material.pbrData.baseColorTexture, m_srgb);
            mark(material.emissiveTexture, m_srgb);
            mark(material.pbrData.metallicRoughnessTexture, linear);
            mark(material.normalTexture, linear);
            mark(material.occlusionTexture, linear);
        }
        for (std::size_t i = 0; i < m_srgb.size(); ++i)
        {
            if (m_srgb[i] && linear[i])
                log::warn("glTF image {} is used as color and as data; it is read as sRGB: '{}'", i, m_name);
        }
    }

    /// @brief The encoded bytes of an image fastgltf holds in memory: a data URI (which fastgltf decodes into
    ///        a sources::Array) or a buffer view (a GLB chunk or a loaded buffer).
    auto encodedImage(const fastgltf::Image& image) const -> std::expected<std::span<const std::byte>, Error>
    {
        if (const auto* array = std::get_if<fastgltf::sources::Array>(&image.data))
            return std::span{ array->bytes.data(), array->bytes.size() };

        const auto* view = std::get_if<fastgltf::sources::BufferView>(&image.data);
        if (!view)
            return makeError(ErrorCode::UnsupportedFormat, std::format("Unsupported glTF image source for image '{}'", image.name));
        return viewBytes(view->bufferViewIndex, std::format("glTF image '{}'", image.name));
    }

    /// @brief The image 'imageIndex': an external one by its URI (its file is an asset of its own), an embedded one
    ///        decoded.
    auto importImage(std::size_t imageIndex) -> std::expected<ModelImage, Error>
    {
        const auto& image = m_gltf.images[imageIndex];
        ModelImage result{ .name = std::string{ image.name }, .srgb = m_srgb[imageIndex] };

        if (const auto* uri = std::get_if<fastgltf::sources::URI>(&image.data))
        {
            result.uri = utf8(uri->uri.fspath());
            if (result.name.empty())
                result.name = uri->uri.fspath().filename().string();
            return result;
        }

        const auto encoded = encodedImage(image);
        if (!encoded)
            return std::unexpected{ encoded.error() };
        result.encoded.assign(encoded->begin(), encoded->end());
        core::wait(m_jobs, m_decodeJobs[imageIndex]);
        auto decoded = m_decoded[imageIndex] ? std::move(*m_decoded[imageIndex]) : decodeImage(*encoded, image.name, PixelFormat::RGBA8);
        if (!decoded)
            return std::unexpected{ decoded.error() };
        if (result.name.empty())
            result.name = std::format("Image_{}", imageIndex);
        result.data = std::move(*decoded);
        return result;
    }

    /// @brief The index in ModelData::images of the image behind a material's texture, imported on first use.
    ///        A texture that cannot be loaded is a warning, and the material goes without it.
    auto imageFor(const auto& textureInfo, std::string_view slot, std::string_view materialName)
        -> std::expected<std::optional<std::uint32_t>, Error>
    {
        if (!textureInfo)
            return std::optional<std::uint32_t>{};
        if (textureInfo->textureIndex >= m_gltf.textures.size())
        {
            return makeError(ErrorCode::InvalidData,
                std::format("glTF material '{}' refers to missing texture {}", materialName, textureInfo->textureIndex));
        }
        if (textureInfo->texCoordIndex != 0)
        {
            log::warn("glTF material '{}': the {} texture (texture {}) uses TEXCOORD_{}; only TEXCOORD_0 is imported, so it reads that",
                materialName, slot, textureInfo->textureIndex, textureInfo->texCoordIndex);
        }

        const auto& texture = m_gltf.textures[textureInfo->textureIndex];
        const auto sampler = samplerFor(texture, textureInfo->textureIndex);
        if (!sampler)
            return std::unexpected{ sampler.error() };
        if (!texture.imageIndex)
        {
            log::warn("glTF material '{}': the {} texture has no supported image source", materialName, slot);
            return std::optional<std::uint32_t>{};
        }
        const auto imageIndex = *texture.imageIndex;
        if (imageIndex >= m_gltf.images.size())
        {
            return makeError(ErrorCode::InvalidData,
                std::format("glTF texture {} refers to missing image {}", textureInfo->textureIndex, imageIndex));
        }

        if (!m_imageAttempted[imageIndex])
        {
            m_imageAttempted[imageIndex] = true;
            auto image = importImage(imageIndex);
            if (image)
            {
                image->sampler = *sampler;
                m_imageIndices[imageIndex] = static_cast<std::uint32_t>(m_model.images.size());
                m_model.images.push_back(std::move(*image));
            }
            else
            {
                log::warn("glTF material '{}': the {} texture is left out ({})", materialName, slot, describe(image.error()));
            }
        }
        else if (const auto index = m_imageIndices[imageIndex];
            index && m_model.images[*index].sampler != *sampler && !m_samplerConflictWarned[imageIndex])
        {
            m_samplerConflictWarned[imageIndex] = true;
            log::warn("glTF image {} is read through textures with different samplers; it is sampled with the first one's: '{}'",
                imageIndex, m_name);
        }
        return m_imageIndices[imageIndex];
    }

    /// @brief The sampler of 'texture' (glTF texture 'textureIndex'): its sampler, converted on first use, or the
    ///        defaults if it names none.
    auto samplerFor(const fastgltf::Texture& texture, std::size_t textureIndex) -> std::expected<ModelSampler, Error>
    {
        if (!texture.samplerIndex)
            return ModelSampler{};
        const auto index = *texture.samplerIndex;
        if (index >= m_gltf.samplers.size())
            return makeError(ErrorCode::InvalidData, std::format("glTF texture {} refers to missing sampler {}", textureIndex, index));
        if (m_samplers[index])
            return *m_samplers[index];

        const auto& sampler = m_gltf.samplers[index];
        ModelSampler result{ .wrapU = toWrap(sampler.wrapS), .wrapV = toWrap(sampler.wrapT) };
        if (sampler.magFilter)
            result.magFilter = toFilter(*sampler.magFilter);
        if (sampler.minFilter)
        {
            result.minFilter = toFilter(*sampler.minFilter);
            result.mipmapFilter = toMipmapFilter(*sampler.minFilter);
        }
        if (sampler.wrapS != sampler.wrapT)
            log::warn("glTF sampler {} wraps S and T differently; both are wrapped like S: '{}'", index, m_name);
        m_samplers[index] = result;
        return result;
    }

    auto importMaterial(std::size_t materialIndex) -> std::expected<std::uint32_t, Error>
    {
        if (materialIndex >= m_gltf.materials.size())
            return makeError(ErrorCode::InvalidData, std::format("glTF primitive refers to missing material {}: '{}'", materialIndex, m_name));
        if (m_materialIndices[materialIndex])
            return *m_materialIndices[materialIndex];

        const auto& material = m_gltf.materials[materialIndex];
        const auto& pbr = material.pbrData;
        ModelMaterial result{
            .name = std::string{ material.name },
            .baseColor = math::Float4{ pbr.baseColorFactor[0], pbr.baseColorFactor[1], pbr.baseColorFactor[2], pbr.baseColorFactor[3] },
            .metallic = static_cast<float>(pbr.metallicFactor),
            .roughness = static_cast<float>(pbr.roughnessFactor),
            .emissive = math::Float3{ material.emissiveFactor[0], material.emissiveFactor[1], material.emissiveFactor[2] },
            .emissiveStrength = static_cast<float>(material.emissiveStrength),
            .alphaMode = toAlphaMode(material.alphaMode),
            .alphaCutoff = static_cast<float>(material.alphaCutoff),
            .doubleSided = material.doubleSided,
        };

        const auto assign = [&](std::optional<std::uint32_t>& target, const auto& info, std::string_view slot) -> std::expected<void, Error> {
            auto image = imageFor(info, slot, result.name);
            if (!image)
                return std::unexpected{ image.error() };
            target = *image;
            return {};
        };
        if (auto set = assign(result.baseColorImage, pbr.baseColorTexture, "base color"); !set)
            return std::unexpected{ set.error() };
        if (auto set = assign(result.metalRoughnessImage, pbr.metallicRoughnessTexture, "metallic-roughness"); !set)
            return std::unexpected{ set.error() };
        if (auto set = assign(result.normalImage, material.normalTexture, "normal"); !set)
            return std::unexpected{ set.error() };
        if (auto set = assign(result.occlusionImage, material.occlusionTexture, "occlusion"); !set)
            return std::unexpected{ set.error() };
        if (auto set = assign(result.emissiveImage, material.emissiveTexture, "emissive"); !set)
            return std::unexpected{ set.error() };

        const auto index = static_cast<std::uint32_t>(m_model.materials.size());
        m_model.materials.push_back(std::move(result));
        m_materialIndices[materialIndex] = index;
        return index;
    }

    /// @brief The nodes of one glTF scene in depth-first preorder, so every parent precedes its children.
    ///        Nodes outside the scene are left out. glTF requires the nodes to form disjoint trees; a node
    ///        reached twice (a cycle or a shared child) is InvalidData.
    auto walkScene(std::size_t sceneIndex) const -> std::expected<std::vector<SceneNode>, Error>
    {
        std::vector<bool> reached(m_gltf.nodes.size(), false);
        std::vector<SceneNode> walk;
        std::vector<SceneNode> stack;
        const auto& roots = m_gltf.scenes[sceneIndex].nodeIndices;
        for (std::size_t i = roots.size(); i-- > 0;)
            stack.push_back({ roots[i], noParent });

        while (!stack.empty())
        {
            const auto current = stack.back();
            stack.pop_back();
            if (current.node >= m_gltf.nodes.size())
                return makeError(ErrorCode::InvalidData, std::format("glTF scene {} references missing node {}", sceneIndex, current.node));
            if (reached[current.node])
            {
                return makeError(ErrorCode::InvalidData,
                    std::format("glTF node {} is reached twice in scene {}; nodes must form trees", current.node, sceneIndex));
            }
            reached[current.node] = true;

            const auto position = walk.size();
            walk.push_back(current);
            const auto& children = m_gltf.nodes[current.node].children;
            for (std::size_t i = children.size(); i-- > 0;)
                stack.push_back({ children[i], position });
        }
        return walk;
    }

    // A primitive's vertex streams, read in import order and preprocessed by processMeshes.
    struct PendingMesh
    {
        std::uint32_t mesh;      // Index into ModelData::meshes
        std::uint32_t primitive; // Index into its primitives
        std::string name;        // Names the primitive in messages
        MeshPreprocessor::Input input;
    };

    const fastgltf::Asset& m_gltf;
    std::string m_name;
    core::JobSystem* m_jobs;
    ModelData m_model;
    std::vector<PendingMesh> m_pendingMeshes;
    std::vector<core::JobHandle> m_decodeJobs;                             // Per glTF image, if decodeImages started it
    std::vector<std::optional<std::expected<ImageData, Error>>> m_decoded; // Per glTF image, once its job ran
    std::vector<bool> m_srgb;                                              // Per glTF image
    std::vector<std::optional<std::uint32_t>> m_meshIndices;               // Per glTF mesh, once imported
    std::vector<std::optional<std::uint32_t>> m_materialIndices;           // Per glTF material, once imported
    std::vector<std::optional<std::uint32_t>> m_imageIndices;              // Per glTF image, once decoded
    std::vector<bool> m_imageAttempted;                                    // Per glTF image
    std::vector<bool> m_samplerConflictWarned;                             // Per glTF image
    std::vector<std::optional<ModelSampler>> m_samplers;                   // Per glTF sampler, once converted
    std::vector<std::optional<SkinImport>> m_skins;                        // Per glTF skin, if a walked node's mesh uses it
    std::vector<std::optional<std::size_t>> m_meshSkins;                   // Per glTF mesh, the glTF skin its weights are read for
    std::vector<std::optional<std::uint32_t>> m_jointNodes;                // Per glTF node, the first imported skeleton it is a joint of
};
}

auto importGltf(std::span<const std::byte> bytes, const std::filesystem::path& directory, std::string_view name, core::JobSystem* jobs)
    -> std::expected<ModelData, Error>
{
    if (bytes.empty())
        return makeError(ErrorCode::DecodeFailed, std::format("Failed to read glTF '{}': no data", name));

    // fastgltf rejects an empty directory; a file in the working directory has an empty parent path.
    const auto base = directory.empty() ? std::filesystem::path{ "." } : directory;
    auto data = fastgltf::GltfDataBuffer::FromBytes(bytes.data(), bytes.size());
    if (data.error() != fastgltf::Error::None)
    {
        return makeError(ErrorCode::DecodeFailed,
            std::format("Failed to read glTF '{}': {}", name, fastgltf::getErrorMessage(data.error())));
    }

    fastgltf::Parser parser{ gltfExtensions };
    constexpr auto options = fastgltf::Options::DecomposeNodeMatrices;
    auto asset = parser.loadGltf(data.get(), base, options);
    if (asset.error() != fastgltf::Error::None)
    {
        return makeError(ErrorCode::DecodeFailed,
            std::format("Failed to parse glTF '{}': {}", name, fastgltf::getErrorMessage(asset.error())));
    }

    auto externalBuffers = loadExternalBuffers(asset.get(), base, name);
    if (!externalBuffers)
        return std::unexpected{ std::move(externalBuffers.error()) };
    return GltfImport{ asset.get(), name, std::move(*externalBuffers), jobs }.run();
}

auto gltfImages(const std::filesystem::path& path) -> std::expected<std::vector<std::string>, Error>
{
    std::error_code error;
    const auto fileSize = static_cast<std::size_t>(std::filesystem::file_size(path, error));
    std::ifstream file{ path, std::ios::binary };
    if (error || !file)
        return makeError(ErrorCode::FileNotFound, std::format("Cannot read the glTF '{}'", path.string()));

    // A .glb's header (magic, version, length) and its JSON chunk's (length, type) come first: only the JSON chunk
    // and the header of the chunk after it are read, which is where fastgltf looks for the binary chunk
    constexpr std::size_t glbStart{ 20 };
    constexpr std::uint32_t glbMagic{ 0x46546C67 }; // "glTF"
    auto head = readBytes(file, 0, std::min(fileSize, glbStart));
    if (!head)
        return makeError(ErrorCode::FileNotFound, std::format("Cannot read the glTF '{}'", path.string()));
    std::uint32_t magic{ 0 };
    std::uint32_t jsonLength{ 0 };
    if (head->size() == glbStart)
    {
        std::memcpy(&magic, head->data(), sizeof(magic));
        std::memcpy(&jsonLength, head->data() + 12, sizeof(jsonLength));
    }
    const auto count = magic == glbMagic ? std::min(fileSize, glbStart + std::size_t{ jsonLength } + 8) : fileSize;
    auto bytes = readBytes(file, 0, count);
    if (!bytes)
        return makeError(ErrorCode::FileNotFound, std::format("Cannot read the glTF '{}'", path.string()));

    // No buffer's bytes are needed: a binary chunk goes to memory nothing reads (the getter writes none of it), and a
    // data URI is not decoded. This holds as long as fastgltf fills mapped memory only through the getter's read and
    // the decode callback (fastgltf.cpp, loadGltfBinary and decodeDataUri): check both when updating it, since the
    // memory handed out is one byte
    fastgltf::Parser parser{ gltfExtensions };
    parser.setBufferAllocationCallback([](std::uint64_t, void*) {
        static std::byte unused{};
        return fastgltf::BufferInfo{ .mappedMemory = &unused, .customId = 0 };
    });
    parser.setBase64DecodeCallback([](std::string_view, std::uint8_t*, std::size_t, std::size_t, void*) {});
    GltfJsonGetter data{ std::move(*bytes), fileSize };
    const auto directory = path.parent_path().empty() ? std::filesystem::path{ "." } : path.parent_path();
    auto asset = parser.loadGltf(data, directory, fastgltf::Options::None, fastgltf::Category::Images);
    if (asset.error() != fastgltf::Error::None)
    {
        return makeError(ErrorCode::DecodeFailed,
            std::format("Failed to parse glTF '{}': {}", path.string(), fastgltf::getErrorMessage(asset.error())));
    }

    // As importImage records them
    std::vector<std::string> uris;
    for (const auto& image : asset->images)
    {
        if (const auto* uri = std::get_if<fastgltf::sources::URI>(&image.data))
            uris.push_back(utf8(uri->uri.fspath()));
    }
    return uris;
}
}
