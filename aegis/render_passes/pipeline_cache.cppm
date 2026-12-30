module;
#include <cassert>
export module aegis.render_passes:pipeline_cache;
import std;
import aegis.render_passes.scene;
import aegis.assets;
import aegis.render_graph;
import aegis.rhi;

export namespace aegis::render_passes
{
/// @brief How a pass draws a material: into the G-buffer, its depth only (a shadow view), lit and blended into the scene
///        color (the forward technique, which draws the blended materials the G-buffer can't hold), or projected onto the
///        surfaces in the G-buffer (a decal's).
enum class Technique
{
    GBuffer,
    Depth,
    Forward,
    Decal,
};

/// @brief Which shaders a geometry pass draws with: vertex shaders, one draw per instance (CPU-driven), or task and
///        mesh shaders, one indirect draw per draw batch (GPU-driven).
enum class GeometryPath
{
    CpuDriven,
    GpuDriven,
};

/// @brief Everything that picks one pipeline for a draw batch. The CPU-driven path draws mirrored instances
///        (InstanceFlags::Mirrored) with a clockwise front face; the GPU-driven path flips their winding in the
///        mesh shader instead, so its keys are always counter-clockwise.
struct PipelineKey
{
    Technique technique{ Technique::GBuffer };
    assets::MaterialVariant variant;
    GeometryPath path{ GeometryPath::CpuDriven };
    rhi::FrontFace frontFace{ rhi::FrontFace::CounterClockwise };

    auto operator==(const PipelineKey&) const -> bool = default;

    struct Hash
    {
        [[nodiscard]] auto operator()(const PipelineKey& key) const noexcept -> std::size_t
        {
            auto hash = assets::MaterialVariant::Hash{}(key.variant);
            hash ^= (static_cast<std::size_t>(key.technique) << 8) ^ (static_cast<std::size_t>(key.path) << 12) ^
                    (static_cast<std::size_t>(key.frontFace) << 13);
            return hash;
        }
    };
};

/// @brief Whether a material of alpha mode 'mode' blends with what is behind it (straight alpha, additive or
///        premultiplied), so the forward technique draws it.
[[nodiscard]] constexpr auto blends(assets::AlphaMode mode) noexcept -> bool
{
    switch (mode)
    {
    case assets::AlphaMode::Opaque:
    case assets::AlphaMode::Mask:
        return false;
    case assets::AlphaMode::Blend:
    case assets::AlphaMode::Additive:
    case assets::AlphaMode::Premultiplied:
        return true;
    }
    return false;
}

/// @brief The fixed-function state of a pipeline that its key decides: rhi::Pipeline::GraphicsDesc's cull mode, front
///        face and depth writes, and the blend and alpha writes of every color attachment.
struct PipelineState
{
    rhi::CullMode cullMode{ rhi::CullMode::Back };
    rhi::FrontFace frontFace{ rhi::FrontFace::CounterClockwise };
    rhi::BlendMode blend{ rhi::BlendMode::None }; // Forward: Alpha, Additive or Premultiplied, by the alpha mode. Decal: Alpha
    bool depthWrite{ true };
    bool writeAlpha{ true };

    auto operator==(const PipelineState&) const -> bool = default;
};

/// @brief The state a pipeline of 'key' is created with. The G-buffer holds surfaces, never a blend of them, and the
///        depth technique has no color to blend, so neither blends whatever the variant's alpha mode. The forward
///        technique blends as the variant's alpha mode says (straight alpha, additive or premultiplied) and tests
///        depth without writing it, so what it draws hides nothing drawn after it. The decal technique draws the back
///        faces of a decal's box, so the camera may be inside it, and blends straight alpha over the G-buffer's color
///        without touching its alpha (the shading model in "ARM"), whatever the variant's alpha and cull mode.
[[nodiscard]] constexpr auto pipelineState(const PipelineKey& key) noexcept -> PipelineState
{
    PipelineState state{ .cullMode = key.variant.cullMode, .frontFace = key.frontFace };
    switch (key.technique)
    {
    case Technique::GBuffer:
    case Technique::Depth:
        break;
    case Technique::Forward:
        state.blend = rhi::BlendMode::Alpha;
        if (key.variant.alphaMode == assets::AlphaMode::Additive)
            state.blend = rhi::BlendMode::Additive;
        else if (key.variant.alphaMode == assets::AlphaMode::Premultiplied)
            state.blend = rhi::BlendMode::Premultiplied;
        state.depthWrite = false;
        break;
    case Technique::Decal:
        state.cullMode = rhi::CullMode::Front;
        state.blend = rhi::BlendMode::Alpha;
        state.depthWrite = false;
        state.writeAlpha = false;
        break;
    }
    return state;
}

/// @brief The fragment entry point a pipeline of 'technique' for 'variant' draws with, in its technique file: the
///        G-buffer's, the forward and the decal technique's "fragmentMain"; for depth, "depthFragmentMain" in the masked build,
///        which alpha-tests, and none (a pipeline without a fragment stage) otherwise.
[[nodiscard]] constexpr auto fragmentEntry(Technique technique, const assets::MaterialVariant& variant) noexcept
    -> std::optional<std::string_view>
{
    switch (technique)
    {
    case Technique::GBuffer:
    case Technique::Forward:
    case Technique::Decal:
        return "fragmentMain";
    case Technique::Depth:
        if (variant.alphaMode == assets::AlphaMode::Mask)
            return "depthFragmentMain";
        return std::nullopt;
    }
    return std::nullopt;
}

/// @brief The SPIR-V file of 'technique' (its path in the shader folder, without .slang) built for 'variant'
///        (aegis_add_shaders TECHNIQUES): with its template's surface shader, and masked if its alpha mode is
///        AlphaMode::Mask. "gpu_driven/geometry" and an unlit variant give "gpu_driven/geometry.unlit.spv", or
///        "gpu_driven/geometry.unlit.masked.spv" masked.
[[nodiscard]] inline auto techniqueShader(std::string_view technique, const assets::MaterialVariant& variant) -> std::string
{
    assert(variant.materialTemplate && "a material variant names its template");
    const std::string_view masked = variant.alphaMode == assets::AlphaMode::Mask ? ".masked" : "";
    return std::format("{}.{}{}.spv", technique, variant.materialTemplate->surface(), masked);
}

/// @brief Whether the G-buffer technique draws 'batch': it has instances, its template has MaterialType 'type',
///        and it does not blend (blending needs the forward technique). The depth technique draws the same batches:
///        what the G-buffer holds casts shadows.
[[nodiscard]] inline auto drawsInGBuffer(const DrawBatch& batch, assets::MaterialType type = assets::MaterialType::Opaque)
    -> bool
{
    return batch.instanceCount > 0 && batch.variant.materialTemplate->type() == type &&
           !blends(batch.variant.alphaMode);
}

/// @brief Whether the forward technique draws 'batch': it has instances and blends, whatever its template's
///        MaterialType. Blended batches cast no shadows: the depth technique draws the G-buffer's batches only.
[[nodiscard]] inline auto drawsForward(const DrawBatch& batch) -> bool
{
    return batch.instanceCount > 0 && blends(batch.variant.alphaMode);
}

/// @brief Whether a pass of 'technique' draws 'batch': drawsForward for the forward technique, drawsInGBuffer (with
///        'type') for the G-buffer and depth, and never for the decal technique: a decal is no instance.
[[nodiscard]] inline auto drawsBatch(Technique technique, const DrawBatch& batch,
    assets::MaterialType type = assets::MaterialType::Opaque) -> bool
{
    switch (technique)
    {
    case Technique::GBuffer:
    case Technique::Depth:
        return drawsInGBuffer(batch, type);
    case Technique::Forward:
        return drawsForward(batch);
    case Technique::Decal:
        return false;
    }
    return false;
}

/// @brief A pipeline lookup's result (PipelineLibrary::startGraphics: null while in creation) as a PipelineCache's
///        entry: none while in creation.
[[nodiscard]] inline auto cacheEntry(std::expected<const rhi::Pipeline*, render_graph::Error> pipeline)
    -> std::expected<std::optional<const rhi::Pipeline*>, render_graph::Error>
{
    if (!pipeline)
        return std::unexpected{ std::move(pipeline.error()) };
    if (!*pipeline)
        return std::nullopt;
    return *pipeline;
}

/// @brief A pass's pipelines by PipelineKey: a view on its PipelineLibrary, which owns them and outlives the pass. Each
///        key is looked up (and its pipeline's creation started, if no pass started it before) when it is prepared,
///        before recording (RenderPass::prepare), until the library has it: a pipeline in creation is not ready, and
///        the pass skips its batches (find returns null) until a prepare finds it ready. The cache then finds it
///        without a library lookup until it goes with its pass, when the graph goes. A template over what it holds so
///        tests can cache plain values.
template<typename T = const rhi::Pipeline*>
class PipelineCache
{
public:
    /// @brief The value of a key, or none while it is in creation (PipelineLibrary::startGraphics).
    using Create = std::function<std::expected<std::optional<T>, render_graph::Error>(const PipelineKey&)>;

    explicit PipelineCache(Create create) :
        m_create{ std::move(create) }
    {
    }

    /// @brief Looks up the pipeline of 'key' unless the cache holds it.
    /// @return Whether the cache holds it now: false while it is in creation, and the next prepare asks again. The
    ///         creation's error; the key stays missing then, and the next prepare tries again.
    [[nodiscard]] auto prepare(const PipelineKey& key) -> std::expected<bool, render_graph::Error>
    {
        if (m_pipelines.contains(key))
            return true;
        auto created = m_create(key);
        if (!created)
            return std::unexpected{ created.error() };
        if (!*created)
            return false;
        m_pipelines.emplace(key, std::move(**created));
        return true;
    }

    /// @return nullptr if 'key' was not prepared, or is still in creation. The pointer stays valid while the cache
    ///         lives.
    [[nodiscard]] auto find(const PipelineKey& key) const -> const T*
    {
        const auto found = m_pipelines.find(key);
        return found != m_pipelines.end() ? &found->second : nullptr;
    }

    [[nodiscard]] auto contains(const PipelineKey& key) const -> bool { return m_pipelines.contains(key); }
    [[nodiscard]] auto size() const noexcept -> std::size_t { return m_pipelines.size(); }

private:
    Create m_create;
    std::unordered_map<PipelineKey, T, PipelineKey::Hash> m_pipelines;
};
}
