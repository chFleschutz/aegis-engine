module;
#include <cassert>

module aegis.render_passes.scene;
import std;
import aegis.assets;
import aegis.core;
import aegis.math;
import aegis.render_graph;
import aegis.rhi;

namespace aegis::render_passes
{
namespace
{
static_assert(detail::skinPaletteOffset >= sizeof(detail::SkinnedMeshGpuData) && detail::skinPaletteOffset % 16 == 0);

auto markDirty(DirtyRange& dirty, std::uint32_t position) -> void
{
    dirty = dirty.merged({ position, position + 1 });
}

// The pose's bounds only when GPU skinning would deform the mesh: one without skin weights is drawn undeformed from its
// own block, whose sphere the GPU-driven culling reads.
auto worldBounds(const Instance& instance) -> assets::BoundingSphere
{
    if (instance.skeleton && instance.palette.size() == instance.skeleton->joints.size() && (!instance.mesh || instance.mesh->skinned()))
    {
        if (const auto skinned = detail::skinnedBoundingSphere(instance.palette, *instance.skeleton))
            return detail::worldBoundingSphere(instance.model, *skinned);
    }
    return detail::worldBoundingSphere(instance.model, instance.mesh ? instance.mesh->bounds() : assets::BoundingSphere{});
}

// The point 'rows' (detail::toModelRows) moves 'point' to.
auto transformPoint(const math::Float3x4& rows, const math::Float3& point) -> math::Float3
{
    const math::Float4 homogeneous{ point, 1.0f };
    return { math::dot(rows.row(0), homogeneous), math::dot(rows.row(1), homogeneous), math::dot(rows.row(2), homogeneous) };
}
}

namespace detail
{
auto skinsOnGpu(const Instance& instance) -> bool
{
    return instance.mesh && instance.mesh->skinned() && instance.skeleton && !instance.palette.empty() &&
           instance.palette.size() == instance.skeleton->joints.size();
}

auto jointPalette(std::span<const math::Float4x4> joints, const assets::Skeleton& skeleton) -> std::vector<math::Float3x4>
{
    assert(joints.size() == skeleton.joints.size() && "A joint palette needs one matrix per joint");
    std::vector<math::Float3x4> palette;
    palette.reserve(joints.size());
    for (std::size_t joint = 0; joint < joints.size(); ++joint)
        palette.push_back(toModelRows(joints[joint] * skeleton.joints[joint].inverseBind));
    return palette;
}

auto skinnedBoundingSphere(std::span<const math::Float3x4> palette, const assets::Skeleton& skeleton)
    -> std::optional<assets::BoundingSphere>
{
    assert(palette.size() == skeleton.joints.size() && "A skinned instance's palette needs one matrix per joint");

    // The joints' spheres, then a sphere around them, centred in their box.
    std::vector<assets::BoundingSphere> spheres;
    spheres.reserve(palette.size());
    math::Float3 low{ std::numeric_limits<float>::max() };
    math::Float3 high{ std::numeric_limits<float>::lowest() };
    for (std::size_t index = 0; index < palette.size(); ++index)
    {
        const auto& joint = skeleton.joints[index];
        if (joint.radius <= 0.0f)
            continue;
        // The joint's bind position is where the inverse of its inverse bind matrix puts the origin.
        const math::Float3 bindPosition{ math::affineInverse(joint.inverseBind).column(3) };
        const assets::BoundingSphere sphere{
            .center = transformPoint(palette[index], bindPosition),
            .radius = joint.radius * math::maxScale(math::Float3x3{ palette[index] }),
        };
        low = math::min(low, sphere.center - math::Float3{ sphere.radius });
        high = math::max(high, sphere.center + math::Float3{ sphere.radius });
        spheres.push_back(sphere);
    }
    if (spheres.empty())
        return std::nullopt;

    assets::BoundingSphere bounds{ .center = (low + high) * 0.5f, .radius = 0.0f };
    for (const auto& sphere : spheres)
        bounds.radius = std::max(bounds.radius, math::length(sphere.center - bounds.center) + sphere.radius);
    return bounds;
}
}

auto InstanceStore::add(Instance instance, const assets::MaterialVariant& variant, bool dynamic)
    -> std::expected<InstanceId, render_graph::Error>
{
    assert(variant.materialTemplate && "An instance needs a material template");
    auto batch = acquireBatch(variant);
    if (!batch)
        return std::unexpected{ batch.error() };

    InstanceId id{ static_cast<std::uint32_t>(m_locations.size()) };
    if (!m_freeIds.empty())
    {
        id.index = m_freeIds.back();
        m_freeIds.pop_back();
    }
    else
    {
        m_locations.emplace_back();
    }

    instance.previousModel = instance.model;
    instance.previousPalette = instance.palette;
    joinBatch(id, instance, *batch);
    addMaterial(instance.material, variant);
    const auto transform = detail::toGpuTransform(instance.model);
    const auto bounds = worldBounds(instance);
    insert(id, Entry{ .instance = std::move(instance), .transform = transform, .bounds = bounds }, dynamic);
    updateOffsets();
    return id;
}

auto InstanceStore::remove(InstanceId id) -> void
{
    const auto instance = extract(id).instance;
    leaveBatch(instance);
    removeMaterial(instance.material.get());
    m_locations[id.index].reset();
    m_freeIds.push_back(id.index);
    // A later instance may get the id: it must not draw this one's skinning buffers.
    dropSkin(id.index);
    updateOffsets();
}

auto InstanceStore::update(InstanceId id, Instance instance, const assets::MaterialVariant& variant)
    -> std::expected<void, render_graph::Error>
{
    assert(variant.materialTemplate && "An instance needs a material template");
    const auto [dynamic, position] = location(id);
    auto& current = set(dynamic).instances[position];

    if (variant != m_batches[current.drawBatch].variant)
    {
        // Leaving first frees the current batch if this is its last instance, making room for the new variant at the
        // batch limit. Acquiring fails only if it was not freed, and then the instance rejoins it.
        // Rejoining takes the batch's last slot, so the instance's slot may change even then.
        const auto previous = current.drawBatch;
        leaveBatch(current);
        auto batch = acquireBatch(variant);
        joinBatch(id, current, batch ? *batch : previous);
        markDirty(set(dynamic).dirty, position);
        if (!batch)
            return std::unexpected{ batch.error() };
        updateOffsets();
    }
    if (instance.material != current.material)
    {
        addMaterial(instance.material, variant);
        removeMaterial(current.material.get());
        current.material = std::move(instance.material);
        markDirty(set(dynamic).dirty, position);
    }
    if (instance.tint != current.tint)
    {
        current.tint = instance.tint;
        markDirty(set(dynamic).dirty, position);
    }
    bool boundsChanged{ false };
    if (instance.mesh != current.mesh)
    {
        current.mesh = std::move(instance.mesh);
        markDirty(set(dynamic).dirty, position);
        boundsChanged = true;
    }
    if (instance.skeleton != current.skeleton)
    {
        current.skeleton = std::move(instance.skeleton);
        markDirty(set(dynamic).dirty, position);
        boundsChanged = true;
    }
    if (instance.palette != current.palette)
    {
        // previousPalette stays the palette of the frame's start until endFrame, unless the palette has another size
        // now (another skeleton): that one has no motion.
        current.palette = std::move(instance.palette);
        if (current.previousPalette.size() != current.palette.size())
            current.previousPalette = current.palette;
        markDirty(set(dynamic).dirty, position);
        m_moved.push_back(id);
        boundsChanged = true;
    }
    if (!detail::sameModel(instance.model, current.model))
    {
        // previousModel stays the model of the frame's start until endFrame.
        current.model = instance.model;
        set(dynamic).transforms[position] = detail::toGpuTransform(current.model);
        markDirty(set(dynamic).dirty, position);
        m_moved.push_back(id);
        boundsChanged = true;
    }
    if (boundsChanged)
        set(dynamic).bounds[position] = worldBounds(current);
    return {};
}

InstanceStore::~InstanceStore()
{
    if (m_device)
    {
        for (const auto buffer : m_materialBlocks.dropAll())
            m_device->free(buffer);
        for (auto& skin : m_skins)
        {
            if (skin)
                freeSkin(*skin);
        }
    }
}

auto InstanceStore::freeSkin(SkinBuffers& skin) -> void
{
    m_device->free(skin.vertices);
    m_device->free(skin.blocks);
}

auto InstanceStore::dropSkin(std::uint32_t index) -> void
{
    if (index >= m_skins.size() || !m_skins[index])
        return;
    // Buffers exist only once updateSkinning was given the device.
    freeSkin(*m_skins[index]);
    m_skins[index].reset();
}

auto InstanceStore::updateSkinning(rhi::Device& device, std::uint32_t frameIndex, std::uint32_t framesInFlight)
    -> std::expected<void, render_graph::Error>
{
    assert(frameIndex < framesInFlight);
    assert((!m_device || m_device == &device) && "An InstanceStore keeps its skinning buffers on one device");
    m_device = &device;

    // Free the buffers of the instances that are gone, no longer skinned, or skin another mesh or skeleton now.
    m_skins.resize(std::max(m_skins.size(), m_locations.size()));
    for (std::uint32_t index = 0; index < m_skins.size(); ++index)
    {
        auto& skin = m_skins[index];
        if (!skin)
            continue;
        const InstanceId id{ index };
        if (contains(id))
        {
            const auto& instance = get(id);
            if (detail::skinsOnGpu(instance) && instance.mesh == skin->mesh && instance.palette.size() == skin->jointCount)
                continue;
            // It draws its mesh's own block again.
            const auto [dynamic, position] = location(id);
            markDirty(set(dynamic).dirty, position);
        }
        freeSkin(*skin);
        skin.reset();
    }

    std::vector<std::byte> block;
    for (const bool dynamic : { false, true })
    {
        auto& target = set(dynamic);
        for (std::uint32_t position = 0; position < target.instances.size(); ++position)
        {
            const auto& instance = target.instances[position];
            if (!detail::skinsOnGpu(instance))
                continue;
            auto& skin = m_skins[target.ids[position].index];
            const auto& source = instance.mesh->gpuData();
            if (!skin)
            {
                const auto jointCount = static_cast<std::uint32_t>(instance.palette.size());
                const auto stride = core::alignTo(detail::skinPaletteOffset + sizeof(math::Float3x4) * jointCount, 16);
                auto vertices = device.createBuffer({
                    .name = "SkinnedVertices",
                    .size = sizeof(assets::Vertex) * source.vertexCount * 2,
                    .usage = rhi::BufferUsage::Storage | rhi::BufferUsage::ShaderDeviceAddress,
                    .memory = rhi::MemoryUsage::GpuOnly,
                });
                if (!vertices)
                    return render_graph::makeError(vertices.error(), "Failed to create a skinned vertex buffer");
                auto blocks = device.createBuffer({
                    .name = "SkinnedMesh",
                    .size = stride * framesInFlight,
                    .usage = rhi::BufferUsage::Storage | rhi::BufferUsage::ShaderDeviceAddress,
                    .memory = rhi::MemoryUsage::CpuWrite,
                });
                if (!blocks)
                {
                    device.free(*vertices);
                    return render_graph::makeError(blocks.error(), "Failed to create a skinned mesh block buffer");
                }
                skin = SkinBuffers{
                    .mesh = instance.mesh,
                    .jointCount = jointCount,
                    .vertices = *vertices,
                    .blocks = *blocks,
                    .verticesAddress = device.get(*vertices).deviceAddress(),
                    .blocksAddress = device.get(*blocks).deviceAddress(),
                    .blockStride = stride,
                };
                // Its GPU copies draw the new block from now on.
                markDirty(target.dirty, position);
            }

            const auto half = sizeof(assets::Vertex) * source.vertexCount;
            detail::SkinnedMeshGpuData mesh{ .mesh = source, .previousVertices = skin->verticesAddress + half * (1 - m_skinOutput) };
            mesh.mesh.vertices = skin->verticesAddress + half * m_skinOutput;
            mesh.mesh.bounds = detail::skinnedBoundingSphere(instance.palette, *instance.skeleton).value_or(source.bounds);
            const auto palette = std::as_bytes(std::span{ instance.palette });
            block.assign(detail::skinPaletteOffset + palette.size(), std::byte{ 0 });
            std::memcpy(block.data(), &mesh, sizeof(mesh));
            std::ranges::copy(palette, block.begin() + detail::skinPaletteOffset);
            device.get(skin->blocks).write(block.data(), block.size(), frameIndex * skin->blockStride);
        }
    }
    return {};
}

auto InstanceStore::skinning(InstanceId id, std::uint32_t frameIndex) const -> std::optional<SkinningTarget>
{
    if (id.index >= m_skins.size() || !m_skins[id.index])
        return std::nullopt;
    const auto& skin = *m_skins[id.index];
    const auto& source = skin.mesh->gpuData();
    const auto half = sizeof(assets::Vertex) * source.vertexCount;
    return SkinningTarget{
        .sourceVertices = source.vertices,
        .skinWeights = skin.mesh->skinWeightsAddress(),
        .palette = skin.blocksAddress + frameIndex * skin.blockStride + detail::skinPaletteOffset,
        .vertices = skin.verticesAddress + half * m_skinOutput,
        .previousVertices = skin.verticesAddress + half * (1 - m_skinOutput),
        .vertexCount = source.vertexCount,
        .jointCount = skin.jointCount,
        .created = skin.created,
    };
}

auto InstanceStore::meshAddress(InstanceId id, std::uint32_t frameIndex) const -> rhi::DeviceAddress
{
    if (id.index < m_skins.size() && m_skins[id.index])
        return m_skins[id.index]->blocksAddress + frameIndex * m_skins[id.index]->blockStride;
    const auto& instance = get(id);
    assert(instance.mesh && "The instance has no mesh to draw");
    return instance.mesh->meshDataAddress();
}

auto InstanceStore::updateMaterials(rhi::Device& device, std::uint32_t frameIndex, std::uint32_t framesInFlight)
    -> std::expected<void, render_graph::Error>
{
    assert(frameIndex < framesInFlight);
    assert((!m_device || m_device == &device) && "An InstanceStore keeps its material buffers on one device");
    m_device = &device;

    for (const auto buffer : m_materialBlocks.dropExpired())
        device.free(buffer);

    std::vector<std::byte> bytes;
    for (const auto& material : m_materials)
    {
        if (auto updated = updateMaterial(material, frameIndex, framesInFlight, bytes); !updated)
            return updated;
    }
    for (const auto& material : m_heldMaterials)
    {
        if (auto updated = updateMaterial(material, frameIndex, framesInFlight, bytes); !updated)
            return updated;
    }
    return {};
}

auto InstanceStore::updateMaterial(const std::shared_ptr<const assets::Material>& material, std::uint32_t frameIndex,
    std::uint32_t framesInFlight, std::vector<std::byte>& bytes) -> std::expected<void, render_graph::Error>
{
    auto* block = m_materialBlocks.find(*material);
    if (!block)
    {
        const auto stride = detail::materialBlockStride(*material->materialTemplate());
        auto buffer = m_device->createBuffer({
            .name = "MaterialParameters",
            .size = stride * framesInFlight,
            .usage = rhi::BufferUsage::Storage | rhi::BufferUsage::ShaderDeviceAddress,
            .memory = rhi::MemoryUsage::CpuWrite,
        });
        if (!buffer)
            return render_graph::makeError(buffer.error(), "Failed to create a material parameter buffer");
        if (const auto replaced = m_materialBlocks.add(material, *buffer, m_device->get(*buffer).deviceAddress(), stride, framesInFlight))
            m_device->free(*replaced);
        block = m_materialBlocks.find(*material);
    }
    assert(block->written.size() == framesInFlight);
    if (!detail::MaterialBlockTable::claimSlot(*block, material->changeCount(), frameIndex))
        return {};

    bytes.assign(block->stride, std::byte{ 0 });
    assets::writeParameterBlock(*material, bytes);
    m_device->get(block->buffer).write(bytes.data(), bytes.size(), frameIndex * block->stride);
    return {};
}

auto InstanceStore::holdMaterials(std::vector<std::shared_ptr<const assets::Material>> materials) -> void
{
    assert(!std::ranges::contains(materials, nullptr) && "A held material must not be null");
    std::ranges::sort(materials);
    const auto repeated = std::ranges::unique(materials);
    materials.erase(repeated.begin(), repeated.end());
    m_heldMaterials = std::move(materials);
}

auto InstanceStore::parameterAddress(const assets::Material& material, std::uint32_t frameIndex) const -> rhi::DeviceAddress
{
    const auto* block = m_materialBlocks.find(material);
    assert(block && frameIndex < block->written.size() && "The material was not drawn at the last updateMaterials");
    return block->address + frameIndex * block->stride;
}

auto InstanceStore::syncVariants() -> std::expected<void, render_graph::Error>
{
    std::expected<void, render_graph::Error> result;
    for (const auto& material : m_materials)
    {
        auto& use = m_materialUses.at(material.get());
        if (material->materialTemplate() == use.variant.materialTemplate && material->alphaMode() == use.variant.alphaMode &&
            material->cullMode() == use.variant.cullMode)
            continue;

        auto variant = material->variant();
        auto batch = acquireBatch(variant);
        if (!batch)
        {
            if (result)
                result = std::unexpected{ batch.error() };
            continue;
        }
        moveMaterial(material.get(), *batch);
        use.variant = std::move(variant);
    }
    return result;
}

auto InstanceStore::setDynamic(InstanceId id, bool dynamic) -> void
{
    if (location(id).dynamic == dynamic)
        return;
    insert(id, extract(id), dynamic);
}

auto InstanceStore::clear() -> void
{
    m_static = {};
    m_dynamic = {};
    m_locations.clear();
    m_freeIds.clear();
    m_moved.clear();
    m_batches.clear();
    m_batchMembers.clear();
    m_freeBatchIds.clear();
    m_batchIds.clear();
    m_materials.clear();
    m_materialUses.clear();
    m_heldMaterials.clear();
    for (std::uint32_t index = 0; index < m_skins.size(); ++index)
        dropSkin(index);
}

auto InstanceStore::contains(InstanceId id) const noexcept -> bool
{
    return id.index < m_locations.size() && m_locations[id.index].has_value();
}

auto InstanceStore::get(InstanceId id) const -> const Instance&
{
    const auto [dynamic, position] = location(id);
    return (dynamic ? m_dynamic : m_static).instances[position];
}

auto InstanceStore::isDynamic(InstanceId id) const -> bool
{
    return location(id).dynamic;
}

auto InstanceStore::endFrame() noexcept -> void
{
    m_skinOutput = 1 - m_skinOutput;
    for (auto& skin : m_skins)
    {
        if (skin)
            skin->created = false;
    }
    m_static.dirty = {};
    m_dynamic.dirty = {};
    for (const auto id : m_moved)
    {
        if (!contains(id))
            continue;
        const auto [dynamic, position] = location(id);
        auto& target = set(dynamic);
        auto& instance = target.instances[position];
        if (detail::sameModel(instance.previousModel, instance.model) && instance.previousPalette == instance.palette)
            continue;
        instance.previousModel = instance.model;
        instance.previousPalette = instance.palette;
        markDirty(target.dirty, position);
    }
    m_moved.clear();
}

auto InstanceStore::markAllDirty() noexcept -> void
{
    m_static.dirty = DirtyRange::all();
    m_dynamic.dirty = DirtyRange::all();
    for (auto* target : { &m_static, &m_dynamic })
    {
        for (auto& instance : target->instances)
        {
            instance.previousModel = instance.model;
            instance.previousPalette = instance.palette;
        }
    }
    m_moved.clear();
}

auto InstanceStore::batchId(const assets::MaterialVariant& variant) const -> std::optional<std::uint32_t>
{
    const auto found = m_batchIds.find(variant);
    return found != m_batchIds.end() ? std::optional{ found->second } : std::nullopt;
}

auto InstanceStore::location(InstanceId id) const -> const Location&
{
    assert(contains(id) && "Instance id names no instance");
    return *m_locations[id.index];
}

auto InstanceStore::acquireBatch(const assets::MaterialVariant& variant) -> std::expected<std::uint32_t, render_graph::Error>
{
    if (const auto found = batchId(variant))
        return *found;

    std::uint32_t id{ 0 };
    if (!m_freeBatchIds.empty())
    {
        id = m_freeBatchIds.back();
        m_freeBatchIds.pop_back();
    }
    else if (m_batches.size() < maxDrawBatches)
    {
        id = static_cast<std::uint32_t>(m_batches.size());
        m_batches.push_back({ .id = id, .firstInstance = 0, .instanceCount = 0, .variant = {} });
        m_batchMembers.emplace_back();
    }
    else
    {
        return render_graph::makeError(render_graph::ErrorCode::LimitExceeded, std::format("Too many material variants: at most {} draw batches", maxDrawBatches));
    }
    m_batchIds.emplace(variant, id);
    m_batches[id].variant = variant;
    return id;
}

auto InstanceStore::joinBatch(InstanceId id, Instance& instance, std::uint32_t batch) -> void
{
    auto& members = m_batchMembers[batch];
    instance.drawBatch = batch;
    instance.batchSlot = static_cast<std::uint32_t>(members.size());
    members.push_back(id);
    ++m_batches[batch].instanceCount;
}

auto InstanceStore::leaveBatch(const Instance& instance) -> void
{
    auto& entry = m_batches[instance.drawBatch];
    auto& members = m_batchMembers[instance.drawBatch];
    assert(entry.instanceCount > 0 && "The batch has no instance to leave");
    assert(members.size() == entry.instanceCount && instance.batchSlot < members.size());

    // The batch's last instance takes the slot, which the GPU copy of it must learn.
    const auto slot = instance.batchSlot;
    if (slot + 1 != members.size())
    {
        members[slot] = members.back();
        const auto [dynamic, position] = location(members[slot]);
        auto& moved = set(dynamic);
        moved.instances[position].batchSlot = slot;
        markDirty(moved.dirty, position);
    }
    members.pop_back();

    if (--entry.instanceCount > 0)
        return;
    m_batchIds.erase(entry.variant);
    entry.variant = {};
    m_freeBatchIds.push_back(instance.drawBatch);
}

auto InstanceStore::addMaterial(const std::shared_ptr<assets::Material>& material, const assets::MaterialVariant& variant)
    -> void
{
    if (!material)
        return;
    const auto [use, inserted] = m_materialUses.try_emplace(material.get(),
        MaterialUse{ .index = static_cast<std::uint32_t>(m_materials.size()), .count = 0, .variant = variant });
    if (inserted)
        m_materials.push_back(material);
    ++use->second.count;
}

auto InstanceStore::moveMaterial(const assets::Material* material, std::uint32_t batch) -> void
{
    for (const bool dynamic : { false, true })
    {
        auto& source = set(dynamic);
        for (std::uint32_t position = 0; position < source.instances.size(); ++position)
        {
            auto& instance = source.instances[position];
            if (instance.material.get() != material || instance.drawBatch == batch)
                continue;
            leaveBatch(instance);
            joinBatch(source.ids[position], instance, batch);
            markDirty(source.dirty, position);
        }
    }
    updateOffsets();
}

auto InstanceStore::removeMaterial(const assets::Material* material) -> void
{
    if (!material)
        return;
    const auto use = m_materialUses.find(material);
    assert(use != m_materialUses.end());
    if (--use->second.count > 0)
        return;

    // The last material takes the removed one's place.
    const auto index = use->second.index;
    m_materialUses.erase(use);
    if (index + 1 != m_materials.size())
    {
        m_materials[index] = std::move(m_materials.back());
        m_materialUses.at(m_materials[index].get()).index = index;
    }
    m_materials.pop_back();
}

auto InstanceStore::insert(InstanceId id, Entry entry, bool dynamic) -> void
{
    auto& target = set(dynamic);
    const auto position = static_cast<std::uint32_t>(target.instances.size());
    target.instances.push_back(std::move(entry.instance));
    target.ids.push_back(id);
    target.transforms.push_back(entry.transform);
    target.bounds.push_back(entry.bounds);
    markDirty(target.dirty, position);
    m_locations[id.index] = Location{ .dynamic = dynamic, .position = position };
}

auto InstanceStore::extract(InstanceId id) -> Entry
{
    const auto [dynamic, position] = location(id);
    auto& source = set(dynamic);
    Entry entry{
        .instance = std::move(source.instances[position]),
        .transform = source.transforms[position],
        .bounds = source.bounds[position],
    };

    const auto last = static_cast<std::uint32_t>(source.instances.size() - 1);
    if (position != last)
    {
        source.instances[position] = std::move(source.instances[last]);
        source.ids[position] = source.ids[last];
        source.transforms[position] = source.transforms[last];
        source.bounds[position] = source.bounds[last];
        m_locations[source.ids[position].index]->position = position;
        markDirty(source.dirty, position);
    }
    source.instances.pop_back();
    source.ids.pop_back();
    source.transforms.pop_back();
    source.bounds.pop_back();
    return entry;
}

auto InstanceStore::updateOffsets() -> void
{
    std::uint32_t offset{ 0 };
    for (auto& batch : m_batches)
    {
        batch.firstInstance = offset;
        offset += batch.instanceCount;
    }
}

namespace detail
{
auto materialBlockStride(const assets::MaterialTemplate& materialTemplate) -> std::size_t
{
    return core::alignTo(std::max<std::size_t>(materialTemplate.parameterSize(), 16), 16);
}

auto MaterialBlockTable::find(const assets::Material& material) -> Block*
{
    const auto found = m_blocks.find(&material);
    return found != m_blocks.end() && !found->second.material.expired() ? &found->second : nullptr;
}

auto MaterialBlockTable::find(const assets::Material& material) const -> const Block*
{
    const auto found = m_blocks.find(&material);
    return found != m_blocks.end() && !found->second.material.expired() ? &found->second : nullptr;
}

auto MaterialBlockTable::add(const std::shared_ptr<const assets::Material>& material, rhi::BufferHandle buffer,
    rhi::DeviceAddress address, std::size_t stride, std::uint32_t framesInFlight) -> std::optional<rhi::BufferHandle>
{
    assert(material && !find(*material));
    Block block{
        .material = material,
        .buffer = buffer,
        .address = address,
        .stride = stride,
        .written = std::vector<std::optional<std::uint64_t>>(framesInFlight),
    };
    const auto [entry, inserted] = m_blocks.try_emplace(material.get(), std::move(block));
    if (inserted)
        return std::nullopt;
    // The block of a material that died at this address, which dropExpired has not removed yet
    const auto replaced = entry->second.buffer;
    entry->second = std::move(block);
    return replaced;
}

auto MaterialBlockTable::claimSlot(Block& block, std::uint64_t changeCount, std::uint32_t frameIndex) -> bool
{
    auto& written = block.written.at(frameIndex);
    if (written == changeCount)
        return false;
    written = changeCount;
    return true;
}

auto MaterialBlockTable::dropExpired() -> std::vector<rhi::BufferHandle>
{
    std::vector<rhi::BufferHandle> buffers;
    std::erase_if(m_blocks, [&](const auto& entry) {
        if (!entry.second.material.expired())
            return false;
        buffers.push_back(entry.second.buffer);
        return true;
    });
    return buffers;
}

auto MaterialBlockTable::dropAll() -> std::vector<rhi::BufferHandle>
{
    std::vector<rhi::BufferHandle> buffers;
    buffers.reserve(m_blocks.size());
    for (const auto& [material, block] : m_blocks)
        buffers.push_back(block.buffer);
    m_blocks.clear();
    return buffers;
}
}
}
