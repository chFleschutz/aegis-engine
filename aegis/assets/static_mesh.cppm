export module aegis.assets:static_mesh;
import std;
import aegis.assets.data;
import aegis.rhi;

export namespace aegis::assets
{
extern "C++" // Declared in aegis.assets.data (:asset_types), so code without a GPU can name it
{
/// @brief A mesh in GPU buffers, reached by shaders through buffer device addresses.
/// @note Holds the Device and frees its buffers on destruction (deferred until the GPU is done).
class StaticMesh
{
public:
    /// @brief The asset type's name, for the editor (reflect::FieldInfo::assetType)
    static constexpr std::string_view assetType{ AssetTypeName<StaticMesh>::value };

    /// @brief What meshDataAddress() points at; the layout shaders read (scalar).
    using GpuData = MeshGpuData;

    /// @brief Creates the buffers and queues their uploads; usable once the next
    ///        Device::flushUploads has completed.
    [[nodiscard]] static auto create(rhi::Device& device, const MeshData& data, std::string_view name = {})
        -> std::expected<std::shared_ptr<StaticMesh>, Error>;

    StaticMesh(const StaticMesh&) = delete;
    StaticMesh(StaticMesh&&) = delete;
    ~StaticMesh();

    auto operator=(const StaticMesh&) -> StaticMesh& = delete;
    auto operator=(StaticMesh&&) -> StaticMesh& = delete;

    [[nodiscard]] auto vertexCount() const noexcept -> std::uint32_t { return m_gpuData.vertexCount; }
    [[nodiscard]] auto indexCount() const noexcept -> std::uint32_t { return m_gpuData.indexCount; }
    [[nodiscard]] auto meshletCount() const noexcept -> std::uint32_t { return m_gpuData.meshletCount; }
    [[nodiscard]] auto bounds() const noexcept -> const BoundingSphere& { return m_gpuData.bounds; }
    [[nodiscard]] auto gpuData() const noexcept -> const GpuData& { return m_gpuData; }
    /// @brief The 32-bit index buffer, for drawing with CommandBuffer::bindIndexBuffer / drawIndexed.
    [[nodiscard]] auto indexBuffer() const noexcept -> rhi::BufferHandle { return m_buffers[Indices]; }

    /// @brief Address of the GpuData block, the one value a draw needs to reach the whole mesh.
    [[nodiscard]] auto meshDataAddress() const -> rhi::DeviceAddress;
    /// @brief Whether the mesh has skin weights (MeshData::skinWeights), so a skeleton can deform it.
    [[nodiscard]] auto skinned() const noexcept -> bool { return m_skinWeights.has_value(); }
    /// @brief Address of the skin weights, one SkinWeights per vertex, which GPU skinning reads; 0 if not skinned().
    [[nodiscard]] auto skinWeightsAddress() const -> rhi::DeviceAddress;

private:
    enum BufferIndex
    {
        Vertices,
        Indices,
        Meshlets,
        MeshletVertices,
        MeshletPrimitives,
        MeshDataBlock,
        BufferCount,
    };

    StaticMesh(rhi::Device& device, std::array<rhi::BufferHandle, BufferCount> buffers, std::optional<rhi::BufferHandle> skinWeights,
        const GpuData& gpuData);

    rhi::Device& m_device;
    std::array<rhi::BufferHandle, BufferCount> m_buffers;
    std::optional<rhi::BufferHandle> m_skinWeights; // A skinned mesh's
    GpuData m_gpuData;
};
}
}
