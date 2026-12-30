// aegis.engine:canvas_frames: lays out and draws the drawn worlds' canvases (UiCanvas) for the canvas passes.
// An implementation partition: the engine's own, kept out of what games import, as it names the device.
module aegis.engine:canvas_frames;

import std;
import aegis.game;
import aegis.math;
import aegis.render_passes;
import aegis.rhi;
import aegis.ui;
import aegis.ui.render;
import aegis.world;

namespace aegis
{
/// @brief Lays out and draws the shown world's canvases, and those of the views' own worlds, on the main views, for the canvas passes: what the engine binds
///        to the canvas source before the frame graph prepares.
class CanvasFrameBuilder
{
public:
    /// @brief Textures resolve to their descriptors and sizes on 'device', which must outlive the builder.
    explicit CanvasFrameBuilder(rhi::Device& device) :
        m_device{ &device }
    {
    }

    /// @brief A main view that doesn't draw the shown world.
    struct OtherView
    {
        std::uint32_t view;        // Its index in the view plan
        world::Registry* registry; // The world it draws instead; null: none, so it shows no canvas
    };

    /// @brief Lays the tree of each canvas of 'registry' that 'filter' shows out at the extent of each main view of
    ///        'views' ('output' for a view that follows the output) on a display of 'contentScale', and draws it into that
    ///        view's draw lists, ordered by sort order, then entity. The view named 'gameView' is laid out last
    ///        (canvasLayoutOrder), so the trees keep its layout for input. A view of 'others' shows none of them, but the
    ///        visible canvases of its own world, laid out on it alone. The textures they draw resolve to their sampled
    ///        descriptors.
    /// @return The frame, valid until the next call.
    [[nodiscard]] auto build(world::Registry& registry, const CanvasFilter& filter, const render_passes::ViewPlan& views, std::string_view gameView,
        rhi::Extent2D output, float contentScale, std::span<const OtherView> others = {}) -> const ui::CanvasFrame&;

private:
    // Draws the canvases of 'registry' that 'filter' shows on each view of 'order', in that order
    void add(world::Registry& registry, const CanvasFilter& filter, const render_passes::ViewPlan& views, std::span<const std::uint32_t> order,
        rhi::Extent2D output, float contentScale);
    // A cleared draw list from the pool
    [[nodiscard]] auto nextList() -> ui::DrawList&;
    // Adds the textures 'list' draws to the frame
    void addTextures(const ui::DrawList& list);

    rhi::Device* m_device;
    ui::CanvasFrame m_frame;
    std::vector<std::unique_ptr<ui::DrawList>> m_lists; // Reused across frames; the first m_used are this frame's
    std::size_t m_used{ 0 };
};
}
