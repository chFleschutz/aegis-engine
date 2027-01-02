export module aegis.assets.importers:model_import;
import std;
import aegis.assets.data;
import aegis.core;

// Model import: file bytes in, ModelData out. Nothing here touches the GPU or the scene registry, so importing runs on
// any thread and is testable without a device.

export namespace aegis::assets
{
/// @brief Imports a glTF / GLB document held in memory.
/// @param directory Where external buffers are looked up (the model file's directory). Data URIs and GLB chunks
///        need none. External images are recorded by URI and not read (see ModelImage).
/// @param name Names the model in messages, and is used if the scene has no name.
/// @param jobs Decodes the embedded images and preprocesses the primitives' meshes in parallel; null does it on the
///        calling thread. Either way the result is the same.
/// @note Only the default scene is imported (the first one if the file names none). Triangle lists, strips and
///       fans are imported (strips and fans converted to lists); other topologies are rejected. Missing
///       normals are generated. An undecodable embedded texture is logged with aegis::log::warn and left out of
///       its material; the model still imports. Textures only the unused parts of the file refer to are left out.
///       Warnings, the import carrying on: a texture that reads a TEXCOORD other than 0 (it is read with TEXCOORD_0),
///       a sampler whose wrapS and wrapT differ (rhi samplers wrap all axes alike; wrapS is used), an image read
///       through textures with different samplers.
///       Skins: the skins the scene's meshes are skinned with become ModelData::skeletons, their joints reordered so a
///       parent precedes its children and the JOINTS_n indices remapped to that order. A mesh's weights are read for the
///       skin of the first node that skins it. Another node that skins it with another skin names that skin's
///       skeleton when the skin remaps the joint indices alike (the same count, each at the same skeleton index), so
///       each copy draws with its own Pose; else it names the first skin's skeleton, with a warning. A mesh no node skins
///       imports static. A primitive with more than one JOINTS_n set keeps each vertex's four largest weights (a warning).
///       Animations: every animation of the file becomes one of ModelData::animations, its keys as the file stores them.
///       A channel on a node outside the imported scene is left out with a warning, and a clip's morph-target weights
///       channels with one warning per clip; a channel without a node (KHR_animation_pointer) is left out.
/// @return ErrorCode::DecodeFailed if the document cannot be parsed, ErrorCode::UnsupportedFormat for an
///         unsupported topology, ErrorCode::InvalidData for inconsistent data (no scenes, a missing node,
///         a node reached twice, an accessor of the wrong type or past its data, no POSITION, a skin joint outside
///         the scene or listed twice, a weighted joint index past its skin's joints, an animation sampler whose key
///         times are no floats, negative or decreasing, or whose values don't match its times or property).
[[nodiscard]] auto importGltf(std::span<const std::byte> bytes, const std::filesystem::path& directory = {},
    std::string_view name = {}, core::JobSystem* jobs = nullptr) -> std::expected<ModelData, Error>;

/// @brief The URIs of the external images of the glTF / GLB file 'path' (ModelImage::uri, as importGltf records them),
///        without importing it: every image of a .gltf's JSON, or of a .glb's JSON chunk, that names a file; no buffer
///        is read and no data URI decoded. An image only the parts the import leaves out use is listed too.
/// @return ErrorCode::FileNotFound if 'path' cannot be read, ErrorCode::DecodeFailed if its JSON cannot be parsed.
[[nodiscard]] auto gltfImages(const std::filesystem::path& path) -> std::expected<std::vector<std::string>, Error>;

/// @brief Imports a Wavefront OBJ from a stream. All shapes become one mesh on the root, with the default
///        material (.mtl files are ignored). The v texture coordinate is flipped to a top-left origin.
///        Corners without a normal get flat normals.
/// @param name Names the model, usually the file's stem.
/// @return ErrorCode::DecodeFailed if the stream is not a valid OBJ, ErrorCode::InvalidData if it has no faces or a
///         face names a position, normal or texture coordinate that the file lacks.
[[nodiscard]] auto importObj(std::istream& stream, std::string_view name = {}) -> std::expected<ModelData, Error>;

/// @brief Reads a .gltf / .glb / .obj file (by extension, case-insensitive) and imports it, a glTF's parts in
///        parallel on 'jobs' (see importGltf).
/// @return ErrorCode::FileNotFound if 'path' does not exist, ErrorCode::UnsupportedFormat for another
///         extension, otherwise the errors of importGltf / importObj with the path added.
[[nodiscard]] auto importModel(const std::filesystem::path& path, core::JobSystem* jobs = nullptr) -> std::expected<ModelData, Error>;

/// @brief The URIs of the external images of the .gltf / .glb / .obj file 'path' (by extension, case-insensitive), as
///        importModel would give them in ModelData::images, without importing it (gltfImages). An .obj has none: its
///        import reads no .mtl.
/// @return ErrorCode::FileNotFound if 'path' does not exist, ErrorCode::UnsupportedFormat for another extension,
///         otherwise the errors of gltfImages.
[[nodiscard]] auto modelImages(const std::filesystem::path& path) -> std::expected<std::vector<std::string>, Error>;
}
