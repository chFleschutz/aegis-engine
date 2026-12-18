// aegis.engine:device_files: what the engine keeps of the device in files: the pipeline cache across runs, and a
// screenshot's pixels read back and written as PNG.
// An implementation partition: the engine's own, kept out of what games import, as it names the device.
module aegis.engine:device_files;

import std;
import aegis.game;
import aegis.rhi;

namespace aegis
{
/// @brief The device's pipeline cache file in 'folder', named after the device that was picked.
[[nodiscard]] auto pipelineCachePath(const rhi::Device& device, const std::filesystem::path& folder) -> std::filesystem::path;

/// @brief Gives the device the pipeline cache an earlier run stored in 'folder'. A missing file is a first run; an
///        unreadable one warns. Either way the cache stays empty.
auto loadPipelineCache(rhi::Device& device, const std::filesystem::path& folder) -> void;

/// @brief Stores the device's pipeline cache in 'folder' for the next run. Written to a temporary file of this run's
///        own first, so a run that reads it meanwhile, runs that end together (parallel tests share paths::cache()) or a
///        write cut short never leave a half or mixed file under the real name. A failure warns and carries on.
auto savePipelineCache(const rhi::Device& device, const std::filesystem::path& folder) -> void;

/// @brief Reads 'image' back as RGBA8: the offscreen target, or with 'view' a view's "Final" (RGBA16F, rounded).
///        The device is idle.
/// @return EngineErrorCode::DeviceFailed, naming the step and the device's cause, if a step of the copy fails.
[[nodiscard]] auto readBackRgba8(rhi::Device& device, const rhi::Texture& image, rhi::Extent2D extent, bool view)
    -> std::expected<std::vector<std::byte>, EngineError>;

/// @brief Writes 'pixels', RGBA8 rows of 'extent', to 'path' as PNG. Logs nothing.
/// @return EngineErrorCode::ScreenshotFailed, naming the path, if the file can't be written.
[[nodiscard]] auto writePng(const std::filesystem::path& path, rhi::Extent2D extent, std::span<const std::byte> pixels)
    -> std::expected<void, EngineError>;
}
