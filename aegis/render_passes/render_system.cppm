export module aegis.render_passes:render_system;
import std;
import aegis.render_passes.scene;
import :pipeline_library;
import aegis.render_graph;
import aegis.rhi;
import aegis.math;

export namespace aegis::render_passes
{
/// @brief What a render system records with, inside its pass's rendering.
struct RenderContext
{
    const rhi::CommandBuffer& cmd;
    const FrameScene& frameScene;
    std::uint32_t frameIndex;
    rhi::DeviceAddress camera;        // This frame's CameraData
    rhi::DeviceAddress lighting{ 0 }; // This frame's LightingUniforms, in a pass that lights or fogs what it draws (ForwardPass)
    /// @brief This frame's "PreviousModels", in a pass that writes motion vectors (GeometryPass's G-buffer): the
    ///        instances' previous models, static then dynamic; 0 elsewhere.
    rhi::DeviceAddress previousModels{ 0 };
    /// @brief This frame's "Sprites", in a pass that draws sprites (ForwardPass): what its SpriteRenderSystem
    ///        prepared; 0 elsewhere.
    rhi::DeviceAddress sprites{ 0 };
    /// @brief The camera of the pass's view (FrameScene::camera); none without one. A system that needs one draws
    ///        nothing without it (SkyBoxRenderSystem, the forward StaticMeshRenderSystem).
    std::optional<FrameScene::Camera> viewCamera;
    /// @brief The view matrix of the pass's camera (FrameScene::Camera::view), which blended draws sort by
    ///        (detail::sortBackToFront); identity without a camera.
    math::Float4x4 view = math::Float4x4::identity();
    /// @brief The planes of the pass's view, from the unjittered projection * view of its camera (as
    ///        CameraData::frustum), which render systems cull instances by; none: draw every instance.
    std::optional<render_graph::Frustum> frustum;
};

/// @brief The attachments a pass renders into, which a render system's pipelines must match.
struct RenderTargets
{
    std::span<const rhi::Pipeline::ColorAttachment> colorAttachments;
    rhi::Format depthAttachment{ rhi::Format::Unknown };
};

/// @brief Draws one kind of scene object inside a graphics pass.
class RenderSystem
{
public:
    RenderSystem() = default;
    RenderSystem(const RenderSystem&) = delete;
    RenderSystem(RenderSystem&&) = delete;
    virtual ~RenderSystem() = default;

    auto operator=(const RenderSystem&) -> RenderSystem& = delete;
    auto operator=(RenderSystem&&) -> RenderSystem& = delete;

    /// @brief Takes the system's pipelines for its pass's attachments from 'pipelines' (or remembers where to take
    ///        them from in prepare).
    [[nodiscard]] virtual auto createResources(PipelineLibrary& pipelines, rhi::Device& device, const RenderTargets& targets)
        -> std::expected<void, render_graph::Error> = 0;

    /// @brief Creates what drawing 'frameScene' needs and the system lacks (RenderPass::prepare).
    [[nodiscard]] virtual auto prepare(const FrameScene& /*frameScene*/) -> std::expected<void, render_graph::Error> { return {}; }

    virtual auto render(const RenderContext& context) -> void = 0;
};

/// @brief The render systems of a graphics pass, in the order they were added: they take their pipelines for the
///        pass's attachments, prepare and render in that order.
class RenderSystems
{
public:
    template<typename T, typename... Args>
        requires std::derived_from<T, RenderSystem> && std::constructible_from<T, Args...>
    auto add(Args&&... args) -> T&
    {
        auto system = std::make_unique<T>(std::forward<Args>(args)...);
        auto& ref = *system;
        m_systems.push_back(std::move(system));
        return ref;
    }

    /// @brief RenderSystem::createResources of each system; stops at the first error.
    [[nodiscard]] auto createResources(PipelineLibrary& pipelines, rhi::Device& device, const RenderTargets& targets)
        -> std::expected<void, render_graph::Error>;
    /// @brief RenderSystem::prepare of each system; stops at the first error.
    [[nodiscard]] auto prepare(const FrameScene& frameScene) -> std::expected<void, render_graph::Error>;
    /// @brief RenderSystem::render of each system.
    auto render(const RenderContext& context) -> void;

    [[nodiscard]] auto systems() const noexcept -> std::span<const std::unique_ptr<RenderSystem>> { return m_systems; }

private:
    std::vector<std::unique_ptr<RenderSystem>> m_systems;
};
}
