export module aegis.rhi:pipeline;
import std;
import :common;
import :fwd;
import vulkan;
import aegis.core;
import aegis.rhi.types;

export namespace aegis::rhi
{
class Pipeline
{
    friend class Device;
    friend class PendingPipeline;

public:
    struct Shader
    {
        std::string_view name;
        ShaderStage stage;
        std::span<const std::uint32_t> code;
        std::string_view entryPoint{ "main" };
    };

    struct ColorAttachment
    {
        Format format;
        BlendMode blend{ BlendMode::None };
        /// @brief Whether the pipeline writes the attachment's alpha. Without it the texture keeps its own, whatever
        ///        'blend' does with the alpha the fragment shader outputs.
        bool writeAlpha{ true };
    };

    struct DepthState
    {
        bool test{ true };
        bool write{ true };
        CompareOp compareOp{ CompareOp::Less };
    };

    // Neither Desc names a layout: every pipeline uses the Device's shared one (the bindless set
    // plus CommandBuffer::maxPushConstantSize bytes of push constants, visible to all stages).

    struct ComputeDesc
    {
        std::string_view name;
        Shader shader;
    };

    struct GraphicsDesc
    {
        std::string_view name;
        std::span<Shader> shaders;
        std::span<const ColorAttachment> colorAttachments;
        Format depthAttachment{ Format::Unknown };
        /// @brief Set to the depth format as well when that format has a stencil aspect to use.
        Format stencilAttachment{ Format::Unknown };
        DepthState depth{};
        CullMode cullMode{ CullMode::Back };
        FrontFace frontFace{ FrontFace::CounterClockwise };
    };

    [[nodiscard]] auto operator*() const noexcept -> vk::Pipeline { return *m_pipeline; }
    [[nodiscard]] auto handle() const noexcept -> vk::Pipeline { return *m_pipeline; }
    [[nodiscard]] auto bindPoint() const noexcept -> vk::PipelineBindPoint { return m_bindPoint; }

private:
    [[nodiscard]] static auto create(
        const Device& device,
        const vk::raii::PipelineCache& cache,
        const ComputeDesc& desc)
        -> std::expected<Pipeline, Error>;

    [[nodiscard]] static auto create(
        const Device& device,
        const vk::raii::PipelineCache& cache,
        const GraphicsDesc& desc)
        -> std::expected<Pipeline, Error>;

    [[nodiscard]] static auto createComputePipeline(
        const vk::raii::Device& device,
        const vk::raii::PipelineCache& cache,
        vk::PipelineLayout layout,
        const Shader& shader)
        -> std::expected<vk::raii::Pipeline, Error>;

    [[nodiscard]] static auto createGraphicsPipeline(
        const vk::raii::Device& device,
        const vk::raii::PipelineCache& cache,
        vk::PipelineLayout pipelineLayout,
        const GraphicsDesc& desc)
        -> std::expected<vk::raii::Pipeline, Error>;

    /// @brief What creating a graphics pipeline for 'desc' reads (its stages' code too), which a job may run
    ///        (PendingPipeline); defined in pipeline.cpp.
    struct GraphicsCreation;

    [[nodiscard]] static auto createShaderModule(
        const vk::raii::Device& device,
        std::string_view name,
        std::span<const std::uint32_t> code)
        -> std::expected<vk::raii::ShaderModule, Error>;

    Pipeline(vk::raii::Pipeline pipeline, vk::PipelineBindPoint bindPoint);

    vk::raii::Pipeline m_pipeline;
    vk::PipelineBindPoint m_bindPoint;
};

/// @brief A graphics pipeline that a job creates (Device::startPipeline): the job creates its shader modules and the
///        pipeline, and the main thread names it when it takes it
///        (docs/adr/0020-pipelines-compile-on-jobs.md). Main thread only, as the device; it must go before the device
///        (asserted).
class PendingPipeline
{
public:
    /// @brief Waits for the job if it is still running: it reads what this holds.
    ~PendingPipeline();

    PendingPipeline(const PendingPipeline&) = delete;
    auto operator=(const PendingPipeline&) -> PendingPipeline& = delete;
    PendingPipeline(PendingPipeline&& other) noexcept;
    /// @brief Waits for this one's job first, as the destructor does.
    auto operator=(PendingPipeline&& other) noexcept -> PendingPipeline&;

    /// @brief Whether the job finished, without waiting.
    [[nodiscard]] auto done() const -> bool;
    /// @brief Returns once the job finished; a job no worker started runs on the calling thread
    ///        (core::JobSystem::wait).
    auto wait() const -> void;
    /// @brief The pipeline, once the job finished (it waits for it otherwise), named as its desc was. Once: a second
    ///        take fails.
    /// @return The creation's error if the driver failed it (a shader module or the pipeline).
    [[nodiscard]] auto take() -> std::expected<Pipeline, Error>;

private:
    friend class Device; // Device::startPipeline makes it

    // Copies what the creation reads from 'desc' and starts the job.
    [[nodiscard]] static auto start(const Device& device, core::JobSystem* jobs, const vk::raii::PipelineCache& cache,
        const Pipeline::GraphicsDesc& desc) -> PendingPipeline;

    PendingPipeline(const Device& device, core::JobSystem* jobs, std::unique_ptr<Pipeline::GraphicsCreation> creation);

    // Waits for the job, then lets what it reads go.
    auto release() -> void;

    const Device* m_device;
    core::JobSystem* m_jobs;                                // Null: the job ran when it was submitted
    std::unique_ptr<Pipeline::GraphicsCreation> m_creation; // Null once taken, released or moved from; the job's
    core::JobHandle m_job;
};
}
