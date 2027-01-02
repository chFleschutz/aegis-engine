module;
#include <cassert>

#define STB_IMAGE_WRITE_IMPLEMENTATION
#include <stb/stb_image_write.h>

module aegis.engine;

import std;
import aegis.math;
import aegis.rhi;
import :device_files;

namespace aegis
{
auto pipelineCachePath(const rhi::Device& device, const std::filesystem::path& folder) -> std::filesystem::path
{
    return folder / device.pipelineCacheName();
}

auto loadPipelineCache(rhi::Device& device, const std::filesystem::path& folder) -> void
{
    const auto path = pipelineCachePath(device, folder);
    std::error_code error;
    if (!std::filesystem::exists(path, error) && !error)
        return;

    const auto data = error ? std::unexpected{ std::string{} } : core::readFile(path);
    if (!data)
    {
        log::warn("Could not read the pipeline cache {}; pipelines compile without it", path.string());
        return;
    }
    device.loadPipelineCache(*data);
}

auto savePipelineCache(const rhi::Device& device, const std::filesystem::path& folder) -> void
{
    const auto data = device.pipelineCacheData();
    if (!data)
    {
        log::warn("Could not read the pipeline cache from the device: {}", rhi::describe(data.error()));
        return;
    }

    // Parallel tests share the cache: each write goes through a temporary file of its own (core::writeFileAtomically)
    const auto path = pipelineCachePath(device, folder);
    std::error_code error;
    std::filesystem::create_directories(path.parent_path(), error);
    if (const auto written = core::writeFileAtomically(path, std::span<const std::byte>{ *data }); !written)
        log::warn("Could not write the pipeline cache: {}", written.error());
}

auto readBackRgba8(rhi::Device& device, const rhi::Texture& image, rhi::Extent2D extent, rhi::Format format, rhi::ResourceState state)
    -> std::expected<std::vector<std::byte>, EngineError>
{
    assert((format == rhi::Format::RGBA8_UNORM || format == rhi::Format::RGBA16_SFLOAT) && "The readback reads RGBA8 or RGBA16F");
    const auto failed = [](std::string_view step, const rhi::Error& cause) {
        return std::unexpected{ makeError(EngineErrorCode::DeviceFailed, std::format("Failed to {}: {}", step, rhi::describe(cause))) };
    };

    const bool half = format == rhi::Format::RGBA16_SFLOAT;
    const std::size_t texelSize{ half ? 4 * sizeof(std::uint16_t) : 4 };
    const auto byteSize = std::size_t{ extent.x } * extent.y * texelSize;

    auto pool = device.createCommandPool({ .name = "ScreenshotReadback", .queueFamily = device.graphicsQueue().family() });
    if (!pool)
        return failed("create the readback's command pool", pool.error());
    auto cmd = device.createCommandBuffer({ .name = "ScreenshotReadback", .pool = *pool });
    if (!cmd)
        return failed("create the readback's command buffer", cmd.error());
    // Created last, so that only the recording, the submit and the wait have it to free when they fail
    auto readback = device.createBuffer({
        .name = "ScreenshotReadback",
        .size = byteSize,
        .usage = rhi::BufferUsage::TransferDst,
        .memory = rhi::MemoryUsage::CpuRead,
    });
    if (!readback)
        return failed("create the readback buffer", readback.error());

    // The image goes back to the state it was in, so the next frame's barriers still hold.
    const std::array regions{ rhi::BufferImageCopy{ .extent = rhi::Extent3D{ extent } } };
    if (auto begun = cmd->begin(true); !begun)
    {
        device.free(*readback);
        return failed("begin the readback's command buffer", begun.error());
    }
    cmd->transitionImageLayout(image.view, state, rhi::ResourceState::copySrc);
    cmd->copyImageToBuffer(image.image, device.get(*readback), regions);
    cmd->transitionImageLayout(image.view, rhi::ResourceState::copySrc, state);
    if (auto ended = cmd->end(); !ended)
    {
        device.free(*readback);
        return failed("end the readback's command buffer", ended.error());
    }
    auto submitted = device.graphicsQueue().submit(*cmd);
    if (!submitted)
    {
        device.free(*readback);
        return failed("submit the readback", submitted.error());
    }
    if (!device.graphicsQueue().wait(*submitted))
    {
        device.free(*readback);
        return std::unexpected{ makeError(EngineErrorCode::DeviceFailed, "Failed to wait for the readback") };
    }

    std::vector<std::byte> pixels(byteSize);
    device.get(*readback).read(pixels.data(), byteSize);
    device.free(*readback);
    if (half)
    {
        // RGBA16F to RGBA8, rounded to the nearest.
        std::vector<std::uint16_t> halves(byteSize / sizeof(std::uint16_t));
        std::memcpy(halves.data(), pixels.data(), byteSize);
        pixels.resize(halves.size());
        std::ranges::transform(halves, pixels.begin(), [](std::uint16_t half) {
            return static_cast<std::byte>(std::lround(std::clamp(math::halfToFloat(half), 0.0f, 1.0f) * 255.0f));
        });
    }
    return pixels;
}

auto writePng(const std::filesystem::path& path, rhi::Extent2D extent, std::span<const std::byte> pixels) -> std::expected<void, EngineError>
{
    constexpr int channels{ 4 };
    if (!stbi_write_png(path.string().c_str(), static_cast<int>(extent.x), static_cast<int>(extent.y), channels, pixels.data(),
            static_cast<int>(extent.x) * channels))
        return std::unexpected{ makeError(EngineErrorCode::ScreenshotFailed, std::format("Failed to write the PNG '{}'", path.string())) };
    return {};
}
}
