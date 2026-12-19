export module aegis.render_passes:ui_pass;
import std;
import :names;
import aegis.render_graph;
import aegis.rhi;

export namespace aegis::render_passes
{
/// @brief Draws ImGui over a "Final" before it is presented, or, rendering the views into targets of their own
///        (Desc::targetFormat), onto the frame's target while reading each view's "Final", so the scene passes come
///        first.
/// @note The ImGui context, its backends (platform and Vulkan: rhi::ImGuiBackend) and the frame's UI belong to the
///       caller: it builds the UI and calls ImGui::Render before the graph executes, so the pass only records the
///       draw data, and a rebuilt graph starts no backend. The backend must outlive the pass.
class UiPass : public render_graph::RenderPass
{
public:
    struct Desc
    {
        /// @brief The backend the pass records through; needed by createResources, so a graph can be declared without it.
        rhi::ImGuiBackend* backend{ nullptr };
        /// @brief Draw onto the frame's target (names::target), of this format and cleared first, and sample every one of 'finals'
        ///        (the views' targets, which the UI shows) instead of drawing over the first.
        std::optional<rhi::Format> targetFormat;
        /// @brief The images the UI draws over (the first) or samples (all, with targetFormat), by their names in the
        ///        graph: a view's is scopedName(view, names::finalImage); its "Inspect" (names::inspect) is one the UI
        ///        samples too.
        std::vector<std::string> finals{ std::string{ names::finalImage } };
    };

    UiPass(render_graph::ResourceDeclarations& declarations, Desc desc);

    [[nodiscard]] auto name() const -> std::string_view override;
    [[nodiscard]] auto createResources(render_graph::ResourcePool& pool) -> std::expected<void, render_graph::Error> override;
    auto execute(render_graph::ResourcePool& pool, const render_graph::FrameInfo& frameInfo) -> void override;

private:
    rhi::ImGuiBackend* m_backend;
    std::optional<rhi::Format> m_targetFormat;        // Drawing onto the frame's target
    std::optional<render_graph::ResourceId> m_target; // names::target, when drawing onto it
    std::vector<render_graph::ResourceId> m_finals;
};
}
