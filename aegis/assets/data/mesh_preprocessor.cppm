export module aegis.assets.data:mesh_preprocessor;
import std;
import :error;
import :gpu_types;
import :mesh_data;
import aegis.math;

export namespace aegis::assets
{
/// @brief Turns raw vertex streams into an optimized, meshletized MeshData. CPU only.
class MeshPreprocessor
{
public:
    /// @brief How the indices form triangles. Strips and fans are converted to lists, with the
    ///        winding glTF specifies.
    enum class Topology
    {
        TriangleList,
        TriangleStrip,
        TriangleFan,
    };

    struct Input
    {
        std::vector<math::Float3> positions; // Required
        std::vector<math::Float3> normals;   // Optional, one per position; missing normals are generated flat (per triangle)
        std::vector<math::Float2> uvs;       // Optional; missing entries become (0, 0)
        std::vector<math::Float3> colors;    // Optional; missing entries become white
        /// Optional, one per position: xyz the tangent, w the bitangent sign (±1), as glTF's TANGENT. Missing tangents
        /// are generated: MikkTSpace ones from the uvs, or without uvs any unit tangent perpendicular to the normal.
        /// Ignored when normals are missing (glTF's rule: they belong to the authored normals).
        std::vector<math::Float4> tangents;
        /// Optional, one per position, for a skinned mesh: deduplication keeps vertices that differ only in their weights
        /// apart, and they are reordered with the vertices (MeshData::skinWeights).
        std::vector<SkinWeights> skinWeights;
        std::vector<std::uint32_t> indices; // Optional; empty means the vertices in order
        Topology topology{ Topology::TriangleList };

        float overdrawThreshold{ 1.05f };
        /// Meshlet limits, at most meshletMaxVertices and meshletMaxPrimitives (the mesh shader's output
        /// arrays); process rejects larger ones, and fewer than 3 vertices or 1 triangle.
        std::size_t maxVerticesPerMeshlet{ meshletMaxVertices };
        std::size_t maxTrianglesPerMeshlet{ meshletMaxPrimitives };
        float coneWeight{ 0.0f };
    };

    /// @brief Gives every vertex a normal and a tangent, deduplicates vertices, optimizes for vertex cache / overdraw /
    ///        fetch, computes bounds, and builds meshlets.
    /// @return ErrorCode::InvalidData for missing positions, a normal, tangent or skin weight count that is neither 0 nor the position count, an out-of-range
    ///         index, a vertex or index count that is not a whole number of triangles (a list
    ///         count not a multiple of 3, a strip or fan with fewer than 3), or meshlet limits the
    ///         mesh shader cannot hold.
    [[nodiscard]] static auto process(Input input) -> std::expected<MeshData, Error>;
};
}
