export module aegis.assets.data:mesh_data;
import std;
export import :gpu_types; // Vertex, Meshlet, BoundingSphere
import aegis.math;

export namespace aegis::assets
{
/// @brief The joints that move one vertex of a skinned mesh and how much: four indices into its Skeleton's joints and
///        four weights as unorm16 (65535 is 1) that sum to 65535, largest first. An unused slot has joint 0 and weight 0.
/// @note No shader reads it yet; it moves to :gpu_types with a Slang twin when skinning does (#533).
struct SkinWeights
{
    std::array<std::uint16_t, 4> joints{};
    std::array<std::uint16_t, 4> weights{};

    [[nodiscard]] friend auto operator==(const SkinWeights&, const SkinWeights&) -> bool = default;
};
static_assert(sizeof(SkinWeights) == 16);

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
