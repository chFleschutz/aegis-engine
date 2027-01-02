export module aegis.render_passes.scene:instance_store;
import std;
import :instance_tint;
import :instance_transform;
import aegis.assets;
import aegis.math;
import aegis.render_graph;
import aegis.rhi;

export namespace aegis::render_passes
{
/// @brief The instances drawn with one material variant. Each instance has a slot in its batch (Instance::batchSlot),
///        and culling writes it at firstInstance plus its slot, so the batches tile [0, instance count) in id order.
struct DrawBatch
{
    std::uint32_t id;
    std::uint32_t firstInstance;
    std::uint32_t instanceCount;
    assets::MaterialVariant variant;
};

/// @brief Names one instance of an InstanceStore from add until remove. The instance's position in the
///        store's arrays changes as others come and go; its id does not. A removed id may be reused.
struct InstanceId
{
    std::uint32_t index;

    auto operator==(const InstanceId&) const -> bool = default;
};

/// @brief The half-open range [begin, end) of array positions that changed.
struct DirtyRange
{
    std::uint32_t begin{ 0 };
    std::uint32_t end{ 0 };

    /// @brief Every position: what a consumer that has written nothing yet must write.
    [[nodiscard]] static constexpr auto all() noexcept -> DirtyRange { return { 0, std::numeric_limits<std::uint32_t>::max() }; }

    [[nodiscard]] constexpr auto empty() const noexcept -> bool { return begin >= end; }
    [[nodiscard]] constexpr auto size() const noexcept -> std::uint32_t { return empty() ? 0 : end - begin; }
    /// @brief The smallest range covering both.
    [[nodiscard]] constexpr auto merged(DirtyRange other) const noexcept -> DirtyRange
    {
        if (empty())
            return other;
        if (other.empty())
            return *this;
        return { std::min(begin, other.begin), std::max(end, other.end) };
    }
    /// @brief The part below 'count'.
    [[nodiscard]] constexpr auto clipped(std::uint32_t count) const noexcept -> DirtyRange
    {
        return { std::min(begin, count), std::min(end, count) };
    }

    auto operator==(const DirtyRange&) const -> bool = default;
};

namespace detail
{
/// @brief The bytes between the frame slots of a material's parameter buffer: its template's parameter block, at least
///        16 bytes and a multiple of 16, so every slot starts as aligned as any member needs.
[[nodiscard]] auto materialBlockStride(const assets::MaterialTemplate& materialTemplate) -> std::size_t;

/// @brief The bookkeeping of InstanceStore's material parameter buffers, without a device: one entry per material,
///        keyed by its address, with a weak_ptr beside it that tells a material from a later one at the same address,
///        and per frame slot the material's change count when the slot was last written.
class MaterialBlockTable
{
public:
    struct Block
    {
        std::weak_ptr<const assets::Material> material;
        rhi::BufferHandle buffer;
        rhi::DeviceAddress address{ 0 }; // Of frame slot 0
        std::size_t stride{ 0 };
        std::vector<std::optional<std::uint64_t>> written; // Per frame slot: Material::changeCount() when written, if it was
    };

    /// @return nullptr if 'material' has no block: none was added for it, or the one at its address is an earlier
    ///         material's that died since.
    [[nodiscard]] auto find(const assets::Material& material) -> Block*;
    [[nodiscard]] auto find(const assets::Material& material) const -> const Block*;
    /// @brief Adds a block for 'material', which has none (find), with 'framesInFlight' slots, none written yet.
    /// @return The buffer of the dead material's block it replaces at the same address, to free.
    auto add(const std::shared_ptr<const assets::Material>& material, rhi::BufferHandle buffer, rhi::DeviceAddress address,
        std::size_t stride, std::uint32_t framesInFlight) -> std::optional<rhi::BufferHandle>;
    /// @brief Whether frame slot 'frameIndex' of 'block' was written at another change count than 'changeCount', or not
    ///        at all, marking it current: the caller then writes it.
    [[nodiscard]] static auto claimSlot(Block& block, std::uint64_t changeCount, std::uint32_t frameIndex) -> bool;
    /// @brief Removes the blocks whose materials died.
    /// @return Their buffers, to free.
    [[nodiscard]] auto dropExpired() -> std::vector<rhi::BufferHandle>;
    /// @brief Removes every block.
    /// @return Their buffers, to free.
    [[nodiscard]] auto dropAll() -> std::vector<rhi::BufferHandle>;

    [[nodiscard]] auto size() const noexcept -> std::size_t { return m_blocks.size(); }

private:
    std::unordered_map<const assets::Material*, Block> m_blocks;
};
}

/// @brief What one instance draws.
struct Instance
{
    /// @brief The top three rows of the model matrix, as shaders read it (detail::toModelRows).
    math::Float3x4 model = detail::toModelRows(math::Float4x4::identity());
    /// @brief The model matrix at the last end of a frame (InstanceStore::endFrame), which the instance's motion vectors
    ///        start from; 'model' for an instance added since. Set by the store, like drawBatch: add and update ignore it.
    math::Float3x4 previousModel = detail::toModelRows(math::Float4x4::identity());
    std::shared_ptr<const assets::StaticMesh> mesh;
    std::shared_ptr<assets::Material> material;
    /// @brief What this instance changes of the look its material gives it.
    InstanceTint tint;
    /// @brief The skeleton a skinned instance's mesh is skinned by: its joints' radii bound the instance in the pose of
    ///        'palette' instead of the mesh's bounds (detail::skinnedBoundingSphere), unless the mesh has no skin weights.
    ///        None for an instance that isn't skinned.
    std::shared_ptr<const assets::Skeleton> skeleton;
    /// @brief A skinned instance's joint palette (detail::jointPalette), one matrix per joint of 'skeleton', in the space
    ///        'model' places in the world; empty for one that isn't skinned. SkinningPass deforms the mesh with it
    ///        (InstanceStore::skinning); without skin weights (assets::StaticMesh::skinned) the mesh is drawn undeformed.
    std::vector<math::Float3x4> palette;
    /// @brief The palette at the last end of a frame (InstanceStore::endFrame), like previousModel; 'palette' for an
    ///        instance added since or whose palette changed size. Set by the store: add and update ignore it.
    std::vector<math::Float3x4> previousPalette;
    /// @brief The id of the instance's draw batch, whose variant is the material's. Set by the store; add
    ///        and update ignore it.
    std::uint32_t drawBatch{ 0 };
    /// @brief The instance's slot in its draw batch, in [0, the batch's instanceCount): the GPU-driven path draws a
    ///        batch's visible instances in slot order, so the frame does not depend on the order culling finds them in.
    ///        Set by the store, like drawBatch: an instance that leaves a batch gives its slot to the batch's last one.
    std::uint32_t batchSlot{ 0 };
};

/// @brief Where GPU skinning reads and writes one skinned instance in a frame (InstanceStore::skinning). Every address
///        is a buffer device address.
struct SkinningTarget
{
    rhi::DeviceAddress sourceVertices; // The mesh's own assets::Vertex array, in the bind pose
    rhi::DeviceAddress skinWeights;    // The mesh's assets::SkinWeights, one per vertex
    rhi::DeviceAddress palette;        // The frame slot's copy of Instance::palette: math::Float3x4 per joint
    rhi::DeviceAddress vertices;       // This frame's output: assets::Vertex per vertex, which the instance is drawn with
    /// @brief Last frame's output, the other of the instance's two vertex buffers, which the geometry passes start its
    ///        motion vectors from (SkinnedMeshGpuData). It holds last frame's pose only if SkinningPass wrote it then: it
    ///        is garbage in the first frame after the buffers were created ('created') and stale after a frame the pass
    ///        skipped the instance in (detail::SkinOutputHistory). SkinningPass then writes this frame's pose into it too.
    rhi::DeviceAddress previousVertices;
    std::uint32_t vertexCount;
    std::uint32_t jointCount; // The palette's matrices
    /// @brief The buffers were created in this frame (InstanceStore::updateSkinning, until endFrame): 'previousVertices'
    ///        holds no pose, whatever was at its address before.
    bool created;
};

namespace detail
{
/// @brief Whether GPU skinning deforms 'instance': it has a mesh with skin weights (assets::StaticMesh::skinned), a
///        skeleton, and a palette of one matrix per joint.
[[nodiscard]] auto skinsOnGpu(const Instance& instance) -> bool;

/// @brief common::SkinnedMesh: the start of a skinned instance's mesh block (InstanceStore::updateSkinning). Its mesh
///        with this frame's output vertices, then the other output vertex buffer, which holds last frame's pose: the
///        geometry passes start a skinned instance's motion vectors from it (InstanceFlags::Skinned).
struct SkinnedMeshGpuData
{
    assets::MeshGpuData mesh;
    rhi::DeviceAddress previousVertices; // assets::Vertex per vertex, last frame's output (SkinningTarget::previousVertices)
};

/// @brief The bytes from the start of a skinning mesh block (SkinnedMeshGpuData) to its palette.
inline constexpr std::size_t skinPaletteOffset{ 80 };
}

/// @brief The instances both geometry paths draw, in two dense arrays: the static set and the dynamic set.
///        Each array is slot-allocated: a new instance goes to the end, a removed one is replaced by the last.
///        Instances are grouped into draw batches by material variant; a batch's id is freed with its last instance
///        and reused by the next new variant. Each array records the range of positions that changed since the last
///        endFrame(), so the GPU-driven path rewrites only those. Each instance keeps its model matrix of the last
///        endFrame() too (Instance::previousModel), for motion vectors. Parallel to each array the store keeps each
///        instance's GPU transform and world-space bounding sphere, computed when its model or mesh changes, so the
///        passes that draw it into every view compute neither.
///        A plain value, filled by the app from the world (aegis::InstanceBridge) and read by the passes
///        through FrameScene::instances. It also keeps the parameter buffers of the materials it draws and of those it
///        holds for what isn't an instance (holdMaterials), both written by updateMaterials: one per material with a
///        block per frame in flight, freed once the material is gone. And the skinning buffers
///        of its skinned instances (updateSkinning), freed once an instance stops being skinned or is removed.
class InstanceStore
{
public:
    static constexpr std::uint32_t maxDrawBatches{ 256 };

    InstanceStore() = default;
    InstanceStore(const InstanceStore&) = delete;
    InstanceStore(InstanceStore&&) = delete;
    /// @brief Frees the materials' parameter buffers and the skinning buffers, on the device updateMaterials and
    ///        updateSkinning were given, which must outlive the store.
    ~InstanceStore();

    auto operator=(const InstanceStore&) -> InstanceStore& = delete;
    auto operator=(InstanceStore&&) -> InstanceStore& = delete;

    /// @brief Adds an instance to the static or dynamic set, in the batch of 'variant' (its material's variant,
    ///        with a template), which is created on first use.
    /// @return An error if a new variant would exceed maxDrawBatches; nothing is added then.
    [[nodiscard]] auto add(Instance instance, const assets::MaterialVariant& variant, bool dynamic)
        -> std::expected<InstanceId, render_graph::Error>;
    /// @brief Removes the instance. 'id' must name one.
    auto remove(InstanceId id) -> void;
    /// @brief Replaces what the instance draws, moving it to the batch of 'variant' if that is another one.
    ///        Marks it dirty only if something changed.
    /// @return An error if a new variant would exceed maxDrawBatches; the instance is unchanged then, except that it
    ///         may have another slot in its batch.
    [[nodiscard]] auto update(InstanceId id, Instance instance, const assets::MaterialVariant& variant)
        -> std::expected<void, render_graph::Error>;
    /// @brief Moves every instance of each material whose variant changed since the store first held it or last
    ///        synced it (Material::setCullMode, say) to the new variant's batch, marking them dirty. Instances added or
    ///        updated with the new variant meanwhile are there already; the others follow.
    /// @return An error if a new variant would exceed maxDrawBatches; that material's instances stay where they
    ///         are and the others still move.
    [[nodiscard]] auto syncVariants() -> std::expected<void, render_graph::Error>;
    /// @brief Moves the instance between the static and dynamic sets. Does nothing if it is in 'dynamic' already.
    auto setDynamic(InstanceId id, bool dynamic) -> void;
    /// @brief Removes every instance and batch, and the materials held by themselves (holdMaterials).
    auto clear() -> void;

    [[nodiscard]] auto contains(InstanceId id) const noexcept -> bool;
    [[nodiscard]] auto get(InstanceId id) const -> const Instance&;
    [[nodiscard]] auto isDynamic(InstanceId id) const -> bool;

    [[nodiscard]] auto staticInstances() const noexcept -> std::span<const Instance> { return m_static.instances; }
    [[nodiscard]] auto dynamicInstances() const noexcept -> std::span<const Instance> { return m_dynamic.instances; }
    /// @brief Per position of staticInstances(): the instance's model as shaders read it (detail::toGpuTransform).
    [[nodiscard]] auto staticTransforms() const noexcept -> std::span<const detail::GpuTransform> { return m_static.transforms; }
    [[nodiscard]] auto dynamicTransforms() const noexcept -> std::span<const detail::GpuTransform> { return m_dynamic.transforms; }
    /// @brief Per position of staticInstances(): the world-space bounding sphere of the instance's mesh
    ///        (detail::worldBoundingSphere); a radius of 0 at the model's origin without a mesh. A skinned instance's
    ///        follows its pose instead: its joints' spheres (detail::skinnedBoundingSphere), unless no joint has a radius
    ///        or its mesh has no skin weights (drawn undeformed, it keeps its mesh's).
    [[nodiscard]] auto staticBounds() const noexcept -> std::span<const assets::BoundingSphere> { return m_static.bounds; }
    [[nodiscard]] auto dynamicBounds() const noexcept -> std::span<const assets::BoundingSphere> { return m_dynamic.bounds; }
    /// @brief The positions of each set that changed since the last endFrame(), within its current size.
    [[nodiscard]] auto staticDirty() const noexcept -> DirtyRange { return m_static.dirty.clipped(staticInstanceCount()); }
    [[nodiscard]] auto dynamicDirty() const noexcept -> DirtyRange { return m_dynamic.dirty.clipped(dynamicInstanceCount()); }
    /// @brief Forgets the changes, once the frame that read them has been recorded, and makes each instance's model
    ///        and palette its previous ones (Instance::previousModel, Instance::previousPalette). An instance whose model
    ///        or palette changed this frame is marked changed again then, so the GPU copies of it catch up in the next frame.
    auto endFrame() noexcept -> void;
    /// @brief Marks every position of both sets as changed, for consumers that hold another store's instances: the
    ///        passes' buffers when the app renders another world's store than in the last frame. Forgets the
    ///        instances' motion too: the passes drew none of the frames it happened in, so each previous model and
    ///        palette becomes the model and palette.
    auto markAllDirty() noexcept -> void;

    /// @brief The batches by id. A freed id's entry has no instances and no variant until a new variant reuses it.
    [[nodiscard]] auto batches() const noexcept -> const std::vector<DrawBatch>& { return m_batches; }
    /// @brief The batches that have instances: batches() without the freed ids.
    [[nodiscard]] auto batchCount() const noexcept -> std::uint32_t
    {
        return static_cast<std::uint32_t>(m_batches.size() - m_freeBatchIds.size());
    }
    /// @return nullopt if no instance of 'variant' is in the store.
    [[nodiscard]] auto batchId(const assets::MaterialVariant& variant) const -> std::optional<std::uint32_t>;

    [[nodiscard]] auto instanceCount() const noexcept -> std::uint32_t { return staticInstanceCount() + dynamicInstanceCount(); }
    [[nodiscard]] auto staticInstanceCount() const noexcept -> std::uint32_t { return static_cast<std::uint32_t>(m_static.instances.size()); }
    [[nodiscard]] auto dynamicInstanceCount() const noexcept -> std::uint32_t { return static_cast<std::uint32_t>(m_dynamic.instances.size()); }

    /// @brief The distinct materials of the instances, each once.
    [[nodiscard]] auto materials() const noexcept -> std::span<const std::shared_ptr<assets::Material>> { return m_materials; }
    /// @brief Holds 'materials' by themselves, in place of the ones held before, for what draws a material without an
    ///        instance (a decal): updateMaterials keeps a parameter block for each too. None is null. One named twice, or
    ///        used by an instance as well, has one block. They join no batch.
    auto holdMaterials(std::vector<std::shared_ptr<const assets::Material>> materials) -> void;
    /// @brief The materials held by themselves (holdMaterials), each once.
    [[nodiscard]] auto heldMaterials() const noexcept -> std::span<const std::shared_ptr<const assets::Material>> { return m_heldMaterials; }
    /// @brief Writes the parameter block of frame slot 'frameIndex' of each of materials() and heldMaterials() whose
    ///        parameters changed since that slot was last written (Material::changeCount), so edits to a material reach the GPU through a block
    ///        no frame in flight reads any more. A material drawn for the first time gets its buffer here, with a block
    ///        per frame in flight; the buffers of materials that died since are freed (the device defers that until
    ///        the frames in flight are done with them). Call once per frame, before recording a graph that draws the
    ///        instances, always with the same device and 'framesInFlight'.
    /// @return An error if a buffer cannot be created; the materials before it are updated, the rest not.
    [[nodiscard]] auto updateMaterials(rhi::Device& device, std::uint32_t frameIndex, std::uint32_t framesInFlight)
        -> std::expected<void, render_graph::Error>;
    /// @brief The address of the parameter block of frame slot 'frameIndex' of 'material', which shaders read. The
    ///        material must be one of materials() or heldMaterials() at the last updateMaterials.
    [[nodiscard]] auto parameterAddress(const assets::Material& material, std::uint32_t frameIndex) const -> rhi::DeviceAddress;

    /// @brief Keeps the skinning buffers of each instance GPU skinning deforms (detail::skinsOnGpu) and writes frame
    ///        slot 'frameIndex' of them: the palette, and a mesh block (detail::SkinnedMeshGpuData) that is the
    ///        instance's mesh with this frame's output vertices and, as its bounds, the sphere of the palette's pose
    ///        (detail::skinnedBoundingSphere), so both geometry paths and the GPU-driven culling treat it like a static
    ///        mesh, followed by last frame's output vertices for its motion vectors. Each instance has two output vertex
    ///        buffers, which swap at every endFrame: this frame's and last frame's. Buffers are created for an instance
    ///        that starts to be skinned or changes its mesh or joint count, marking it changed, and freed (deferred by the device) once it stops or is removed. Call once per frame,
    ///        with updateMaterials and the same device and 'framesInFlight'; SkinningPass then fills the output.
    /// @return An error if a buffer cannot be created; the instances before it are updated, the rest not.
    [[nodiscard]] auto updateSkinning(rhi::Device& device, std::uint32_t frameIndex, std::uint32_t framesInFlight)
        -> std::expected<void, render_graph::Error>;
    /// @brief Where the instance is skinned in frame slot 'frameIndex'; none if it has no skinning buffers (it isn't
    ///        skinned, or updateSkinning has not run since it started to be).
    [[nodiscard]] auto skinning(InstanceId id, std::uint32_t frameIndex) const -> std::optional<SkinningTarget>;
    /// @brief The address of the mesh block (assets::MeshGpuData) the instance draws in frame slot 'frameIndex': its
    ///        skinning mesh block if it has skinning buffers, else its mesh's own (StaticMesh::meshDataAddress).
    [[nodiscard]] auto meshAddress(InstanceId id, std::uint32_t frameIndex) const -> rhi::DeviceAddress;

    /// @brief Per position of staticInstances(): the instance's id.
    [[nodiscard]] auto staticIds() const noexcept -> std::span<const InstanceId> { return m_static.ids; }
    [[nodiscard]] auto dynamicIds() const noexcept -> std::span<const InstanceId> { return m_dynamic.ids; }

private:
    struct Set
    {
        std::vector<Instance> instances;
        std::vector<InstanceId> ids;                  // Per position: the id of the instance there
        std::vector<detail::GpuTransform> transforms; // Per position: the instance's
        std::vector<assets::BoundingSphere> bounds;   // Per position: the instance's, in world space
        DirtyRange dirty;
    };

    // An instance with what the store computed from it, as it moves between positions.
    struct Entry
    {
        Instance instance;
        detail::GpuTransform transform;
        assets::BoundingSphere bounds;
    };

    struct Location
    {
        bool dynamic;
        std::uint32_t position;
    };

    struct MaterialUse
    {
        std::uint32_t index;             // In m_materials
        std::uint32_t count;             // Instances using it
        assets::MaterialVariant variant; // The material's variant when first held or last synced (syncVariants)
    };

    [[nodiscard]] auto set(bool dynamic) noexcept -> Set& { return dynamic ? m_dynamic : m_static; }
    [[nodiscard]] auto location(InstanceId id) const -> const Location&;
    /// @brief The id of the batch of 'variant', created if it is new, on a freed id if there is one.
    [[nodiscard]] auto acquireBatch(const assets::MaterialVariant& variant) -> std::expected<std::uint32_t, render_graph::Error>;
    /// @brief Puts the instance named 'id' into the batch's last slot.
    auto joinBatch(InstanceId id, Instance& instance, std::uint32_t batch) -> void;
    /// @brief Takes the instance out of its batch, moving the batch's last one into its slot, and frees the batch's id
    ///        when that was the last.
    auto leaveBatch(const Instance& instance) -> void;
    auto addMaterial(const std::shared_ptr<assets::Material>& material, const assets::MaterialVariant& variant) -> void;
    /// @brief Moves every instance of 'material' to 'batch'.
    auto moveMaterial(const assets::Material* material, std::uint32_t batch) -> void;
    auto removeMaterial(const assets::Material* material) -> void;
    /// @brief updateMaterials for one material, on m_device. 'bytes' is scratch memory.
    [[nodiscard]] auto updateMaterial(const std::shared_ptr<const assets::Material>& material, std::uint32_t frameIndex,
        std::uint32_t framesInFlight, std::vector<std::byte>& bytes) -> std::expected<void, render_graph::Error>;
    /// @brief Appends 'entry' to a set, at the id's location.
    auto insert(InstanceId id, Entry entry, bool dynamic) -> void;
    /// @brief Takes the instance out of its set, moving the set's last one into its position.
    auto extract(InstanceId id) -> Entry;
    auto updateOffsets() -> void;

    Set m_static;
    Set m_dynamic;
    std::vector<std::optional<Location>> m_locations; // By InstanceId::index
    std::vector<std::uint32_t> m_freeIds;
    std::vector<InstanceId> m_moved; // The instances whose model changed since the last endFrame(), maybe repeated or removed
    std::vector<DrawBatch> m_batches;
    std::vector<std::vector<InstanceId>> m_batchMembers; // By batch id: the instance in each slot
    std::vector<std::uint32_t> m_freeBatchIds;
    std::unordered_map<assets::MaterialVariant, std::uint32_t, assets::MaterialVariant::Hash> m_batchIds;
    std::vector<std::shared_ptr<assets::Material>> m_materials;
    std::unordered_map<const assets::Material*, MaterialUse> m_materialUses;
    std::vector<std::shared_ptr<const assets::Material>> m_heldMaterials; // holdMaterials
    detail::MaterialBlockTable m_materialBlocks;

    // The skinning buffers of one skinned instance (updateSkinning).
    struct SkinBuffers
    {
        std::shared_ptr<const assets::StaticMesh> mesh; // Its vertices, indices and meshlets are read through 'blocks'
        std::uint32_t jointCount;
        rhi::BufferHandle vertices; // Two output halves of the mesh's vertex count each
        rhi::BufferHandle blocks;   // Per frame slot: an assets::MeshGpuData, then the palette at paletteOffset
        rhi::DeviceAddress verticesAddress;
        rhi::DeviceAddress blocksAddress;
        std::size_t blockStride;
        bool created{ true }; // In this frame: until endFrame (SkinningTarget::created)
    };
    auto freeSkin(SkinBuffers& skin) -> void;
    /// @brief Frees the skinning buffers of the instance id 'index', if it has any.
    auto dropSkin(std::uint32_t index) -> void;

    std::vector<std::optional<SkinBuffers>> m_skins; // By InstanceId::index
    std::uint32_t m_skinOutput{ 0 };                 // The half of each SkinBuffers::vertices this frame writes
    rhi::Device* m_device{ nullptr };                // The one updateMaterials and updateSkinning were given, which frees the buffers
};
}
