module aegis.test;

import std;
import aegis.engine;
import aegis.math;
import aegis.render_passes;

namespace aegis::test
{
namespace
{
// The frame of the camera cut, and how many frames later the converged frame is compared with it.
constexpr std::uint32_t cameraCutFrame{ 40 };
constexpr std::uint32_t cameraCutSettleFrames{ 20 };

// A camera moving past the helmet, then cutting to the sky (#498): no temporal AA history survives the cut.
class MovingCameraCheck final : public SceneCheck
{
public:
    auto onStartup(Engine& engine, ShellReply& /*first*/) -> std::expected<void, std::string> override
    {
        m_engine = &engine;
        return {};
    }

    auto beforeUpdate(FrameContext& /*context*/, std::uint32_t frame) -> std::expected<void, std::string> override
    {
        m_camera = movingCamera(frame);
        return checkCameraCut(frame);
    }

    [[nodiscard]] auto views(std::uint32_t /*frame*/) const -> std::vector<RenderView> override
    {
        return { RenderView{ .name = std::string{ render_passes::names::mainView }, .camera = m_camera, .extent = sceneExtent } };
    }

private:
    // This frame's camera. Until cameraCutFrame it looks at the helmet from in front while moving
    // sideways past it, so the history must follow the motion; from then on it stands still behind the scene facing
    // away from it, at the sky alone, and its first frame there is a cut.
    [[nodiscard]] static auto movingCamera(std::uint32_t frame) -> RenderView::Camera
    {
        const auto aspect = static_cast<float>(sceneExtent.x) / static_cast<float>(sceneExtent.y);
        const auto projection = math::perspective(math::radians(60.0f), aspect, 0.1f, 1000.0f);
        const bool cut = frame >= cameraCutFrame;
        const math::Float3 position = cut ? math::Float3{ 0.0f, -6.0f, 0.5f }
                                          : math::Float3{ -0.6f + 0.03f * static_cast<float>(frame), -3.0f, 0.0f };
        const auto forward = cut ? -math::world::forward<float> : math::world::forward<float>;
        return RenderView::Camera{
            .view = math::viewMatrix(position, forward),
            .projection = projection,
            .position = position,
            .cut = frame == cameraCutFrame,
        };
    }

    // At the safe point: the view's image of the frame of the cut (read the frame after it) must match
    // the one cameraCutSettleFrames later, once the history converged. The sky alone has no edges to accumulate, so
    // only history kept from the helmet before the cut can tell them apart.
    auto checkCameraCut(std::uint32_t frame) -> std::expected<void, std::string>
    {
        constexpr int tolerance{ 2 };            // Per channel, of 255: the fp16 history rounds a little differently
        constexpr double maxDiffering{ 0.0001 }; // The share of pixels allowed past it: kept history shows in ~0.1%
        if (frame != cameraCutFrame + 1 && frame != cameraCutFrame + cameraCutSettleFrames + 1)
            return {};
        auto pixels = m_engine->readView(render_passes::names::mainView);
        if (!pixels)
            return std::unexpected{ std::format("reading the view back failed: {}", describe(pixels.error())) };
        if (frame == cameraCutFrame + 1)
        {
            m_afterCut = std::move(*pixels);
            return {};
        }
        if (pixels->size() != m_afterCut.size())
            return std::unexpected{ std::format("the settled frame has {} bytes, the frame after the cut {}", pixels->size(), m_afterCut.size()) };
        std::size_t differing{ 0 };
        int largest{ 0 };
        for (std::size_t i = 0; i < pixels->size(); i += 4)
        {
            int difference{ 0 };
            for (std::size_t channel = 0; channel < 3; ++channel)
                difference = std::max(difference, std::abs(std::to_integer<int>((*pixels)[i + channel]) - std::to_integer<int>(m_afterCut[i + channel])));
            largest = std::max(largest, difference);
            differing += difference > tolerance ? 1 : 0;
        }
        const auto total = pixels->size() / 4;
        if (static_cast<double>(differing) > maxDiffering * static_cast<double>(total))
            return std::unexpected{ std::format("the frame after the cut differs from the one {} frames later in {} of {} pixels by more than {} (up to {}): history from before the cut",
                cameraCutSettleFrames, differing, total, tolerance, largest) };
        std::println("Camera cut verified: the frame after the cut matches the one {} frames later ({} of {} pixels differ by more than {}, up to {})",
            cameraCutSettleFrames, differing, total, tolerance, largest);
        return {};
    }

    Engine* m_engine{ nullptr };
    std::optional<RenderView::Camera> m_camera; // This frame's
    std::vector<std::byte> m_afterCut;          // The view's image of the cut's frame
};

const RegisterSceneCheck<MovingCameraCheck> registered{ {
    .name = "moving-camera",
    .summary = "the frame after a camera cut shows no history from before it",
    .frames = 70,
} };
}
}
