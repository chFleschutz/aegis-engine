export module aegis.editor:texture_preview;
import std;
import aegis.render_graph;
import aegis.render_passes;
import aegis.rhi;

export namespace aegis::editor
{
/// @brief The channels a texture of 'format' has: red alone for a one-channel or a depth format, red and green for a
///        two-channel one, the three colors for one without alpha, and alpha too where it has it. None for Unknown.
[[nodiscard]] auto formatChannels(rhi::Format format) -> render_passes::InspectChannels;

/// @brief The swizzle of a view that shows the channels 'shown' of a texture: one alone, alpha too, as opaque grey;
///        several as their colors, the others 0, with the texture's alpha if it is shown and opaque if not; none as black.
[[nodiscard]] auto channelSwizzle(render_passes::InspectChannels shown) -> rhi::Swizzle;

/// @brief Sets what a texture of 'format' shows at first: its colors (formatChannels without alpha, so a one-channel
///        format shows as grey) of mip 0 and layer 0 in [0, 1], or for a depth format in [0, 0.1], where most of a
///        perspective camera's depth lies. Leaves the name.
void resetInspection(render_passes::TextureInspection& inspection, rhi::Format format);

/// @brief The extent of mip 'mip' of a texture of 'extent': halved per mip, at least 1×1.
[[nodiscard]] auto mipExtent(rhi::Extent2D extent, std::uint32_t mip) -> rhi::Extent2D;

/// @brief The texel of a texture of 'extent' under the point at 'u' and 'v' ([0, 1] across an image showing the whole
///        texture, from its top left), clamped to the texture.
[[nodiscard]] auto texelAt(float u, float v, rhi::Extent2D extent) -> std::array<std::uint32_t, 2>;

/// @brief The frame-graph texture the Renderer panel previews: one at a time, of the editor's one view (the viewport's,
///        names::mainView, which play renders through too, so Play and Stop keep it). The shell owns it, declares its
///        TextureInspectPass in its buildGraph (declare) and replies its revision (ShellReply::graphRevision), so picking
///        another texture rebuilds the graph once; its mip, layer, channels and range take effect in the next frame
///        without a rebuild.
class TexturePreview
{
public:
    /// @brief Where the inspection stands in the frame graph built last.
    enum class State
    {
        None,          ///< Nothing is inspected
        Pending,       ///< The graph is rebuilt for the inspected texture at the next frame's start
        Shown,         ///< The editor's view writes it into "<view>/Inspect" (names::inspect)
        Missing,       ///< The editor's view has no texture of that name declared before the inspection
        Uninspectable, ///< Its format can't be shown (render_passes::TextureInspectPass::inspectable)
    };

    /// @brief Inspects the texture of the full name 'name' (render_graph::scopedName) from the next graph on, with its
    ///        format's first settings (resetInspection, once the graph's build sees the format). Inspecting the texture
    ///        inspected already changes nothing.
    void inspect(std::string_view name);
    /// @brief Inspects nothing from the next graph on.
    void clear();

    /// @brief What the pass shows; the panel edits all but the name, which inspect sets.
    [[nodiscard]] auto inspection() -> render_passes::TextureInspection& { return m_inspection; }
    [[nodiscard]] auto inspection() const -> const render_passes::TextureInspection& { return m_inspection; }
    [[nodiscard]] auto inspecting() const -> bool { return !m_inspection.name.empty(); }
    [[nodiscard]] auto state() const -> State;
    /// @brief The revision of what declare adds, for ShellReply::graphRevision: inspect and clear step it when the
    ///        inspected name changes.
    [[nodiscard]] auto revision() const -> std::uint64_t { return m_revision; }

    /// @brief In the shell's buildGraph for 'view': in the editor's view, adds a TextureInspectPass after the passes
    ///        declared so far when the inspected texture is one of them in an inspectable format, and records the
    ///        outcome (state). A texture inspected anew starts at its format's settings.
    void declare(render_graph::GraphBuilder& graph, const render_passes::DefaultPassesDesc& desc, const render_passes::ViewContext& view);

    /// @brief The panel showed "Inspect" while it was Shown; for --editor-inspect's check.
    void markShown() { m_shown = true; }
    [[nodiscard]] auto wasShown() const -> bool { return m_shown; }

private:
    render_passes::TextureInspection m_inspection; // The pass reads it every frame; it outlives the frame graph
    std::uint64_t m_revision{ 0 };
    std::string m_builtName;      // The inspected name the last declare in the editor's view saw
    State m_built{ State::None }; // What that declare did with it
    std::string m_settingsFor;    // The name whose format the settings were reset for
    bool m_shown{ false };
};
}
