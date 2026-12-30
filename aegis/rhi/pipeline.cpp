module aegis.rhi;
import std;
import :pipeline;
import :debug;
import :vulkan_conversions;
import aegis.core;
import vulkan;

namespace aegis::rhi
{
auto Pipeline::create(const Device& device, const vk::raii::PipelineCache& cache, const ComputeDesc& desc)
    -> std::expected<Pipeline, Error>
{
    auto pipeline = createComputePipeline(device.device(), cache, device.pipelineLayout(), desc.shader);
    if (!pipeline)
        return std::unexpected{ pipeline.error() };

    debug::setName(*device, **pipeline, desc.name);

    return Pipeline{ std::move(*pipeline), vk::PipelineBindPoint::eCompute };
}

auto Pipeline::create(const Device& device, const vk::raii::PipelineCache& cache, const GraphicsDesc& desc)
    -> std::expected<Pipeline, Error>
{
    auto pipeline = createGraphicsPipeline(device.device(), cache, device.pipelineLayout(), desc);
    if (!pipeline)
        return std::unexpected{ pipeline.error() };

    debug::setName(*device, **pipeline, desc.name);

    return Pipeline{ std::move(*pipeline), vk::PipelineBindPoint::eGraphics };
}

auto Pipeline::createComputePipeline(
    const vk::raii::Device& device,
    const vk::raii::PipelineCache& cache,
    vk::PipelineLayout layout,
    const Shader& shader)
    -> std::expected<vk::raii::Pipeline, Error>
{
    auto shaderModule = createShaderModule(device, shader.name, shader.code);
    if (!shaderModule)
        return std::unexpected{ shaderModule.error() };

    const std::string entryPoint{ shader.entryPoint }; // Vulkan reads a null-terminated string
    vk::ComputePipelineCreateInfo createInfo{
        .stage = {
            .stage = vk::ShaderStageFlagBits::eCompute,
            .module = *shaderModule,
            .pName = entryPoint.c_str(),
        },
        .layout = layout,
        .basePipelineHandle = nullptr,
        .basePipelineIndex = -1,
    };

    auto pipeline = device.createComputePipeline(cache, createInfo);
    if (!pipeline.has_value())
        return makeError(toRHI(pipeline.error()));

    return std::move(*pipeline);
}

// What a graphics pipeline's creation reads: its stages' code and every state its create info points to. Built on
// the main thread; create() may run on a job (PendingPipeline). It never moves once built: createInfo points into it.
struct Pipeline::GraphicsCreation
{
    GraphicsCreation() = default;
    GraphicsCreation(const GraphicsCreation&) = delete;
    GraphicsCreation(GraphicsCreation&&) = delete;
    auto operator=(const GraphicsCreation&) -> GraphicsCreation& = delete;
    auto operator=(GraphicsCreation&&) -> GraphicsCreation& = delete;
    ~GraphicsCreation() = default;

    [[nodiscard]] static auto build(
        const vk::raii::Device& device,
        const vk::raii::PipelineCache& cache,
        vk::PipelineLayout pipelineLayout,
        const GraphicsDesc& desc)
        -> std::unique_ptr<GraphicsCreation>;

    // The shader modules (vkCreateShaderModule, which validation checks the code in), then the pipeline
    // (vkCreateGraphicsPipelines), into 'result'. The device's create calls are free-threaded and the pipeline cache is
    // internally synchronized (it is created without VK_PIPELINE_CACHE_CREATE_EXTERNALLY_SYNCHRONIZED_BIT), and the
    // modules are this creation's alone, so any thread may run it.
    auto create() -> void;

    struct Stage
    {
        std::string name;
        ShaderStage stage;
        std::vector<std::uint32_t> code; // A copy: the desc's may go once the creation starts
        std::string entryPoint;          // Null-terminated for Vulkan
    };

    const vk::raii::Device* device{ nullptr };
    const vk::raii::PipelineCache* cache{ nullptr };
    std::string name; // The desc's, which PendingPipeline::take names the pipeline with
    std::vector<Stage> stages;
    std::vector<vk::raii::ShaderModule> shaderModules;           // create()'s
    std::vector<vk::PipelineShaderStageCreateInfo> shaderStages; // create()'s
    vk::PipelineVertexInputStateCreateInfo vertexInputState{};   // None: shaders pull their geometry through buffer addresses
    vk::PipelineInputAssemblyStateCreateInfo inputAssemblyState{};
    vk::PipelineViewportStateCreateInfo viewportState{};
    vk::PipelineRasterizationStateCreateInfo rasterizationState{};
    vk::PipelineMultisampleStateCreateInfo multisampleState{};
    vk::PipelineDepthStencilStateCreateInfo depthStencilState{};
    std::vector<vk::PipelineColorBlendAttachmentState> colorBlendAttachments;
    vk::PipelineColorBlendStateCreateInfo colorBlendState{};
    std::array<vk::DynamicState, 2> dynamicStates{ vk::DynamicState::eViewport, vk::DynamicState::eScissor };
    vk::PipelineDynamicStateCreateInfo dynamicState{};
    std::vector<vk::Format> formats;
    vk::PipelineRenderingCreateInfo rendering{};
    vk::GraphicsPipelineCreateInfo createInfo{};
    std::optional<std::expected<vk::raii::Pipeline, Error>> result; // Set by create()
};

auto Pipeline::GraphicsCreation::build(
    const vk::raii::Device& device,
    const vk::raii::PipelineCache& cache,
    vk::PipelineLayout pipelineLayout,
    const GraphicsDesc& desc)
    -> std::unique_ptr<GraphicsCreation>
{
    auto creation = std::make_unique<GraphicsCreation>();
    auto& c = *creation;
    c.device = &device;
    c.cache = &cache;
    c.name = desc.name;

    c.stages.reserve(desc.shaders.size());
    for (const auto& [name, stage, code, entryPoint] : desc.shaders)
    {
        c.stages.push_back({
            .name = std::string{ name },
            .stage = stage,
            .code = std::vector<std::uint32_t>{ code.begin(), code.end() },
            .entryPoint = std::string{ entryPoint },
        });
    }

    c.inputAssemblyState = vk::PipelineInputAssemblyStateCreateInfo{
        .topology = vk::PrimitiveTopology::eTriangleList,
        .primitiveRestartEnable = vk::False,
    };

    c.viewportState = vk::PipelineViewportStateCreateInfo{
        .viewportCount = 1,
        .scissorCount = 1,
    };

    c.rasterizationState = vk::PipelineRasterizationStateCreateInfo{
        .depthClampEnable = vk::False,
        .rasterizerDiscardEnable = vk::False,
        .polygonMode = vk::PolygonMode::eFill,
        .cullMode = toVulkan(desc.cullMode),
        .frontFace = toVulkan(desc.frontFace),
        .depthBiasEnable = vk::False,
        .depthBiasConstantFactor = 0.0f,
        .depthBiasClamp = 0.0f,
        .depthBiasSlopeFactor = 0.0f,
        .lineWidth = 1.0f,
    };

    c.multisampleState = vk::PipelineMultisampleStateCreateInfo{
        .rasterizationSamples = vk::SampleCountFlagBits::e1,
        .sampleShadingEnable = vk::False,
        .minSampleShading = 1.0f,
        .pSampleMask = nullptr,
        .alphaToCoverageEnable = vk::False,
        .alphaToOneEnable = vk::False,
    };

    c.depthStencilState = vk::PipelineDepthStencilStateCreateInfo{
        .depthTestEnable = desc.depth.test,
        .depthWriteEnable = desc.depth.write,
        .depthCompareOp = toVulkan(desc.depth.compareOp),
        .depthBoundsTestEnable = vk::False,
        .stencilTestEnable = vk::False,
        .front = {},
        .back = {},
        .minDepthBounds = 0.0f,
        .maxDepthBounds = 1.0f,
    };

    c.colorBlendAttachments = desc.colorAttachments |
                              std::views::transform([](const auto& a) {
                                  auto state = toVulkan(a.blend);
                                  if (!a.writeAlpha)
                                      state.colorWriteMask &= ~vk::ColorComponentFlags{ vk::ColorComponentFlagBits::eA };
                                  return state;
                              }) |
                              std::ranges::to<std::vector>();

    c.colorBlendState = vk::PipelineColorBlendStateCreateInfo{
        .logicOpEnable = vk::False,
        .logicOp = vk::LogicOp::eCopy,
        .attachmentCount = static_cast<std::uint32_t>(c.colorBlendAttachments.size()),
        .pAttachments = c.colorBlendAttachments.data(),
        .blendConstants = std::array{ 0.0f, 0.0f, 0.0f, 0.0f },
    };

    c.dynamicState.setDynamicStates(c.dynamicStates);

    c.formats = desc.colorAttachments |
                std::views::transform([](const auto& a) { return toVulkan(a.format); }) |
                std::ranges::to<std::vector<vk::Format>>();

    c.rendering = vk::PipelineRenderingCreateInfo{
        .viewMask = 0,
        .colorAttachmentCount = static_cast<std::uint32_t>(c.formats.size()),
        .pColorAttachmentFormats = c.formats.data(),
        .depthAttachmentFormat = toVulkan(desc.depthAttachment),
        .stencilAttachmentFormat = toVulkan(desc.stencilAttachment),
    };

    c.createInfo = vk::GraphicsPipelineCreateInfo{
        .pNext = &c.rendering,
        .stageCount = 0, // create() points it at its shader stages
        .pStages = nullptr,
        .pVertexInputState = &c.vertexInputState,
        .pInputAssemblyState = &c.inputAssemblyState,
        .pTessellationState = nullptr,
        .pViewportState = &c.viewportState,
        .pRasterizationState = &c.rasterizationState,
        .pMultisampleState = &c.multisampleState,
        .pDepthStencilState = &c.depthStencilState,
        .pColorBlendState = &c.colorBlendState,
        .pDynamicState = &c.dynamicState,
        .layout = pipelineLayout,
        .renderPass = nullptr,
        .subpass = 0,
        .basePipelineHandle = nullptr,
        .basePipelineIndex = -1,
    };
    return creation;
}

auto Pipeline::GraphicsCreation::create() -> void
{
    shaderModules.reserve(stages.size());
    shaderStages.reserve(stages.size());
    for (const auto& stage : stages)
    {
        auto shaderModule = createShaderModule(*device, stage.name, stage.code);
        if (!shaderModule)
        {
            result = std::unexpected{ shaderModule.error() };
            return;
        }
        const auto& module = shaderModules.emplace_back(std::move(*shaderModule));
        shaderStages.push_back(vk::PipelineShaderStageCreateInfo{
            .stage = toVulkan(stage.stage),
            .module = *module,
            .pName = stage.entryPoint.c_str(),
        });
    }
    createInfo.stageCount = static_cast<std::uint32_t>(shaderStages.size());
    createInfo.pStages = shaderStages.data();

    auto pipeline = device->createGraphicsPipeline(*cache, createInfo);
    if (!pipeline.has_value())
    {
        result = makeError(toRHI(pipeline.error()));
        return;
    }
    result = std::move(*pipeline);
}

auto Pipeline::createGraphicsPipeline(
    const vk::raii::Device& device,
    const vk::raii::PipelineCache& cache,
    vk::PipelineLayout pipelineLayout,
    const GraphicsDesc& desc)
    -> std::expected<vk::raii::Pipeline, Error>
{
    const auto creation = GraphicsCreation::build(device, cache, pipelineLayout, desc);
    creation->create();
    return std::move(*creation->result);
}

auto Pipeline::createShaderModule(
    const vk::raii::Device& device,
    std::string_view name,
    std::span<const std::uint32_t> code)
    -> std::expected<vk::raii::ShaderModule, Error>
{
    vk::ShaderModuleCreateInfo shaderModuleCreateInfo{
        .codeSize = code.size() * sizeof(std::uint32_t),
        .pCode = code.data(),
    };

    auto shaderModule = device.createShaderModule(shaderModuleCreateInfo);
    if (!shaderModule.has_value())
        return makeError(toRHI(shaderModule.error()));

    debug::setName(device, **shaderModule, name);

    return std::move(*shaderModule);
}

Pipeline::Pipeline(vk::raii::Pipeline pipeline, vk::PipelineBindPoint bindPoint) :
    m_pipeline{ std::move(pipeline) },
    m_bindPoint{ bindPoint }
{
}

PendingPipeline::PendingPipeline(const Device& device, core::JobSystem* jobs,
    std::unique_ptr<Pipeline::GraphicsCreation> creation) :
    m_device{ &device },
    m_jobs{ jobs },
    m_creation{ std::move(creation) }
{
    ++m_device->m_pipelinesInCreation;
    m_job = core::submit(m_jobs, [creation = m_creation.get()] { creation->create(); });
}

auto PendingPipeline::start(const Device& device, core::JobSystem* jobs, const vk::raii::PipelineCache& cache,
    const Pipeline::GraphicsDesc& desc) -> PendingPipeline
{
    return PendingPipeline{ device, jobs, Pipeline::GraphicsCreation::build(device.device(), cache, device.pipelineLayout(), desc) };
}

PendingPipeline::~PendingPipeline()
{
    release();
}

PendingPipeline::PendingPipeline(PendingPipeline&& other) noexcept :
    m_device{ other.m_device },
    m_jobs{ other.m_jobs },
    m_creation{ std::move(other.m_creation) },
    m_job{ std::move(other.m_job) }
{
}

auto PendingPipeline::operator=(PendingPipeline&& other) noexcept -> PendingPipeline&
{
    if (this != &other)
    {
        release();
        m_device = other.m_device;
        m_jobs = other.m_jobs;
        m_creation = std::move(other.m_creation);
        m_job = std::move(other.m_job);
    }
    return *this;
}

auto PendingPipeline::done() const -> bool
{
    return !m_creation || m_job.done();
}

auto PendingPipeline::wait() const -> void
{
    if (m_creation)
        core::wait(m_jobs, m_job);
}

auto PendingPipeline::take() -> std::expected<Pipeline, Error>
{
    if (!m_creation)
        return makeError(ErrorCode::InvalidArgument);
    wait();
    auto created = std::move(*m_creation->result);
    const auto name = std::move(m_creation->name);
    release();
    if (!created)
        return std::unexpected{ created.error() };

    debug::setName(**m_device, **created, name);
    return Pipeline{ std::move(*created), vk::PipelineBindPoint::eGraphics };
}

auto PendingPipeline::release() -> void
{
    if (!m_creation)
        return;
    core::wait(m_jobs, m_job);
    m_creation.reset();
    --m_device->m_pipelinesInCreation;
}
}
