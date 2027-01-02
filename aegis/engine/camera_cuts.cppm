// aegis.engine:camera_cuts: when a view's camera is a cut, from where the cameras of the last drawn frame came. A partition
// of its own without a device, exported so its unit test reaches it.
export module aegis.engine:camera_cuts;

import std;
import aegis.world;

export namespace aegis::detail
{
/// @brief Where a view's camera comes from.
struct CameraSource
{
    const world::World* world{ nullptr }; ///< The world the view draws, through the shell's camera too
    world::Entity mainCamera;             ///< The world's main camera; none: the shell's camera
    bool ownWorld{ false };               ///< Of a view with a world of its own (RenderView::world)

    auto operator==(const CameraSource&) const -> bool = default;
};

/// @brief Finds the camera cuts (FrameScene::Camera::cut): a view's camera is one if it comes from elsewhere than in the
///        last drawn frame. A frame that is not drawn (the renderer skips one whose swapchain is out of date) changes
///        nothing but that a cut the shell set in it holds until a frame is drawn, as no pass saw it.
///
///        Each frame: beginFrame, follow for each view with a camera, and frameDrawn if the frame was drawn.
class CameraCuts
{
public:
    /// @brief Forgets the sources of a frame that was not drawn.
    void beginFrame();
    /// @brief Whether the camera of the view named 'view' is a cut this frame: its source differs from the last drawn
    ///        frame's, or that frame had none for the view, or the shell set a cut ('shellCut') now or in a frame since
    ///        that was not drawn. Each view at most once per frame.
    [[nodiscard]] auto follow(const std::string& view, const CameraSource& source, bool shellCut) -> bool;
    /// @brief The passes saw this frame's cuts: its sources are what the next frames compare with.
    void frameDrawn();
    /// @brief Forgets 'world', which is about to be destroyed: a view that drew it cuts next, even if a new world has its
    ///        address.
    void forget(const world::World& world);

private:
    using Sources = std::unordered_map<std::string, CameraSource>; // By view name; a view without a camera has none

    Sources m_drawn;                             // The last drawn frame's
    Sources m_frame;                             // This frame's, until it is drawn
    std::unordered_set<std::string> m_shellCuts; // The views the shell cut since the last drawn frame
};
}
