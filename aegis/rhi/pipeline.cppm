export module aegis.rhi:pipeline;
import std;
import :common;
import :fwd;
import vulkan;
import aegis.rhi.types;

export namespace aegis::rhi
{
class Pipeline
{
    friend class Device;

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

    [[nodiscard]] static auto createShaderModule(
        const vk::raii::Device& device,
        std::string_view name,
        std::span<const std::uint32_t> code)
        -> std::expected<vk::raii::ShaderModule, Error>;

    Pipeline(vk::raii::Pipeline pipeline, vk::PipelineBindPoint bindPoint);

    vk::raii::Pipeline m_pipeline;
    vk::PipelineBindPoint m_bindPoint;
};
}
