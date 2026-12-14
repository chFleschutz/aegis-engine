module;
#include <cassert>

module aegis.rhi;
import std;
import :command_buffer;
import :command_pool;
import :context;
import :debug;
import :device;
import :vulkan_conversions;
import vulkan;
import aegis.rhi.types;
import aegis.core;

namespace aegis::rhi
{
namespace
{
auto subresourceRange(Format format, std::uint32_t baseMipLevel, std::uint32_t levelCount,
    std::uint32_t baseArrayLayer, std::uint32_t layerCount) -> vk::ImageSubresourceRange
{
    return vk::ImageSubresourceRange{
        .aspectMask = deriveImageAspectFlags(format),
        .baseMipLevel = baseMipLevel,
        .levelCount = levelCount,
        .baseArrayLayer = baseArrayLayer,
        .layerCount = layerCount,
    };
}

// The barrier moving 'range' of 'image' from 'oldState' to 'newState'; every image transition builds its barrier here.
auto imageBarrier(vk::Image image, const vk::ImageSubresourceRange& range, ResourceState oldState,
    ResourceState newState) -> vk::ImageMemoryBarrier2
{
    const auto src = toVulkan(oldState);
    const auto dst = toVulkan(newState);
    return vk::ImageMemoryBarrier2{
        .srcStageMask = src.stageMask,
        .srcAccessMask = src.accessMask,
        .dstStageMask = dst.stageMask,
        .dstAccessMask = dst.accessMask,
        .oldLayout = src.layout,
        .newLayout = dst.layout,
        .srcQueueFamilyIndex = vk::QueueFamilyIgnored,
        .dstQueueFamilyIndex = vk::QueueFamilyIgnored,
        .image = image,
        .subresourceRange = range,
    };
}
}

auto Attachment::color(ImageViewHandle view, ClearColor clear) -> Attachment
{
    return Attachment{
        .imageView = view,
        .loadOp = AttachmentLoadOp::Clear,
        .storeOp = AttachmentStoreOp::Store,
        .clearValue = clear,
        .state = ResourceState::colorAttachment,
    };
}

auto Attachment::colorLoad(ImageViewHandle view) -> Attachment
{
    return Attachment{
        .imageView = view,
        .loadOp = AttachmentLoadOp::Load,
        .storeOp = AttachmentStoreOp::Store,
        .state = ResourceState::colorAttachment,
    };
}

auto Attachment::depth(ImageViewHandle view, ClearDepthStencil clear) -> Attachment
{
    return Attachment{
        .imageView = view,
        .loadOp = AttachmentLoadOp::Clear,
        .storeOp = AttachmentStoreOp::Store,
        .clearValue = clear,
        .state = ResourceState::depthWrite,
    };
}

auto Attachment::depthReadOnly(ImageViewHandle view, ShaderStage sampledBy) -> Attachment
{
    return Attachment{
        .imageView = view,
        .loadOp = AttachmentLoadOp::Load,
        .storeOp = AttachmentStoreOp::None,
        .state = ResourceState::depthRead(sampledBy),
    };
}

auto CommandBuffer::begin(bool oneTimeSubmit) const -> void
{
    m_graphicsSetBound = false;
    m_computeSetBound = false;

    [[maybe_unused]] auto result = m_commandBuffer.begin({
        .flags = oneTimeSubmit
                     ? vk::CommandBufferUsageFlagBits::eOneTimeSubmit
                     : vk::CommandBufferUsageFlags{},
    });
    assert(result.has_value() && "Failed to begin command buffer");
}

auto CommandBuffer::end() const -> void
{
    [[maybe_unused]] auto result = m_commandBuffer.end();
    assert(result.has_value() && "Failed to end command buffer");
}

auto CommandBuffer::beginRendering(const RenderingCmd& desc) const -> void
{
    assert(desc.colorAttachments.size() <= maxColorAttachments);

    auto transformAttachment = [&](const Attachment& attachment) -> vk::RenderingAttachmentInfo {
        assert((attachment.state.access == Access::ColorAttachment || attachment.state.access == Access::DepthWrite ||
                   attachment.state.access == Access::DepthRead) &&
               "An attachment is rendered in an attachment state");
        const auto& view = m_device.get(attachment.imageView);
        return vk::RenderingAttachmentInfo{
            .imageView = view.vk(),
            .imageLayout = toVulkan(attachment.state).layout,
            .loadOp = toVulkan(attachment.loadOp),
            .storeOp = toVulkan(attachment.storeOp),
            .clearValue = (attachment.loadOp == AttachmentLoadOp::Clear && attachment.clearValue)
                              ? toVulkan(*attachment.clearValue)
                              : vk::ClearValue{},
        };
    };

    std::array<vk::RenderingAttachmentInfo, maxColorAttachments> colorAttachments;
    std::ranges::transform(desc.colorAttachments, colorAttachments.begin(), transformAttachment);

    auto depthAttachment = desc.depthAttachment.transform(transformAttachment);
    auto stencilAttachment = desc.stencilAttachment.transform(transformAttachment);

    vk::RenderingInfo renderingInfo{
        .renderArea = desc.area ? vk::Rect2D{ vk::Offset2D{ static_cast<std::int32_t>(desc.area->x), static_cast<std::int32_t>(desc.area->y) },
                                      vk::Extent2D{ desc.area->extent.x, desc.area->extent.y } }
                                : vk::Rect2D{ vk::Offset2D{ 0, 0 }, deriveExtent(desc) },
        .layerCount = 1,
        .viewMask = 0,
        .colorAttachmentCount = static_cast<std::uint32_t>(desc.colorAttachments.size()),
        .pColorAttachments = colorAttachments.data(),
        .pDepthAttachment = depthAttachment ? &depthAttachment.value() : nullptr,
        .pStencilAttachment = stencilAttachment ? &stencilAttachment.value() : nullptr,
    };

    m_commandBuffer.beginRendering(renderingInfo);
}

auto CommandBuffer::endRendering() const -> void
{
    m_commandBuffer.endRendering();
}

auto CommandBuffer::insertLabel(std::string_view name, std::array<float, 4> color) const -> void
{
    if constexpr (Context::enableValidation)
    {
        const std::string terminated{ name }; // Vulkan reads a null-terminated string
        vk::DebugUtilsLabelEXT label{
            .pLabelName = terminated.c_str(),
            .color = color,
        };
        m_commandBuffer.insertDebugUtilsLabelEXT(label);
    }
}

auto CommandBuffer::beginLabel(std::string_view name, std::array<float, 4> color) const -> void
{
    if constexpr (Context::enableValidation)
    {
        const std::string terminated{ name }; // Vulkan reads a null-terminated string
        vk::DebugUtilsLabelEXT label{
            .pLabelName = terminated.c_str(),
            .color = color,
        };
        m_commandBuffer.beginDebugUtilsLabelEXT(label);
    }
}

auto CommandBuffer::endLabel() const -> void
{
    if constexpr (Context::enableValidation)
    {
        m_commandBuffer.endDebugUtilsLabelEXT();
    }
}

auto CommandBuffer::bindPipeline(const Pipeline& pipeline) const -> void
{
    m_commandBuffer.bindPipeline(pipeline.bindPoint(), *pipeline);

    // Every pipeline shares one layout, so a bound set stays valid across pipeline changes: binding it
    // once per bind point and recording is enough.
    auto& setBound = pipeline.bindPoint() == vk::PipelineBindPoint::eCompute ? m_computeSetBound : m_graphicsSetBound;
    if (!setBound)
    {
        m_commandBuffer.bindDescriptorSets(pipeline.bindPoint(), m_device.pipelineLayout(), 0,
            m_device.bindlessHeap().set(), {});
        setBound = true;
    }
}

auto CommandBuffer::pushConstants(std::span<const std::byte> data, std::uint32_t offset) const -> void
{
    assert(offset % 4 == 0 && data.size() % 4 == 0 && "Push constant offset and size must be multiples of 4");
    assert(offset + data.size() <= maxPushConstantSize && "Push constants exceed the shared block");

    m_commandBuffer.pushConstants<std::byte>(m_device.pipelineLayout(), vk::ShaderStageFlagBits::eAll, offset,
        vk::ArrayProxy<const std::byte>{ static_cast<std::uint32_t>(data.size()), data.data() });
}

auto CommandBuffer::dispatch(std::uint32_t groupCountX, std::uint32_t groupCountY,
    std::uint32_t groupCountZ) const -> void
{
    m_commandBuffer.dispatch(groupCountX, groupCountY, groupCountZ);
}

auto CommandBuffer::setViewport(Extent2D extent) const -> void
{
    setViewport(Rect2D{ .extent = extent });
}

auto CommandBuffer::setViewport(Rect2D rect) const -> void
{
    vk::Viewport viewport{
        .x = static_cast<float>(rect.x),
        .y = static_cast<float>(rect.y),
        .width = static_cast<float>(rect.extent.x),
        .height = static_cast<float>(rect.extent.y),
        .minDepth = 0.0f,
        .maxDepth = 1.0f,
    };
    m_commandBuffer.setViewport(0, viewport);
}

auto CommandBuffer::setScissor(Extent2D extent) const -> void
{
    setScissor(Rect2D{ .extent = extent });
}

auto CommandBuffer::setScissor(Rect2D rect) const -> void
{
    vk::Rect2D scissor{
        .offset = { static_cast<std::int32_t>(rect.x), static_cast<std::int32_t>(rect.y) },
        .extent = { rect.extent.x, rect.extent.y },
    };
    m_commandBuffer.setScissor(0, scissor);
}

auto CommandBuffer::draw(std::uint32_t vertexCount, std::uint32_t instanceCount, std::uint32_t firstVertex,
    std::uint32_t firstInstance) const -> void
{
    m_commandBuffer.draw(vertexCount, instanceCount, firstVertex, firstInstance);
}

auto CommandBuffer::bindIndexBuffer(const Buffer& buffer, std::size_t offset) const -> void
{
    m_commandBuffer.bindIndexBuffer(buffer.vk(), offset, vk::IndexType::eUint32);
}

auto CommandBuffer::drawIndexed(std::uint32_t indexCount, std::uint32_t instanceCount, std::uint32_t firstIndex,
    std::int32_t vertexOffset, std::uint32_t firstInstance) const -> void
{
    m_commandBuffer.drawIndexed(indexCount, instanceCount, firstIndex, vertexOffset, firstInstance);
}

auto CommandBuffer::drawMeshTasksIndirectCount(const Buffer& commands, std::size_t offset, const Buffer& counts,
    std::size_t countOffset, std::uint32_t maxDrawCount) const -> void
{
    constexpr auto stride = static_cast<std::uint32_t>(sizeof(vk::DrawMeshTasksIndirectCommandEXT));
    m_commandBuffer.drawMeshTasksIndirectCountEXT(commands.vk(), offset, counts.vk(), countOffset, maxDrawCount, stride);
}

auto CommandBuffer::fillBuffer(const Buffer& buffer, std::uint32_t value, std::size_t offset, std::size_t size) const
    -> void
{
    m_commandBuffer.fillBuffer(buffer.vk(), offset, size, value);
}

auto CommandBuffer::blit(ImageViewHandle src, ImageViewHandle dst, Filter filter) const -> void
{
    const auto& srcView = m_device.get(src);
    const auto& dstView = m_device.get(dst);

    const auto layers = [](const ImageView& view) {
        return vk::ImageSubresourceLayers{
            .aspectMask = deriveImageAspectFlags(view.format()),
            .mipLevel = view.range().baseMipLevel,
            .baseArrayLayer = view.range().baseArrayLayer,
            .layerCount = view.range().arrayLayerCount,
        };
    };
    const auto corner = [](const ImageView& view) {
        return vk::Offset3D{
            .x = static_cast<std::int32_t>(view.extent().x),
            .y = static_cast<std::int32_t>(view.extent().y),
            .z = static_cast<std::int32_t>(view.extent().z),
        };
    };

    const vk::ImageBlit2 region{
        .srcSubresource = layers(srcView),
        .srcOffsets = std::array{ vk::Offset3D{ 0, 0, 0 }, corner(srcView) },
        .dstSubresource = layers(dstView),
        .dstOffsets = std::array{ vk::Offset3D{ 0, 0, 0 }, corner(dstView) },
    };
    m_commandBuffer.blitImage2(vk::BlitImageInfo2{
        .srcImage = srcView.vkImage(),
        .srcImageLayout = vk::ImageLayout::eTransferSrcOptimal,
        .dstImage = dstView.vkImage(),
        .dstImageLayout = vk::ImageLayout::eTransferDstOptimal,
        .regionCount = 1,
        .pRegions = &region,
        .filter = toVulkan(filter),
    });
}

auto CommandBuffer::transition(std::span<const ImageTransition> images,
    std::span<const MemoryDependency> memory) const -> void
{
    if (images.empty() && memory.empty())
        return;

    std::vector<vk::ImageMemoryBarrier2> imageBarriers;
    imageBarriers.reserve(images.size());
    for (const auto& transition : images)
    {
        imageBarriers.push_back(core::match(
            transition.target,
            [&](ImageHandle handle) {
                const auto& image = m_device.get(handle);
                return imageBarrier(image.vk(),
                    subresourceRange(image.format(), 0, image.mipLevels(), 0, image.arrayLayers()),
                    transition.oldState, transition.newState);
            },
            [&](ImageViewHandle handle) {
                const auto& view = m_device.get(handle);
                const auto range = view.range();
                return imageBarrier(view.vkImage(),
                    subresourceRange(view.format(), range.baseMipLevel, range.mipLevelCount, range.baseArrayLayer,
                        range.arrayLayerCount),
                    transition.oldState, transition.newState);
            }));
    }

    std::vector<vk::MemoryBarrier2> memoryBarriers;
    memoryBarriers.reserve(memory.size());
    for (const auto& dependency : memory)
    {
        const auto src = toVulkan(dependency.before);
        const auto dst = toVulkan(dependency.after);
        memoryBarriers.push_back(vk::MemoryBarrier2{
            .srcStageMask = src.stageMask,
            .srcAccessMask = src.accessMask,
            .dstStageMask = dst.stageMask,
            .dstAccessMask = dst.accessMask,
        });
    }

    m_commandBuffer.pipelineBarrier2(vk::DependencyInfo{
        .memoryBarrierCount = static_cast<std::uint32_t>(memoryBarriers.size()),
        .pMemoryBarriers = memoryBarriers.data(),
        .imageMemoryBarrierCount = static_cast<std::uint32_t>(imageBarriers.size()),
        .pImageMemoryBarriers = imageBarriers.data(),
    });
}

auto CommandBuffer::transitionImageLayout(ImageViewHandle imageViewHandle, ResourceState oldState,
    ResourceState newState) const -> void
{
    const ImageTransition transition{ .target = imageViewHandle, .oldState = oldState, .newState = newState };
    this->transition({ &transition, 1 });
}

auto CommandBuffer::transitionImageLayout(ImageHandle imageHandle, ResourceState oldState,
    ResourceState newState) const -> void
{
    const ImageTransition transition{ .target = imageHandle, .oldState = oldState, .newState = newState };
    this->transition({ &transition, 1 });
}

auto CommandBuffer::makeTransferWritesVisible() const -> void
{
    vk::MemoryBarrier2 barrier{
        .srcStageMask = vk::PipelineStageFlagBits2::eAllTransfer,
        .srcAccessMask = vk::AccessFlagBits2::eTransferWrite,
        .dstStageMask = vk::PipelineStageFlagBits2::eAllCommands,
        .dstAccessMask = vk::AccessFlagBits2::eMemoryRead | vk::AccessFlagBits2::eMemoryWrite,
    };

    m_commandBuffer.pipelineBarrier2(vk::DependencyInfo{
        .memoryBarrierCount = 1,
        .pMemoryBarriers = &barrier,
    });
}

auto CommandBuffer::memoryBarrier(ResourceState before, ResourceState after) const -> void
{
    const MemoryDependency dependency{ .before = before, .after = after };
    transition({}, { &dependency, 1 });
}

auto CommandBuffer::generateMipmaps(ImageHandle imageHandle, ResourceState currentState) const
    -> void
{
    if (currentState != ResourceState::copyDst)
        transitionImageLayout(imageHandle, currentState, ResourceState::copyDst);

    auto& image = m_device.get(imageHandle);
    assert(m_device.supportsMipGeneration(image.format()) && "Format cannot be mip-mapped by linear blits");
    auto aspectMask = deriveImageAspectFlags(image.format());
    auto mipToTransferSrcBarrier = imageBarrier(image.vk(),
        subresourceRange(image.format(), 0, 1, 0, image.arrayLayers()), ResourceState::copyDst,
        ResourceState::copySrc);

    vk::ImageBlit2 blit{
        .srcSubresource = vk::ImageSubresourceLayers{
            .aspectMask = aspectMask,
            .baseArrayLayer = 0,
            .layerCount = image.arrayLayers(),
        },
        .dstSubresource = vk::ImageSubresourceLayers{
            .aspectMask = aspectMask,
            .baseArrayLayer = 0,
            .layerCount = image.arrayLayers(),
        },
    };

    for (std::uint32_t i = 1; i < image.mipLevels(); ++i)
    {
        mipToTransferSrcBarrier.subresourceRange.baseMipLevel = i - 1;
        m_commandBuffer.pipelineBarrier2(vk::DependencyInfo{
            .imageMemoryBarrierCount = 1,
            .pImageMemoryBarriers = &mipToTransferSrcBarrier,
        });

        auto toOffset = [](Extent3D extent) {
            return vk::Offset3D{
                .x = static_cast<std::int32_t>(extent.x),
                .y = static_cast<std::int32_t>(extent.y),
                .z = static_cast<std::int32_t>(extent.z),
            };
        };

        blit.srcSubresource.mipLevel = i - 1;
        blit.srcOffsets = std::array{
            vk::Offset3D{ 0, 0, 0 },
            toOffset(detail::mipExtent(image.extent(), i - 1)),
        };
        blit.dstSubresource.mipLevel = i;
        blit.dstOffsets = std::array{
            vk::Offset3D{ 0, 0, 0 },
            toOffset(detail::mipExtent(image.extent(), i)),
        };

        m_commandBuffer.blitImage2(vk::BlitImageInfo2{
            .srcImage = image.vk(),
            .srcImageLayout = vk::ImageLayout::eTransferSrcOptimal,
            .dstImage = image.vk(),
            .dstImageLayout = vk::ImageLayout::eTransferDstOptimal,
            .regionCount = 1,
            .pRegions = &blit,
            .filter = vk::Filter::eLinear,
        });
    }

    // Transition last level so the image is fully in transfer src optimal layout
    mipToTransferSrcBarrier.subresourceRange.baseMipLevel = image.mipLevels() - 1;
    mipToTransferSrcBarrier.dstStageMask = vk::PipelineStageFlagBits2::eNone;
    mipToTransferSrcBarrier.dstAccessMask = vk::AccessFlagBits2::eNone;
    m_commandBuffer.pipelineBarrier2(vk::DependencyInfo{
        .imageMemoryBarrierCount = 1,
        .pImageMemoryBarriers = &mipToTransferSrcBarrier,
    });
}

auto CommandBuffer::resetQueries(const QueryPool& pool, std::uint32_t first, std::uint32_t count) const
    -> void
{
    m_commandBuffer.resetQueryPool(pool.vk(), first, count);
}

auto CommandBuffer::writeTimestamp(const QueryPool& pool, std::uint32_t query, TimestampStage stage) const
    -> void
{
    m_commandBuffer.writeTimestamp2(toVulkan(stage), pool.vk(), query);
}

auto CommandBuffer::copyBuffer(const Buffer& src, const Buffer& dst, std::size_t size, std::size_t srcOffset,
    std::size_t dstOffset) const -> void
{
    vk::BufferCopy2 copyRegion{
        .srcOffset = srcOffset,
        .dstOffset = dstOffset,
        .size = size,
    };

    m_commandBuffer.copyBuffer2(vk::CopyBufferInfo2{
        .srcBuffer = src.vk(),
        .dstBuffer = dst.vk(),
        .regionCount = 1,
        .pRegions = &copyRegion,
    });
}

namespace
{
auto toVulkanRegions(std::span<const BufferImageCopy> regions, vk::ImageAspectFlags aspectMask)
    -> std::vector<vk::BufferImageCopy2>
{
    std::vector<vk::BufferImageCopy2> result;
    result.reserve(regions.size());
    std::ranges::transform(regions, std::back_inserter(result), [&](const auto& region) {
        return vk::BufferImageCopy2{
            .bufferOffset = region.bufferOffset,
            // Zero means "tightly packed to imageExtent", which is the layout
            // detail::subresourceFootprints produces.
            .bufferRowLength = 0,
            .bufferImageHeight = 0,
            .imageSubresource = vk::ImageSubresourceLayers{
                .aspectMask = aspectMask,
                .mipLevel = region.mipLevel,
                .baseArrayLayer = region.baseArrayLayer,
                .layerCount = region.arrayLayerCount,
            },
            .imageOffset = vk::Offset3D{
                static_cast<std::int32_t>(region.imageOffset.x),
                static_cast<std::int32_t>(region.imageOffset.y),
                static_cast<std::int32_t>(region.imageOffset.z),
            },
            .imageExtent = toVulkan(region.extent),
        };
    });
    return result;
}
}

auto CommandBuffer::copyBufferToImage(const Buffer& src, ImageHandle dst,
    std::span<const BufferImageCopy> regions) const -> void
{
    if (regions.empty())
        return;

    const auto& image = m_device.get(dst);
    const auto copyRegions = toVulkanRegions(regions, deriveImageAspectFlags(image.format()));

    m_commandBuffer.copyBufferToImage2(vk::CopyBufferToImageInfo2{
        .srcBuffer = src.vk(),
        .dstImage = image.vk(),
        .dstImageLayout = vk::ImageLayout::eTransferDstOptimal,
        .regionCount = static_cast<std::uint32_t>(copyRegions.size()),
        .pRegions = copyRegions.data(),
    });
}

auto CommandBuffer::copyImageToBuffer(ImageHandle src, const Buffer& dst,
    std::span<const BufferImageCopy> regions) const -> void
{
    if (regions.empty())
        return;

    const auto& image = m_device.get(src);
    const auto copyRegions = toVulkanRegions(regions, deriveImageAspectFlags(image.format()));

    m_commandBuffer.copyImageToBuffer2(vk::CopyImageToBufferInfo2{
        .srcImage = image.vk(),
        .srcImageLayout = vk::ImageLayout::eTransferSrcOptimal,
        .dstBuffer = dst.vk(),
        .regionCount = static_cast<std::uint32_t>(copyRegions.size()),
        .pRegions = copyRegions.data(),
    });
}

auto CommandBuffer::create(const Device& device, const Desc& desc) -> std::expected<CommandBuffer, Error>
{
    vk::CommandBufferAllocateInfo info{
        .commandPool = *desc.pool,
        .level = vk::CommandBufferLevel::ePrimary,
        .commandBufferCount = 1,
    };

    auto commandBuffer = device.device().allocateCommandBuffers(info);
    if (!commandBuffer.has_value())
        return makeError(toRHI(commandBuffer.error()));

    debug::setName(*device, *commandBuffer->front(), desc.name);

    return CommandBuffer{ device, std::move(commandBuffer->front()) };
}

CommandBuffer::CommandBuffer(const Device& device, vk::raii::CommandBuffer cmdBuffer) :
    m_device{ device },
    m_commandBuffer{ std::move(cmdBuffer) }
{
}

auto CommandBuffer::deriveExtent(const RenderingCmd& cmd) const -> vk::Extent2D
{
    if (!cmd.colorAttachments.empty())
    {
        const auto& image = m_device.get(cmd.colorAttachments.front().imageView);
        return vk::Extent2D{ image.extent().x, image.extent().y };
    }

    for (const auto& attachment : { cmd.depthAttachment, cmd.stencilAttachment })
    {
        if (!attachment)
            continue;
        const auto& image = m_device.get(attachment->imageView);
        return vk::Extent2D{ image.extent().x, image.extent().y };
    }

    assert(false && "RenderingCmd has no attachments");
    std::unreachable();
}
}
