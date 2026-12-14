export module aegis.assets.data:mesh_data;
import std;
export import :gpu_types; // Vertex, SkinWeights, Meshlet, BoundingSphere
import aegis.math;

export namespace aegis::assets
{
/// @brief One joint's influence on a vertex, as a file gives it (a glTF JOINTS_n / WEIGHTS_n pair).
struct JointWeight
{
    std::uint16_t joint{ 0 };
    float weight{ 0.0f };
};

/// @brief The four largest of 'influences' (ties in their order), normalized to sum 1, then quantized, the rounding
///        error added to the largest. Weights that are not positive and finite are left out; if none is left, the first
///        influence's joint (joint 0 without one) gets the whole weight.
[[nodiscard]] auto quantizeSkinWeights(std::span<const JointWeight> influences) -> SkinWeights;

/// @brief A mesh ready for upload: what MeshPreprocessor produces and StaticMesh consumes.
struct MeshData
{
    std::vector<Vertex> vertices;
    /// @brief Per vertex, parallel to 'vertices', for a skinned mesh; empty for a static one.
    std::vector<SkinWeights> skinWeights;
    std::vector<std::uint32_t> indices;
    std::vector<Meshlet> meshlets;
    std::vector<std::uint32_t> meshletVertices;  // Indices into 'vertices'
    std::vector<std::uint8_t> meshletPrimitives; // Indices into each meshlet's vertex list, 3 per triangle
    BoundingSphere bounds;
};
}
