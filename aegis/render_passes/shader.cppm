export module aegis.render_passes:shader;
import std;
import aegis.core;
import aegis.render_graph;
import aegis.rhi;

export namespace aegis::render_passes
{
/// @brief Where the build writes compiled shaders (shaders/**/*.slang -> <dir>/**/*.slang.spv).
[[nodiscard]] auto shaderDirectory() -> std::filesystem::path;

/// @brief Loads a compiled shader, e.g. "ibl/brdf_lut.slang.spv", relative to shaderDirectory().
[[nodiscard]] auto loadShader(std::string_view relativePath) -> std::expected<std::vector<std::uint32_t>, render_graph::Error>;

/// @brief A compute pipeline from a compiled shader (see loadShader).
[[nodiscard]] auto createComputePipeline(rhi::Device& device, std::string_view name, std::string_view shaderPath,
    std::string_view entryPoint = "main") -> std::expected<rhi::Pipeline, render_graph::Error>;

/// @brief One stage of a pipeline: an entry point in a compiled shader (see loadShader).
struct ShaderEntry
{
    rhi::ShaderStage stage;
    std::string_view shaderPath;
    std::string_view entryPoint;
};

/// @brief A graphics pipeline from the given stages. 'desc.shaders' is filled in here.
[[nodiscard]] auto createGraphicsPipeline(rhi::Device& device, rhi::Pipeline::GraphicsDesc desc,
    std::span<const ShaderEntry> stages) -> std::expected<rhi::Pipeline, render_graph::Error>;

/// @brief Starts creating the graphics pipeline of the given stages on a job of 'jobs' (null: at once), as
///        createGraphicsPipeline does (rhi::Device::startPipeline): the stages' code loads here.
/// @return A stage's load error; the creation's comes from rhi::PendingPipeline::take.
[[nodiscard]] auto startGraphicsPipeline(rhi::Device& device, core::JobSystem* jobs, rhi::Pipeline::GraphicsDesc desc,
    std::span<const ShaderEntry> stages) -> std::expected<rhi::PendingPipeline, render_graph::Error>;

/// @brief The usual case: a vertex and a fragment stage, "vertexMain" and "fragmentMain".
[[nodiscard]] auto createGraphicsPipeline(rhi::Device& device, std::string_view shaderPath,
    rhi::Pipeline::GraphicsDesc desc) -> std::expected<rhi::Pipeline, render_graph::Error>;

/// @brief Workgroups to cover 'size' threads with groups of 'groupSize'.
[[nodiscard]] constexpr auto groupCount(std::uint32_t size, std::uint32_t groupSize) noexcept -> std::uint32_t
{
    return (size + groupSize - 1) / groupSize;
}
}

namespace aegis::render_passes
{
// The states of an image or buffer between compute dispatches, for a pass's hand-written transitions and barriers:
// written as storage, then read (sampled or loaded) by the next dispatch.
inline constexpr auto computeStorage = rhi::ResourceState::storageWrite(rhi::ShaderStage::Compute);
inline constexpr auto computeRead = rhi::ResourceState::shaderRead(rhi::ShaderStage::Compute);
}
