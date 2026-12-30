export module aegis.render_passes:pipeline_library;
import std;
import :ibl;
import :shader;
import aegis.assets;
import aegis.core;
import aegis.render_graph;
import aegis.rhi;

export namespace aegis::render_passes
{
/// @brief The passes' pipelines, samplers, the BRDF lookup table and the black cube, shared by every pass instance of every frame graph: one
///        pipeline per key, created the first time a pass asks for it and kept until the library goes. The engine owns
///        one that outlives its frame graphs (DefaultPassesDesc::pipelines), so a view's passes reuse another view's
///        pipelines and a rebuilt graph creates none. Passes keep a reference.
///
///        A compute pipeline's key is its shader path and entry point; a graphics pipeline's, its stages and the
///        rhi::Pipeline::GraphicsDesc fields that decide it (detail::graphicsPipelineKey): not its name, so the first
///        pass to ask names it. A sampler's key is its rhi::Sampler::Desc without the name (detail::samplerKey), and
///        the library frees its samplers when it goes. The library binds to the device of its first lookup; every later
///        one passes the same.
///
///        startGraphics creates a pipeline on a job instead (rhi::Device::startPipeline), which the frames' lookups of a
///        draw batch's pipeline use: a frame that asks for a new one draws without it until its creation is done
///        (docs/adr/0020-pipelines-compile-on-jobs.md). The library holds the creations in flight and waits for them
///        when it goes, so it must go before the job system and the device.
class PipelineLibrary
{
public:
    /// @param jobs Where startGraphics creates pipelines; null: at once, as graphics does.
    explicit PipelineLibrary(core::JobSystem* jobs = nullptr);
    PipelineLibrary(const PipelineLibrary&) = delete;
    PipelineLibrary(PipelineLibrary&&) = delete;
    ~PipelineLibrary();

    auto operator=(const PipelineLibrary&) -> PipelineLibrary& = delete;
    auto operator=(PipelineLibrary&&) -> PipelineLibrary& = delete;

    /// @brief The compute pipeline of 'shaderPath' (see loadShader) and 'entryPoint', created as 'name' if missing.
    /// @return Valid while the library lives.
    [[nodiscard]] auto compute(rhi::Device& device, std::string_view name, std::string_view shaderPath,
        std::string_view entryPoint = "main") -> std::expected<const rhi::Pipeline*, render_graph::Error>;

    /// @brief The graphics pipeline of 'stages' and 'desc' (whose shaders are filled in here), created if missing.
    /// @return Valid while the library lives.
    [[nodiscard]] auto graphics(rhi::Device& device, const rhi::Pipeline::GraphicsDesc& desc,
        std::span<const ShaderEntry> stages) -> std::expected<const rhi::Pipeline*, render_graph::Error>;

    /// @brief graphics, but a pipeline it lacks is created on a job: the first call starts its creation and returns
    ///        null, as does every call until a later one finds the creation done and returns the pipeline. With no job
    ///        system, or while waitForCreations(true) is set, it creates at once and waits as graphics does.
    /// @return Null while the pipeline is in creation, else valid while the library lives; a failed creation's error
    ///         once, after which the next call starts it again.
    [[nodiscard]] auto startGraphics(rhi::Device& device, const rhi::Pipeline::GraphicsDesc& desc,
        std::span<const ShaderEntry> stages) -> std::expected<const rhi::Pipeline*, render_graph::Error>;

    /// @brief While set, startGraphics waits for the creation it starts or finds in flight, so the frame that prepares
    ///        draws every batch: what Engine::waitForAssets asks of the next frame.
    auto setWaitForCreations(bool wait) noexcept -> void { m_waitForCreations = wait; }

    /// @brief Returns once every creation in flight is done; startGraphics takes them. Before the device's pipeline
    ///        cache is saved, so it holds them.
    auto waitForCreations() const -> void;

    /// @brief The usual case: a vertex and a fragment stage of 'shaderPath', "vertexMain" and "fragmentMain".
    [[nodiscard]] auto graphics(rhi::Device& device, std::string_view shaderPath, const rhi::Pipeline::GraphicsDesc& desc)
        -> std::expected<const rhi::Pipeline*, render_graph::Error>;

    /// @brief The sampler of 'desc', created if missing (named by the first pass to ask).
    /// @return Valid while the library lives.
    [[nodiscard]] auto sampler(rhi::Device& device, const rhi::Sampler::Desc& desc)
        -> std::expected<rhi::SamplerDescriptor, render_graph::Error>;

    /// @brief The BRDF lookup table (Ibl::brdfLut), computed on the first call, which also creates the Ibl that
    ///        computes it; later calls return the same texture and submit nothing.
    [[nodiscard]] auto brdfLut(rhi::Device& device) -> std::expected<std::shared_ptr<assets::Texture>, render_graph::Error>;
    /// @brief The BRDF lookup table if brdfLut computed it, else null. Computes nothing.
    [[nodiscard]] auto computedBrdfLut() const noexcept -> const std::shared_ptr<assets::Texture>& { return m_brdfLut; }

    /// @brief A 1x1 black cube map, created on the first call; later calls return the same texture. The lighting pass
    ///        samples it for the irradiance and prefiltered maps of a scene without an environment (detail::packLighting).
    [[nodiscard]] auto blackCube(rhi::Device& device) -> std::expected<std::shared_ptr<assets::Texture>, render_graph::Error>;

    /// @brief The compute and graphics pipelines it holds (not its Ibl's). Pipelines are never removed, so an unchanged
    ///        size means no lookup created one.
    [[nodiscard]] auto size() const noexcept -> std::size_t { return m_pipelines.size(); }

private:
    auto bind(rhi::Device& device) -> void;

    core::JobSystem* m_jobs;
    bool m_waitForCreations{ false };
    rhi::Device* m_device{ nullptr };
    std::unordered_map<std::string, rhi::Pipeline> m_pipelines; // By key; nodes keep their address
    // By key, startGraphics's, until it takes them; after m_pipelines, so they go first, waiting for their jobs
    std::unordered_map<std::string, rhi::PendingPipeline> m_creations;
    std::unordered_map<std::string, rhi::SamplerHandle> m_samplers; // By key; freed by the destructor
    std::optional<Ibl> m_ibl;
    std::shared_ptr<assets::Texture> m_brdfLut;
    std::shared_ptr<assets::Texture> m_blackCube;
};
}

export namespace aegis::render_passes::detail
{
/// @brief The key of a compute pipeline in a PipelineLibrary: its shader path and entry point.
[[nodiscard]] auto computePipelineKey(std::string_view shaderPath, std::string_view entryPoint) -> std::string;

/// @brief The key of a graphics pipeline in a PipelineLibrary: each stage (stage, shader path, entry point), and the
///        fields of 'desc' that decide the pipeline: the color attachments' formats, blends and alpha writes, the depth
///        and stencil formats, the depth state, cull mode and front face. Not its name, nor desc.shaders (the
///        stages' code).
[[nodiscard]] auto graphicsPipelineKey(const rhi::Pipeline::GraphicsDesc& desc, std::span<const ShaderEntry> stages)
    -> std::string;

/// @brief The key of a sampler in a PipelineLibrary: every field of 'desc' but its name.
[[nodiscard]] auto samplerKey(const rhi::Sampler::Desc& desc) -> std::string;
}
