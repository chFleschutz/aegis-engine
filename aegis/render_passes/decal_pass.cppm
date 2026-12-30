export module aegis.render_passes:decal_pass;
import std;
import aegis.math;
import aegis.render_graph;
import aegis.render_passes.scene;
import aegis.rhi;
import :pipeline_cache;
import :pipeline_library;

export namespace aegis::render_passes
{
/// @brief Projects the frame's decals (FrameScene::decals) onto what a main view's geometry passes left in the G-buffer:
///        per decal the view shows it draws the decal's box, and where the surface "Depth" holds lies inside it, blends
///        the material's normal, albedo and ambient occlusion, roughness and metallic over "Normal", "Albedo" and "ARM",
///        by the surface's alpha times the decal's opacity and its angle fade (detail::decalFadeWeight). They blend in
///        the scene's order, a later one over an earlier one. "ARM"'s w, the shading model, stays the surface's, and
///        "Emissive" and "MotionVectors" are not written.
///
///        Pixels nothing opaque covers stay as they are, so the lighting still skips them. A decal's material draws with
///        Technique::Decal whatever its alpha and cull mode, with one pipeline per material template and front face,
///        created on a job: it draws from the frame its pipeline is done. Records nothing without a decal in view or a
///        camera.
class DecalPass : public render_graph::RenderPass
{
public:
    /// @brief The shader file it draws with (techniqueShader).
    static constexpr std::string_view shaderFile{ "decal" };

    /// @param view The index of the view in FrameScene::views it draws in (whose "CameraData" it reads).
    DecalPass(render_graph::ResourceDeclarations& declarations, const FrameSceneSource& scene, PipelineLibrary& pipelines, std::uint32_t view = 0);

    [[nodiscard]] auto name() const -> std::string_view override;
    [[nodiscard]] auto createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error> override;
    /// @brief Takes the pipelines of every decal's material template, in view or not.
    [[nodiscard]] auto prepare(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error> override;
    auto execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void override;

    /// @brief The decals its last execute drew.
    [[nodiscard]] auto drawnCount() const noexcept -> std::uint32_t { return m_drawn; }

private:
    [[nodiscard]] auto findPipeline(const PipelineKey& key) const -> std::expected<std::optional<const rhi::Pipeline*>, render_graph::Error>;

    const FrameSceneSource& m_scene;
    PipelineLibrary& m_pipelineLibrary;
    std::uint32_t m_view;
    std::array<render_graph::ResourceId, 3> m_targets; // "Normal", "Albedo" and "ARM", as decal.slang outputs them
    render_graph::ResourceId m_depth;
    render_graph::ResourceId m_cameraData;
    rhi::Device* m_device{ nullptr };
    std::vector<rhi::Pipeline::ColorAttachment> m_colorAttachments;
    PipelineCache<> m_pipelines;
    std::uint32_t m_drawn{ 0 };
};
}

export namespace aegis::render_passes::detail
{
/// @brief Where a decal whose inverse model matrix is 'inverseModel' reads its material for the surface at 'world': u from
///        0 to 1 along the box's right axis, v down its up axis, so an image stands upright in the box. None outside the
///        box. The C++ twin of decal.slang's decalUv and isInsideBox.
[[nodiscard]] auto decalUv(const math::Float4x4& inverseModel, math::Float3 world) -> std::optional<math::Float2>;

/// @brief The cosine decal.slang fades by for a decal whose angle fade is 'angleFade' radians, which is kept from 1 to
///        180 degrees: none would leave no angle to fade over.
[[nodiscard]] auto decalFadeCosine(float angleFade) -> float;

/// @brief How much of a decal a surface shows whose normal is 'normal': 1 facing against 'projection', the direction the
///        decal projects in (both normalized), falling to 0 at the angle whose cosine is 'fadeCosine' (decalFadeCosine)
///        and past it. The C++ twin of decal.slang's fadeWeight.
[[nodiscard]] auto decalFadeWeight(math::Float3 normal, math::Float3 projection, float fadeCosine) -> float;

/// @brief The key of the pipeline 'decal' draws with: its material's template alone, not its alpha and cull mode, and a
///        clockwise front face if its box is mirrored.
[[nodiscard]] auto decalPipelineKey(const FrameScene::Decal& decal) -> PipelineKey;

/// @brief The positions in 'decals' of the ones 'camera' shows, in their order: those with an opacity above 0 whose box's
///        bounding sphere is in the view.
[[nodiscard]] auto visibleDecals(std::span<const FrameScene::Decal> decals, const FrameScene::Camera& camera) -> std::vector<std::uint32_t>;
}
