module;
#include "aegis/core/flags.h"

export module aegis.render_passes:texture_inspect;
import std;
import aegis.render_graph;
import aegis.rhi;
import :default_graph;
import :pipeline_library;

export namespace aegis::render_passes
{
/// @brief The channels of a texture TextureInspectPass shows: one alone as grey, several as their colors (an unpicked
///        color black). Alpha shows only alone: with colors, "Inspect" is opaque.
enum class InspectChannels : std::uint32_t
{
    None = 0,
    Red = 1 << 0,
    Green = 1 << 1,
    Blue = 1 << 2,
    Alpha = 1 << 3,
    Rgb = (1 << 0) | (1 << 1) | (1 << 2),
};
AEGIS_FLAGS(InspectChannels)

/// @brief What TextureInspectPass shows. Whoever declares the pass owns it, and the pass reads it every frame: a change
///        of anything but 'name' takes effect in the next frame, without a rebuild.
struct TextureInspection
{
    /// @brief The full name (render_graph::scopedName) of the texture the graph creates to show, such as "Main/Normal"
    ///        or "ShadowAtlas". Read once, when the pass is declared: another name needs a rebuild.
    std::string name;
    /// @brief The mip shown; past the texture's last, its last.
    std::uint32_t mip{ 0 };
    /// @brief Of an array texture, the layer shown; past its last, its last. A texture of one layer ignores it.
    std::uint32_t layer{ 0 };
    InspectChannels channels{ InspectChannels::Rgb };
    /// @brief The values shown as black and as white: each channel's value is mapped from [rangeMin, rangeMax] to [0, 1]
    ///        and clamped there. A range of no width shows everything above rangeMin white.
    float rangeMin{ 0.0f };
    float rangeMax{ 1.0f };
};

/// @brief Turns a texture the frame graph creates (a G-buffer channel, depth, a shadow map's layer, a mip of "Bloom") into
///        "Inspect", an image a UI can show: an RGBA16F texture following its scope's extent, which a compute shader fills
///        with one mip and layer of the source, point sampled, its range mapped to [0, 1] and its channels picked
///        (TextureInspection), as linear values. Declare it in a main view's scope (a shell's buildGraph) after the passes
///        whose result it shows: it reads the source as a sampled image after them. It leaves "Inspect" ready for
///        sampling in fragment shaders (render_graph::access::sampledFragment), its declared leftAs, and creates it with
///        TransferSrc usage too, so a check can read it back (Engine::readTexture).
///
/// The name must be one the graph creates a texture under, declared before the pass, in an inspectable format
/// (canInspect): an unresolved name fails the graph's build, and so does a format it can't show.
class TextureInspectPass : public render_graph::RenderPass
{
public:
    /// @brief 'inspection' must outlive the pass; 'desc' is the one the pass is declared with, whose pipelines outlive the
    ///        graph.
    TextureInspectPass(render_graph::ResourceDeclarations& declarations, const TextureInspection& inspection, const DefaultPassesDesc& desc);

    /// @brief Whether the pass can show a texture of 'format': float, unorm and depth formats (a depth format's depth),
    ///        not the depth-stencil ones, whose stencil it can't sample.
    [[nodiscard]] static auto inspectable(rhi::Format format) -> bool;
    /// @brief Whether 'declarations' create a texture under the full name 'name' that the pass can show (inspectable), so a
    ///        TextureInspectPass declared next can reference it.
    [[nodiscard]] static auto canInspect(const render_graph::ResourceDeclarations& declarations, std::string_view name) -> bool;

    [[nodiscard]] auto name() const -> std::string_view override;
    [[nodiscard]] auto createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error> override;
    auto execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void override;

private:
    const TextureInspection& m_inspection;
    PipelineLibrary& m_pipelines;
    render_graph::ResourceId m_source;
    render_graph::ResourceId m_inspect;
    const rhi::Pipeline* m_flat{ nullptr };  // texture_inspect.slang's inspect2D
    const rhi::Pipeline* m_array{ nullptr }; // texture_inspect.slang's inspectArray
};
}
