module;
#include <cassert>

module aegis.render_graph;
import std;
import aegis.core;
import aegis.rhi;

namespace aegis::render_graph
{
namespace
{
// Per-frame copies start on this boundary; generous, since shaders reach them by address.
constexpr std::size_t perFrameAlignment{ 256 };
}

ResourcePool::ResourcePool(rhi::Device& device, const ResourceDeclarations& declarations, rhi::Extent2D output,
    std::uint32_t framesInFlight) :
    m_device{ device },
    m_declarations{ declarations },
    m_output{ output },
    m_framesInFlight{ framesInFlight }
{
    assert(framesInFlight > 0 && "A frame graph needs at least one frame in flight");
}

ResourcePool::~ResourcePool()
{
    for (const auto& created : m_created)
    {
        if (const auto* texture = std::get_if<CreatedTexture>(&created))
        {
            for (const auto* perImage : { &texture->mipViews, &texture->layerViews })
            {
                for (const auto& views : *perImage)
                {
                    for (const auto view : views)
                        m_device.free(view);
                }
            }
            for (const auto& image : texture->textures)
            {
                if (image.image.isValid())
                    rhi::freeTexture(m_device, image);
            }
        }
        else if (const auto* buffer = std::get_if<CreatedBuffer>(&created))
        {
            m_device.free(buffer->buffer);
        }
    }
}

auto ResourcePool::actual(ResourceId handle) const -> std::uint32_t
{
    assert(handle.index < m_targets.size() && "Invalid frame graph resource handle, or used before compile");
    return m_targets[handle.index];
}

auto ResourcePool::textureAt(std::uint32_t entry, bool previous) const -> const rhi::Texture&
{
    if (const auto* imported = std::get_if<ImportedTexture>(&m_created[entry]))
    {
        assert(imported->texture && "Imported frame graph texture is not bound (FrameGraph::bind)");
        return *imported->texture;
    }
    const auto* created = std::get_if<CreatedTexture>(&m_created[entry]);
    assert(created && "Frame graph resource is not a texture");
    return created->textures[imageIndex(*created, previous)];
}

auto ResourcePool::imageIndex(const CreatedTexture& created, bool previous) const -> std::size_t
{
    if (created.lifetime != Lifetime::History)
        return 0;
    const auto current = m_frame % 2;
    return previous ? 1 - current : current;
}

auto ResourcePool::mipView(ResourceId handle, std::uint32_t mip) const -> rhi::ImageViewHandle
{
    const auto* created = std::get_if<CreatedTexture>(&m_created[actual(handle)]);
    assert(created && "Frame graph resource is not a texture the graph creates");
    const auto& views = created->mipViews[imageIndex(*created, m_previous[handle.index])];
    assert(mip < views.size() && "The frame graph texture has no view of this mip (it has one mip, or fewer than 'mip')");
    return views[mip];
}

auto ResourcePool::isArray(ResourceId handle) const -> bool
{
    const auto* created = std::get_if<CreatedTexture>(&m_created[actual(handle)]);
    return created && created->array;
}

auto ResourcePool::layerView(ResourceId handle, std::uint32_t layer) const -> rhi::ImageViewHandle
{
    const auto* created = std::get_if<CreatedTexture>(&m_created[actual(handle)]);
    assert(created && "Frame graph resource is not a texture the graph creates");
    const auto& views = created->layerViews[imageIndex(*created, m_previous[handle.index])];
    assert(layer < views.size() && "The frame graph texture has no view of this layer (it is no array texture, or has fewer layers)");
    return views[layer];
}

auto ResourcePool::attachmentView(ResourceId handle) const -> rhi::ImageViewHandle
{
    if (const auto layer = m_layers[handle.index])
        return layerView(handle, *layer);
    return texture(handle).view;
}

auto ResourcePool::updateViews(std::uint32_t entry) -> std::expected<void, Error>
{
    auto& created = std::get<CreatedTexture>(m_created[entry]);
    const auto& declared = m_declarations.entries()[entry];
    const bool mips = std::get<TextureDesc>(declared.info).mipLevels > 1;
    // Creates, replaces or frees 'views' so there is one per index below 'count', with the description 'descAt' gives.
    const auto update = [&](std::vector<rhi::ImageViewHandle>& views, rhi::ImageHandle image, std::uint32_t count,
                            std::string_view kind, const auto& descAt) -> std::expected<void, Error> {
        // A recreated image can have fewer mips (a tiny extent clamps the chain) or layers than the old one.
        while (views.size() > count)
        {
            m_device.free(views.back());
            views.pop_back();
        }
        for (std::uint32_t index = 0; index < count; ++index)
        {
            const auto name = std::format("{}{}{}", declared.name, kind, index);
            const rhi::ImageView::Desc desc = descAt(name, index);
            auto view = index < views.size() ? m_device.replace(views[index], image, desc)
                                             : m_device.createImageView(image, desc);
            if (!view)
                return makeError(ErrorCode::ResourceCreationFailed,
                    std::format("Failed to create a {} view of frame graph texture '{}'", kind, declared.name), view.error());
            if (index == views.size())
                views.push_back(*view);
        }
        return {};
    };

    for (std::size_t i = 0; i < (created.lifetime == Lifetime::History ? 2u : 1u); ++i)
    {
        const auto image = created.textures[i].image;
        const auto& info = m_device.get(image);
        // A view of each mip spans every layer, an array as the texture's own view is.
        const auto viewType = created.array ? std::optional{ rhi::ImageViewType::Dim2DArray } : std::nullopt;
        auto mipViews = update(created.mipViews[i], image, mips ? info.mipLevels() : 0, "Mip", [&](std::string_view name, std::uint32_t mip) {
            return rhi::ImageView::Desc{
                .name = name,
                .type = viewType,
                .range = { .baseMipLevel = mip, .mipLevelCount = 1, .arrayLayerCount = info.arrayLayers() },
                .usage = created.usage,
            };
        });
        if (!mipViews)
            return mipViews;
        // An attachment view of each layer, of mip 0: one layer is 2D.
        auto layerViews = update(created.layerViews[i], image, created.array ? info.arrayLayers() : 0, "Layer", [&](std::string_view name, std::uint32_t layer) {
            return rhi::ImageView::Desc{
                .name = name,
                .range = { .baseMipLevel = 0, .mipLevelCount = 1, .baseArrayLayer = layer, .arrayLayerCount = 1 },
                .usage = created.usage,
            };
        });
        if (!layerViews)
            return layerViews;
    }
    return {};
}

auto ResourcePool::texture(ResourceId handle) const -> const rhi::Texture&
{
    return textureAt(actual(handle), m_previous[handle.index]);
}

auto ResourcePool::isFreshAt(std::uint32_t entry) const -> bool
{
    const auto* created = std::get_if<CreatedTexture>(&m_created[entry]);
    return created && created->lifetime != Lifetime::Frame && created->fresh;
}

auto ResourcePool::isFresh(ResourceId handle) const -> bool
{
    return isFreshAt(actual(handle));
}

auto ResourcePool::beginFrame(std::uint32_t frameIndex) -> void
{
    assert(frameIndex < m_framesInFlight && "Frame index out of range: it picks one of the frames in flight");
    m_frameIndex = frameIndex;
    for (auto& created : m_created)
    {
        auto* buffer = std::get_if<CreatedBuffer>(&created);
        if (!buffer || buffer->memory != rhi::MemoryUsage::CpuRead)
            continue;
        buffer->hostCopy.resize(buffer->size);
        m_device.get(buffer->buffer).read(buffer->hostCopy.data(), buffer->size, buffer->stride * frameIndex);
    }
}

auto ResourcePool::endFrame() -> void
{
    m_frameIndex.reset();
    for (auto& created : m_created)
    {
        if (auto* texture = std::get_if<CreatedTexture>(&created))
            texture->fresh = false;
    }
    ++m_frame;
}

auto ResourcePool::bind(ResourceId handle, const rhi::Texture& texture) -> void
{
    auto* imported = std::get_if<ImportedTexture>(&m_created[actual(handle)]);
    assert(imported && "Frame graph resource is not an imported texture");
    imported->texture = texture;
}

auto ResourcePool::bind(ResourceId handle, rhi::ImageViewHandle view) -> void
{
    bind(handle, rhi::Texture{ .image = {}, .view = view });
}

auto ResourcePool::bind(ResourceId handle, rhi::BufferHandle buffer) -> void
{
    auto* imported = std::get_if<ImportedBuffer>(&m_created[actual(handle)]);
    assert(imported && "Frame graph resource is not an imported buffer");
    imported->buffer = buffer;
}

auto ResourcePool::storageDescriptor(ResourceId handle) const -> rhi::StorageImageDescriptor
{
    const auto descriptor = m_device.get(texture(handle).view).storageDescriptor();
    assert(descriptor && "Frame graph texture has no storage descriptor: no pass declares it with a storage usage");
    return *descriptor;
}

auto ResourcePool::sampledDescriptor(ResourceId handle) const -> rhi::SampledImageDescriptor
{
    const auto descriptor = m_device.get(texture(handle).view).sampledDescriptor();
    assert(descriptor && "Frame graph texture has no sampled descriptor: no pass declares it as sampled");
    return *descriptor;
}

auto ResourcePool::format(ResourceId handle) const -> rhi::Format
{
    const auto& info = m_declarations.entries()[actual(handle)].info;
    if (const auto* imported = std::get_if<ImportedTextureDesc>(&info))
        return imported->format;
    const auto* desc = std::get_if<TextureDesc>(&info);
    assert(desc && "Frame graph resource is not a texture");
    return desc->format;
}

auto ResourcePool::extent(ResourceId handle) const -> rhi::Extent2D
{
    const auto& found = texture(handle);
    // An imported image bound by its view alone (a swapchain image) has no image handle.
    if (!found.image.isValid())
        return m_device.get(found.view).extent().toExtent2D();
    return m_device.get(found.image).extent().toExtent2D();
}

auto ResourcePool::buffer(ResourceId handle) const -> const rhi::Buffer&
{
    if (const auto* imported = std::get_if<ImportedBuffer>(&m_created[actual(handle)]))
    {
        assert(imported->buffer && "Imported frame graph buffer is not bound (FrameGraph::bind)");
        return m_device.get(*imported->buffer);
    }
    const auto* created = std::get_if<CreatedBuffer>(&m_created[actual(handle)]);
    assert(created && "Frame graph resource is not a buffer");
    return m_device.get(created->buffer);
}

auto ResourcePool::memorySize(ResourceId handle) const -> std::size_t
{
    const auto& created = m_created[actual(handle)];
    if (const auto* texture = std::get_if<CreatedTexture>(&created))
    {
        const std::size_t images = texture->lifetime == Lifetime::History ? 2 : 1;
        std::size_t size{ 0 };
        for (std::size_t image = 0; image < images; ++image)
            size += m_device.get(texture->textures[image].image).memorySize();
        return size;
    }
    if (const auto* buffer = std::get_if<CreatedBuffer>(&created))
        return static_cast<std::size_t>(m_device.get(buffer->buffer).size()); // Every per-frame copy: one allocation
    return 0;
}

auto ResourcePool::totalMemorySize() const -> std::size_t
{
    std::size_t total{ 0 };
    for (std::uint32_t entry = 0; entry < m_targets.size(); ++entry)
    {
        if (m_targets[entry] == entry)
            total += memorySize(ResourceId{ entry });
    }
    return total;
}

auto ResourcePool::bufferOffset(ResourceId handle) const -> std::size_t
{
    assert(m_frameIndex && "Per-frame buffer lookups are valid only while FrameGraph::execute records a frame");
    if (std::holds_alternative<ImportedBuffer>(m_created[actual(handle)]))
        return 0;
    const auto* created = std::get_if<CreatedBuffer>(&m_created[actual(handle)]);
    assert(created && "Frame graph resource is not a buffer");
    return created->stride * *m_frameIndex;
}

auto ResourcePool::bufferAddress(ResourceId handle) const -> rhi::DeviceAddress
{
    return buffer(handle).deviceAddress() + bufferOffset(handle);
}

auto ResourcePool::write(ResourceId handle, std::span<const std::byte> data, std::size_t offset) const -> void
{
    const auto copyOffset = bufferOffset(handle); // Asserts outside a recorded frame, even with nothing to write
    assert(offset + data.size() <= bufferSize(handle) && "Write past the end of a frame graph buffer's copy");
    if (data.empty())
        return;
    buffer(handle).write(data.data(), data.size(), copyOffset + offset);
}

auto ResourcePool::read(ResourceId handle) const -> std::span<const std::byte>
{
    std::ignore = bufferOffset(handle); // Asserts outside a recorded frame
    const auto* created = std::get_if<CreatedBuffer>(&m_created[actual(handle)]);
    assert(created && created->memory == rhi::MemoryUsage::CpuRead && "Frame graph buffer is not declared with access::hostRead");
    return created->hostCopy;
}

auto ResourcePool::bufferSize(ResourceId handle) const -> std::size_t
{
    if (std::holds_alternative<ImportedBuffer>(m_created[actual(handle)]))
        return buffer(handle).size();
    const auto* created = std::get_if<CreatedBuffer>(&m_created[actual(handle)]);
    assert(created && "Frame graph resource is not a buffer");
    return created->size;
}

auto ResourcePool::resizeBuffer(ResourceId handle, std::size_t size) -> std::expected<void, Error>
{
    const auto target = actual(handle);
    auto* created = std::get_if<CreatedBuffer>(&m_created[target]);
    const auto* desc = std::get_if<BufferDesc>(&m_declarations.entries()[target].info);
    assert(desc && created && "Frame graph resource is not a created buffer");

    auto resized = createBuffer(m_declarations.entries()[target].name, { .size = size, .perFrame = desc->perFrame },
        created->usage, created->memory);
    if (!resized)
        return std::unexpected{ resized.error() };

    m_device.free(created->buffer);
    *created = *resized;
    if (created->memory == rhi::MemoryUsage::CpuRead)
        created->hostCopy.assign(created->size, std::byte{ 0 }); // What read returns until the next frame: the new buffer's zeros
    return {};
}

auto ResourcePool::reserveBuffer(ResourceId handle, std::uint32_t count, std::size_t entrySize) -> std::expected<bool, Error>
{
    assert(entrySize > 0 && "A buffer's entries need a size");
    const auto capacity = static_cast<std::uint32_t>(bufferSize(handle) / entrySize);
    const auto grown = detail::grownCapacity(capacity, count);
    if (grown == capacity)
        return false;
    if (auto resized = resizeBuffer(handle, entrySize * grown); !resized)
    {
        auto error = resized.error();
        error.message = std::format("{} entries need {} bytes, the buffer holds {}: {}", count, entrySize * grown,
            entrySize * capacity, error.message);
        return std::unexpected{ std::move(error) };
    }
    return true;
}

auto ResourcePool::createBuffer(const std::string& name, const BufferDesc& desc, rhi::BufferUsage usage,
    rhi::MemoryUsage memory) const -> std::expected<CreatedBuffer, Error>
{
    const auto stride = desc.perFrame ? core::alignTo(desc.size, perFrameAlignment) : 0;
    auto buffer = m_device.createBuffer({
        .name = name,
        .size = desc.perFrame ? stride * m_framesInFlight : desc.size,
        .usage = usage,
        .memory = memory,
    });
    if (!buffer)
        return makeError(ErrorCode::ResourceCreationFailed, std::format("Failed to create frame graph buffer '{}'", name), buffer.error());
    if (memory == rhi::MemoryUsage::CpuRead)
    {
        // Read from the host before the GPU first wrote it: zeros, not whatever the memory held.
        const auto& created = m_device.get(*buffer);
        const std::vector<std::byte> zeros(created.size());
        created.write(zeros.data(), zeros.size());
    }
    return CreatedBuffer{ .buffer = *buffer, .stride = stride, .usage = usage, .memory = memory, .size = desc.size };
}

auto ResourcePool::textureDesc(std::uint32_t entry, const CreatedTexture& created) const -> rhi::Texture::Desc
{
    const auto& declared = m_declarations.entries()[entry];
    const auto& desc = std::get<TextureDesc>(declared.info);
    const auto extent = created.resized.value_or(detail::textureExtent(desc, declared.scope ? scopeExtent(*declared.scope) : m_output));
    return {
        .name = declared.name,
        .extent = rhi::Extent3D{ extent },
        .format = desc.format,
        .usage = created.usage,
        .mipLevels = desc.mipLevels,
        .arrayLayers = created.arrayLayers,
        // An array stays one at a single layer, so shaders keep sampling it as one.
        .viewType = created.array ? std::optional{ rhi::ImageViewType::Dim2DArray } : std::nullopt,
    };
}

auto ResourcePool::scopeExtent(std::uint32_t scope) const -> rhi::Extent2D
{
    assert(scope < m_scopeExtents.size() && "Invalid frame graph scope, or used before compile");
    return m_scopeExtents[scope].value_or(m_output);
}

auto ResourcePool::resize(rhi::Extent2D output) -> std::expected<void, Error>
{
    m_output = output;
    return recreate(detail::OutputResize{});
}

auto ResourcePool::resize(std::uint32_t scope, rhi::Extent2D extent) -> std::expected<void, Error>
{
    assert(scope < m_scopeExtents.size() && "Invalid frame graph scope, or used before compile");
    m_scopeExtents[scope] = extent;
    return recreate(detail::ScopeResize{ scope });
}

auto ResourcePool::resizeTexture(std::uint32_t entry, rhi::Extent2D extent, std::uint32_t arrayLayers) -> std::expected<void, Error>
{
    assert(arrayLayers > 0 && extent.x > 0 && extent.y > 0 && "A frame graph texture has at least one layer and texel");
    auto& created = std::get<CreatedTexture>(m_created[entry]);
    created.resized = extent;
    created.arrayLayers = arrayLayers;
    created.array = created.array || arrayLayers > 1; // An array stays one, so its view keeps its type
    return recreate(detail::TextureResize{ entry });
}

auto ResourcePool::recreate(const detail::Resize& resize) -> std::expected<void, Error>
{
    std::vector<std::uint32_t> resized;
    for (std::uint32_t i = 0; i < m_created.size(); ++i)
    {
        if (const auto* created = std::get_if<CreatedTexture>(&m_created[i]); created && created->resized)
            resized.push_back(i);
    }
    for (const auto i : detail::recreatedBy(m_declarations, resize, m_scopeExtents, resized))
    {
        auto& created = std::get<CreatedTexture>(m_created[i]);
        for (std::size_t image = 0; image < (created.lifetime == Lifetime::History ? 2u : 1u); ++image)
        {
            if (auto recreated = rhi::recreateTexture(m_device, created.textures[image], textureDesc(i, created)); !recreated)
                return makeError(ErrorCode::ResourceCreationFailed,
                    std::format("Failed to recreate frame graph texture '{}'", m_declarations.entries()[i].name), recreated.error());
        }
        if (auto views = updateViews(i); !views)
            return views;
        created.fresh = true; // The new images hold nothing of the previous frame
    }
    return {};
}

auto ResourcePool::createResources(const GraphPlan& plan) -> std::expected<void, Error>
{
    const auto entries = m_declarations.entries();
    m_targets.clear();
    m_previous.clear();
    m_layers.clear();
    std::vector<bool> layered(entries.size(), false); // Per created entry: a declaration names a layer of it
    for (std::uint32_t i = 0; i < entries.size(); ++i)
    {
        m_targets.push_back(plan.entries[i].target);
        m_previous.push_back(plan.entries[i].previous);
        m_layers.push_back(entries[i].access.layer);
        if (entries[i].access.layer)
            layered[plan.entries[i].target] = true;
    }
    m_scopeExtents.clear();
    for (const auto& scope : m_declarations.scopes())
        m_scopeExtents.push_back(scope.extent);
    m_created.resize(entries.size());
    for (std::uint32_t i = 0; i < entries.size(); ++i)
    {
        const auto& entry = entries[i];
        if (const auto* desc = std::get_if<TextureDesc>(&entry.info))
        {
            // Stored image by image, so the destructor frees the first of a pair whose second failed.
            assert(desc->arrayLayers > 0 && "A frame graph texture has at least one layer");
            auto& created = m_created[i].emplace<CreatedTexture>(CreatedTexture{
                .lifetime = desc->lifetime,
                .usage = plan.entries[i].imageUsage,
                .array = desc->arrayLayers > 1 || layered[i],
                .arrayLayers = desc->arrayLayers,
            });
            for (std::size_t image = 0; image < (desc->lifetime == Lifetime::History ? 2u : 1u); ++image)
            {
                auto texture = rhi::createTexture(m_device, textureDesc(i, created));
                if (!texture)
                    return makeError(ErrorCode::ResourceCreationFailed, std::format("Failed to create frame graph texture '{}'", entry.name), texture.error());
                created.textures[image] = *texture;
            }
            if (auto views = updateViews(i); !views)
                return views;
        }
        else if (std::holds_alternative<ImportedTextureDesc>(entry.info))
        {
            m_created[i] = ImportedTexture{};
        }
        else if (std::holds_alternative<ImportedBufferDesc>(entry.info))
        {
            m_created[i] = ImportedBuffer{};
        }
        else if (const auto* desc = std::get_if<BufferDesc>(&entry.info))
        {
            auto buffer = createBuffer(entry.name, *desc,
                rhi::BufferUsage::Storage | rhi::BufferUsage::ShaderDeviceAddress | plan.entries[i].bufferUsage,
                plan.entries[i].hostWritten ? rhi::MemoryUsage::CpuWrite
                : plan.entries[i].hostRead  ? rhi::MemoryUsage::CpuRead
                                            : rhi::MemoryUsage::GpuOnly);
            if (!buffer)
                return std::unexpected{ buffer.error() };
            m_created[i] = *buffer;
        }
    }
    return {};
}
}

namespace aegis::render_graph::detail
{
auto recreatedBy(const ResourceDeclarations& declarations, const Resize& resize,
    std::span<const std::optional<rhi::Extent2D>> scopeExtents, std::span<const std::uint32_t> resizedTextures)
    -> std::vector<std::uint32_t>
{
    const auto entries = declarations.entries();
    std::vector<std::uint32_t> recreated;
    for (std::uint32_t i = 0; i < entries.size(); ++i)
    {
        const auto* desc = std::get_if<TextureDesc>(&entries[i].info);
        if (!desc)
            continue;
        const auto scope = entries[i].scope;
        // A texture with an extent of its own, declared or from a texture resize, follows neither the output nor its scope.
        const bool follows = followsOutput(*desc) && !std::ranges::contains(resizedTextures, i);
        const bool recreates = core::match(
            resize,
            [&](OutputResize) { return follows && (!scope || !scopeExtents[*scope]); },
            [&](ScopeResize resized) { return follows && scope == resized.scope; },
            [&](TextureResize resized) { return i == resized.entry; });
        if (recreates)
            recreated.push_back(i);
    }
    return recreated;
}
}
