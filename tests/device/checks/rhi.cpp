module aegis.test;

import std;
import aegis.core;
import aegis.rhi;

namespace aegis::test
{
// The Desc -> Vulkan mapping returns vk:: types, so no unit test can reach it; validation of these
// create calls is its only coverage, hence every enum value appears once. The reuse checks pin
// that a freed bindless slot stays reserved until the GPU retires it, then returns to the heap, and
// that Device::isAlive reports the freed handle dead, also once its pool slot holds a new sampler.
auto Harness::verifySamplers() -> std::expected<void, std::string>
{
    auto linear = m_device->createSampler({ .name = "SamplerTestLinearRepeat" });
    auto nearest = m_device->createSampler({
        .name = "SamplerTestNearestClampToEdge",
        .magFilter = rhi::Filter::Nearest,
        .minFilter = rhi::Filter::Nearest,
        .mipmapMode = rhi::SamplerMipmapMode::Nearest,
        .addressMode = rhi::SamplerAddressMode::ClampToEdge,
        .maxAnisotropy = 1.0f,
    });
    auto mirrored = m_device->createSampler({
        .name = "SamplerTestMirroredRepeat",
        .addressMode = rhi::SamplerAddressMode::MirroredRepeat,
    });
    auto border = m_device->createSampler({
        .name = "SamplerTestClampToBorder",
        .addressMode = rhi::SamplerAddressMode::ClampToBorder,
        .maxLod = 0.0f,
    });
    if (!linear || !nearest || !mirrored || !border)
        return std::unexpected{ "Failed to create test samplers" };

    const auto freedIndex = m_device->get(*nearest).descriptor().index;
    if (freedIndex == m_device->get(*linear).descriptor().index)
        return std::unexpected{ "Two live samplers share a bindless slot" };

    m_device->free(*nearest);
    if (m_device->isAlive(*nearest) || !m_device->isAlive(*linear))
        return std::unexpected{ "isAlive does not tell a freed sampler from a live one" };

    auto early = m_device->createSampler({ .name = "SamplerTestBeforeRetire" });
    if (!early)
        return std::unexpected{ "Failed to create sampler after freeing one" };
    if (m_device->get(*early).descriptor().index == freedIndex)
        return std::unexpected{ "A freed sampler slot was reused before the GPU retired it" };
    // Pool slots are reused oldest first, so slots freed before this check go first; create samplers
    // until one holds the freed handle's slot.
    auto occupant = *early;
    std::vector<rhi::SamplerHandle> fillers;
    while (occupant.index() != nearest->index() && fillers.size() < 64)
    {
        auto filler = m_device->createSampler({ .name = "SamplerTestFiller" });
        if (!filler)
            return std::unexpected{ "Failed to create a sampler to fill freed pool slots" };
        fillers.push_back(*filler);
        occupant = *filler;
    }
    if (occupant.index() != nearest->index())
        return std::unexpected{ std::format("No new sampler took the freed pool slot {}", nearest->index()) };
    if (m_device->isAlive(*nearest) || !m_device->isAlive(occupant))
        return std::unexpected{ "isAlive reports a freed sampler alive once its pool slot is reused" };

    // Retire the free the way Renderer::beginFrame does: complete a submission and report it.
    if (auto result = submitAndWait("SamplerTestRetire", [](const auto&) {}); !result)
        return result;
    m_device->setFrameCompleted(m_device->graphicsQueue().lastSubmitted());

    auto reused = m_device->createSampler({ .name = "SamplerTestAfterRetire" });
    if (!reused)
        return std::unexpected{ "Failed to create sampler after retiring one" };
    const auto reusedIndex = m_device->get(*reused).descriptor().index;

    m_device->free(*linear);
    m_device->free(*mirrored);
    m_device->free(*border);
    m_device->free(*early);
    m_device->free(*reused);
    for (const auto filler : fillers)
        m_device->free(filler);

    if (reusedIndex != freedIndex)
        return std::unexpected{
            std::format("Retired sampler slot {} was not reused (got {})", freedIndex, reusedIndex)
        };

    std::println("Samplers verified: slot {} held until retired, then reused", freedIndex);
    return {};
}

// Validation is the real check: it rejects an address query on a buffer missing the usage flag,
// or on memory allocated without VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT. verifyComputeRoundTrip
// covers a shader actually reading and writing through the addresses.
auto Harness::verifyBufferDeviceAddress() -> std::expected<void, std::string>
{
    constexpr rhi::Buffer::Desc desc{
        .name = "DeviceAddressTest",
        .size = 256,
        .usage = rhi::BufferUsage::Storage | rhi::BufferUsage::ShaderDeviceAddress,
        .memory = rhi::MemoryUsage::GpuOnly,
    };
    auto first = m_device->createBuffer(desc);
    auto second = m_device->createBuffer(desc);
    if (!first || !second)
        return std::unexpected{ "Failed to create device address test buffers" };

    const auto firstAddress = m_device->get(*first).deviceAddress();
    const auto secondAddress = m_device->get(*second).deviceAddress();
    m_device->free(*first);
    m_device->free(*second);

    if (firstAddress == 0 || secondAddress == 0)
        return std::unexpected{ "Buffer device address is null" };
    if (firstAddress == secondAddress)
        return std::unexpected{ "Two live buffers share a device address" };

    std::println("Buffer device addresses verified: {:#x}, {:#x}", firstAddress, secondAddress);
    return {};
}

// A shader reads and writes through buffer device addresses it receives as push constants: the
// shared pipeline layout, pushConstants, dispatch and BDA, end to end.
auto Harness::verifyComputeRoundTrip() -> std::expected<void, std::string>
{
    constexpr std::uint32_t count{ 1000 }; // Not a multiple of the group size: the bounds check matters
    constexpr std::uint32_t groupSize{ 64 };
    constexpr auto byteSize = count * sizeof(std::uint32_t);
    std::vector<std::uint32_t> srcData(count);
    for (std::uint32_t i = 0; i < count; ++i)
        srcData[i] = i * 7;

    auto src = m_device->createBuffer({
        .name = "ComputeTestSrc",
        .size = byteSize,
        .usage = rhi::BufferUsage::Storage | rhi::BufferUsage::ShaderDeviceAddress |
                 rhi::BufferUsage::TransferDst,
        .memory = rhi::MemoryUsage::GpuOnly,
    });
    auto dst = m_device->createBuffer({
        .name = "ComputeTestDst",
        .size = byteSize,
        .usage = rhi::BufferUsage::Storage | rhi::BufferUsage::ShaderDeviceAddress |
                 rhi::BufferUsage::TransferSrc,
        .memory = rhi::MemoryUsage::GpuOnly,
    });
    auto readback = m_device->createBuffer({
        .name = "ComputeTestReadback",
        .size = byteSize,
        .usage = rhi::BufferUsage::TransferDst,
        .memory = rhi::MemoryUsage::CpuRead,
    });
    if (!src || !dst || !readback)
        return std::unexpected{ "Failed to create compute test buffers" };

    auto shader = loadSPIRV(AEGIS_TEST_SHADER_PATH);
    if (!shader)
        return std::unexpected{ shader.error() };
    auto pipeline = m_device->createPipeline(rhi::Pipeline::ComputeDesc{
        .name = "ComputeTestPipeline",
        .shader = {
            .name = "ComputeTestShader",
            .stage = rhi::ShaderStage::Compute,
            .code = *shader,
            .entryPoint = "computeMain",
        },
    });
    if (!pipeline)
        return std::unexpected{ "Failed to create compute pipeline" };

    if (!m_device->upload(*src, std::as_bytes(std::span{ srcData })))
        return std::unexpected{ "UploadManager could not stage the compute test data" };
    if (auto result = flushAndWait(); !result)
        return result;

    // Matches RoundTripConstants in shader.slang.
    struct RoundTripConstants
    {
        rhi::DeviceAddress src;
        rhi::DeviceAddress dst;
        std::uint32_t count;
    };
    const RoundTripConstants constants{
        .src = m_device->get(*src).deviceAddress(),
        .dst = m_device->get(*dst).deviceAddress(),
        .count = count,
    };

    auto ran = submitAndWait("ComputeTest", [&](const auto& cmd) {
        cmd.bindPipeline(*pipeline);
        cmd.pushConstants(constants);
        cmd.dispatch((count + groupSize - 1) / groupSize);
        cmd.memoryBarrier(rhi::ResourceState::storageWrite(rhi::ShaderStage::Compute), rhi::ResourceState::copySrc);
        cmd.copyBuffer(m_device->get(*dst), m_device->get(*readback), byteSize);
    });
    if (!ran)
        return ran;

    std::vector<std::uint32_t> dstData(count);
    m_device->get(*readback).read(reinterpret_cast<std::byte*>(dstData.data()), byteSize);

    m_device->free(*src);
    m_device->free(*dst);
    m_device->free(*readback);

    for (std::uint32_t i = 0; i < count; ++i)
    {
        if (dstData[i] != srcData[i] * 3 + 1)
        {
            return std::unexpected{
                std::format("Compute round-trip mismatch at {}: got {}, want {}", i, dstData[i], srcData[i] * 3 + 1)
            };
        }
    }

    std::println("Compute round-trip verified: {} values read and written through device addresses", count);
    return {};
}

// A shader reads one image through three views (ImageView::Desc::swizzle): alpha as opaque grey, each component from
// another place or 0, and the default, the image as it is. A swizzled storage view is refused before Vulkan sees it.
auto Harness::verifySwizzledViews() -> std::expected<void, std::string>
{
    using Component = rhi::ComponentSwizzle;
    using Texel = std::array<float, 4>;
    // Every value 0 or 255, which UNORM reads back exactly; no two components are the same in all texels
    constexpr std::array<std::array<std::uint8_t, 4>, 4> texels{ {
        { 255, 0, 0, 0 },
        { 0, 255, 0, 255 },
        { 0, 0, 255, 255 },
        { 255, 255, 0, 0 },
    } };
    constexpr std::size_t viewCount{ 3 };
    constexpr std::size_t byteSize{ viewCount * texels.size() * sizeof(Texel) };

    auto image = m_device->createImage({
        .name = "SwizzleTest",
        .extent = { 2, 2, 1 },
        .format = rhi::Format::RGBA8_UNORM,
        .usage = rhi::ImageUsage::Sampled | rhi::ImageUsage::Storage | rhi::ImageUsage::TransferDst,
    });
    auto output = m_device->createBuffer({
        .name = "SwizzleTestOutput",
        .size = byteSize,
        .usage = rhi::BufferUsage::Storage | rhi::BufferUsage::ShaderDeviceAddress | rhi::BufferUsage::TransferSrc,
        .memory = rhi::MemoryUsage::GpuOnly,
    });
    auto readback = m_device->createBuffer({
        .name = "SwizzleTestReadback",
        .size = byteSize,
        .usage = rhi::BufferUsage::TransferDst,
        .memory = rhi::MemoryUsage::CpuRead,
    });
    if (!image || !output || !readback)
        return std::unexpected{ "Failed to create the swizzle test's image and buffers" };

    const std::array<rhi::Swizzle, viewCount> swizzles{ {
        { Component::Alpha, Component::Alpha, Component::Alpha, Component::One },
        { Component::Blue, Component::Zero, Component::Red, Component::Green },
        {},
    } };
    const auto refused = m_device->createImageView(*image, { .name = "SwizzleTestStorage", .range = {}, .usage = rhi::ImageUsage::Storage, .swizzle = swizzles[0] });
    if (refused || refused.error().code != rhi::ErrorCode::InvalidArgument)
        return std::unexpected{ "A swizzled storage view was not refused as InvalidArgument" };

    // Matches SwizzleConstants in swizzle.slang.
    struct SwizzleConstants
    {
        rhi::DeviceAddress output;
        std::array<rhi::SampledImageDescriptor, viewCount> views;
    };
    SwizzleConstants constants{ .output = m_device->get(*output).deviceAddress(), .views = {} };
    std::vector<rhi::ImageViewHandle> views;
    for (std::size_t i = 0; i < viewCount; ++i)
    {
        auto view = m_device->createImageView(*image, { .name = "SwizzleTest", .range = {}, .usage = rhi::ImageUsage::Sampled, .swizzle = swizzles[i] });
        if (!view)
            return std::unexpected{ std::format("Failed to create the swizzled view {}: {}", i, describe(view.error())) };
        constants.views[i] = *m_device->get(*view).sampledDescriptor();
        views.push_back(*view);
    }

    auto shader = loadSPIRV(AEGIS_TEST_SWIZZLE_SHADER_PATH);
    if (!shader)
        return std::unexpected{ shader.error() };
    auto pipeline = m_device->createPipeline(rhi::Pipeline::ComputeDesc{
        .name = "SwizzleTestPipeline",
        .shader = {
            .name = "SwizzleTestShader",
            .stage = rhi::ShaderStage::Compute,
            .code = *shader,
            .entryPoint = "swizzleMain",
        },
    });
    if (!pipeline)
        return std::unexpected{ "Failed to create the swizzle test's pipeline" };

    if (!m_device->upload(*image, std::as_bytes(std::span{ texels })))
        return std::unexpected{ "UploadManager could not stage the swizzle test's image" };
    if (auto result = flushAndWait(); !result)
        return result;

    auto ran = submitAndWait("SwizzleTest", [&](const auto& cmd) {
        cmd.transitionImageLayout(*image, rhi::ResourceState::copyDst, rhi::ResourceState::shaderRead(rhi::ShaderStage::Compute));
        cmd.bindPipeline(*pipeline);
        cmd.pushConstants(constants);
        cmd.dispatch(1);
        cmd.memoryBarrier(rhi::ResourceState::storageWrite(rhi::ShaderStage::Compute), rhi::ResourceState::copySrc);
        cmd.copyBuffer(m_device->get(*output), m_device->get(*readback), byteSize);
    });
    if (!ran)
        return ran;

    std::array<Texel, viewCount * texels.size()> read{};
    m_device->get(*readback).read(reinterpret_cast<std::byte*>(read.data()), byteSize);
    for (const auto view : views)
        m_device->free(view);
    m_device->free(*image);
    m_device->free(*output);
    m_device->free(*readback);

    for (std::size_t i = 0; i < texels.size(); ++i)
    {
        const auto value = [&](std::size_t component) { return texels[i][component] == 255 ? 1.0f : 0.0f; };
        const float red = value(0);
        const float green = value(1);
        const float blue = value(2);
        const float alpha = value(3);
        const std::array<Texel, viewCount> wanted{ { { alpha, alpha, alpha, 1.0f }, { blue, 0.0f, red, green }, { red, green, blue, alpha } } };
        for (std::size_t view = 0; view < viewCount; ++view)
        {
            if (const auto& got = read[view * texels.size() + i]; got != wanted[view])
                return std::unexpected{ std::format("Swizzled view {} reads texel {} as {}, want {}", view, i, got, wanted[view]) };
        }
    }

    std::println("Swizzled views verified: alpha as grey, moved components and the identity");
    return {};
}

// A graphics pipeline created on a job (Device::startPipeline, docs/adr/0020-pipelines-compile-on-jobs.md): it is
// taken once its job is done and draws the test triangle, whose centre pixel is then not the clear color; a second
// take fails; one dropped untaken waits for its job. Synchronization validation watches the job's shader module and
// pipeline creation next to the main thread's calls.
auto Harness::verifyPendingPipeline() -> std::expected<void, std::string>
{
    constexpr rhi::Extent2D extent{ 64, 64 };
    constexpr auto format = rhi::Format::RGBA8_UNORM;

    auto shader = loadSPIRV(AEGIS_TEST_SHADER_PATH);
    if (!shader)
        return std::unexpected{ shader.error() };
    auto shaders = std::array{
        rhi::Pipeline::Shader{ .name = "PendingTriangleVertex", .stage = rhi::ShaderStage::Vertex, .code = *shader, .entryPoint = "vertexMain" },
        rhi::Pipeline::Shader{ .name = "PendingTriangleFragment", .stage = rhi::ShaderStage::Fragment, .code = *shader, .entryPoint = "fragmentMain" },
    };
    const auto colorAttachments = std::array{ rhi::Pipeline::ColorAttachment{ format } };
    const rhi::Pipeline::GraphicsDesc desc{
        .name = "PendingTrianglePipeline",
        .shaders = shaders,
        .colorAttachments = colorAttachments,
        .cullMode = rhi::CullMode::None,
    };

    core::JobSystem jobs{ { .threads = 1 } };
    {
        // Dropped untaken: its destructor waits for the job.
        [[maybe_unused]] const auto dropped = m_device->startPipeline(&jobs, desc);
    }
    auto pending = m_device->startPipeline(&jobs, desc);
    // The shader code may go once startPipeline returns: the creation copied it.
    shader->assign(shader->size(), 0u);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{ 30 };
    while (!pending.done())
    {
        if (std::chrono::steady_clock::now() > deadline)
            return std::unexpected{ "A pipeline started on a job was not done after 30 s" };
        std::this_thread::yield();
    }
    auto pipeline = pending.take();
    if (!pipeline)
        return std::unexpected{ std::format("Taking a pipeline created on a job: {}", rhi::describe(pipeline.error())) };
    if (pending.take())
        return std::unexpected{ "A pending pipeline was taken twice" };

    auto target = rhi::createTexture(*m_device, {
                                                    .name = "PendingPipelineTarget",
                                                    .extent = rhi::Extent3D{ extent },
                                                    .format = format,
                                                    .usage = rhi::ImageUsage::ColorAttachment | rhi::ImageUsage::TransferSrc,
                                                });
    const auto byteSize = std::size_t{ extent.x } * extent.y * 4;
    auto readback = m_device->createBuffer({
        .name = "PendingPipelineReadback",
        .size = byteSize,
        .usage = rhi::BufferUsage::TransferDst,
        .memory = rhi::MemoryUsage::CpuRead,
    });
    if (!target || !readback)
        return std::unexpected{ "Failed to create the pending pipeline's target or readback buffer" };

    auto ran = submitAndWait("PendingPipeline", [&](const auto& cmd) {
        cmd.transitionImageLayout(target->view, rhi::ResourceState::unknown, rhi::ResourceState::colorAttachment);
        std::array attachments{ rhi::Attachment::color(target->view, rhi::ClearColor{}) };
        cmd.beginRendering({ .name = "PendingPipeline", .colorAttachments = attachments });
        cmd.setViewport(extent);
        cmd.setScissor(extent);
        cmd.bindPipeline(*pipeline);
        cmd.draw(3);
        cmd.endRendering();
        cmd.transitionImageLayout(target->view, rhi::ResourceState::colorAttachment, rhi::ResourceState::copySrc);
        const std::array regions{ rhi::BufferImageCopy{ .extent = rhi::Extent3D{ extent } } };
        cmd.copyImageToBuffer(target->image, m_device->get(*readback), regions);
    });
    std::vector<std::uint8_t> pixels(byteSize);
    if (ran)
        m_device->get(*readback).read(reinterpret_cast<std::byte*>(pixels.data()), byteSize);
    m_device->free(*readback);
    rhi::freeTexture(*m_device, *target);
    if (!ran)
        return ran;

    // The triangle covers the centre; the clear is black.
    const auto centre = (std::size_t{ extent.y / 2 } * extent.x + extent.x / 2) * 4;
    const int sum = pixels[centre] + pixels[centre + 1] + pixels[centre + 2];
    if (sum < 128 || pixels[centre + 3] != 255)
    {
        return std::unexpected{ std::format("The pipeline created on a job drew ({}, {}, {}, {}) at the centre, not the triangle",
            pixels[centre], pixels[centre + 1], pixels[centre + 2], pixels[centre + 3]) };
    }

    std::println("Pending pipeline verified: created on a job, taken once and drawn (centre {}, {}, {})", pixels[centre],
        pixels[centre + 1], pixels[centre + 2]);
    return {};
}

// A validation message reaches a sink added next to stderr, the way the editor console listens.
auto Harness::verifyValidationLog() -> std::expected<void, std::string>
{
    constexpr std::string_view marker = "aegis-test validation sink check";

    std::vector<std::pair<log::Level, std::string>> received;
    const auto sink = log::addSink([&](const log::Message& message) {
        if (message.text.contains(marker))
            received.emplace_back(message.level, std::string{ message.text });
    });
    const bool submitted = m_context->submitDebugMessage(marker);
    log::removeSink(sink);

    if (!submitted)
    {
        std::println("Validation log check skipped: validation is off");
        return {};
    }
    if (received.size() != 1)
        return std::unexpected{ std::format("A validation message reached a log sink {} times, not once", received.size()) };
    if (received[0].first != log::Level::Warn)
        return std::unexpected{ std::format("A validation warning reached a log sink as {}", log::levelName(received[0].first)) };
    if (!received[0].second.starts_with("Vulkan Validation: "))
        return std::unexpected{ std::format("A validation message doesn't name its message type: '{}'", received[0].second) };

    std::println("Validation log verified: a validation warning reached a log sink next to stderr, with its message type");
    return {};
}
}
