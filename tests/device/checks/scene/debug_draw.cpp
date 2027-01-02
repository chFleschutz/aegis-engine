module aegis.test;

import std;
import aegis.debug_draw;
import aegis.engine;
import aegis.math;
import aegis.reflect;
import aegis.rhi;
import aegis.scripting;
import aegis.world;

namespace aegis::test
{
namespace
{
// Draws a line in every update while 'drawing' is set.
struct LineDrawer : scripting::Script
{
    bool drawing{ false };
    math::Float3 from;
    math::Float3 to;

    void onUpdate(float) override
    {
        if (drawing)
            debug_draw::line(world(), from, to, { .color = { 0, 1, 0, 1 } });
    }
};

// A script draws a line in one frame, across the view in front of the helmet: every pixel it runs through has its color, and
// no other pixel changes. In the next frame, in which the script draws none, the whole frame is as it was before.
class DebugDrawCheck final : public SceneCheck
{
public:
    auto onStartup(Engine& engine, ShellReply& /*first*/) -> std::expected<void, std::string> override
    {
        if (auto registered = scripting::registerScript<LineDrawer>(engine.types(), "LineDrawer"); !registered)
            return std::unexpected{ std::format("registering LineDrawer: {}", reflect::describe(registered.error())) };
        return {};
    }

    // Called before the frame's update, so it reads back the frame before
    auto beforeUpdate(FrameContext& context, std::uint32_t frame) -> std::expected<void, std::string> override
    {
        if (frame == 0)
            return disableTemporalAa(context.frameGraph); // Its jitter makes every frame differ
        if (frame == attachFrame)
            return attachDrawer(context);
        if (frame < drawFrame || frame > drawFrame + 2)
            return {};
        auto pixels = context.engine.readFrame();
        if (!pixels)
            return std::unexpected{ describe(pixels.error()) };
        auto& drawer = *dynamic_cast<LineDrawer*>(context.world.registry().get<scripting::Scripts>(m_drawer).entries[0].script.get());
        if (frame == drawFrame)
        {
            m_before = std::move(*pixels);
            return placeLine(context.world, drawer);
        }
        drawer.drawing = false;
        if (frame == drawFrame + 1)
            return verifyLine(*pixels);
        if (const auto changed = changedPixels(*pixels, [](int, int) { return true; }); changed != 0)
            return std::unexpected{ std::format("{} pixels differ from the frame before the line, once none is drawn", changed) };
        m_verified = true;
        return {};
    }

    auto afterRun() -> std::expected<void, std::string> override
    {
        if (!m_verified)
            return std::unexpected{ "the run ended before the frame after the line was checked" };
        std::println("Debug draw verified: the script's line has its color in {} pixels, and the frame after it is as the one before", m_last - m_first + 1);
        return {};
    }

private:
    static constexpr std::uint32_t attachFrame{ 1 };
    static constexpr std::uint32_t drawFrame{ 4 };
    static constexpr float distance{ 1.0f };   // From the camera, in front of the helmet
    static constexpr float halfLength{ 0.3f }; // Meters, within the view at that distance
    static constexpr int lineRows{ 3 };        // Rows and columns this close to the line may change with it

    auto attachDrawer(FrameContext& context) -> std::expected<void, std::string>
    {
        auto& registry = context.world.registry();
        m_drawer = registry.create("LineDrawer");
        if (auto attached = scripting::attachScript(registry, context.types, m_drawer, "LineDrawer"); !attached)
            return std::unexpected{ std::format("attaching LineDrawer: {}", reflect::describe(attached.error())) };
        return {};
    }

    // Across the view through the middle of a row of pixels, where a line this thin covers each of them whole
    auto placeLine(world::World& world, LineDrawer& drawer) -> std::expected<void, std::string>
    {
        auto& registry = world.registry();
        const auto camera = world.mainCamera();
        if (!camera)
            return std::unexpected{ "the scene has no main camera" };
        const auto& eye = registry.get<GlobalTransform>(camera);
        const auto& matrices = registry.get<CameraMatrices>(camera);
        const auto toPixel = [&](const math::Float3& point) {
            const auto clip = matrices.projection * matrices.view * math::Float4{ point, 1.0f };
            const auto ndc = clip.xy() / clip.w; // y down, as the pixels'
            return math::Float2{ (ndc.x * 0.5f + 0.5f) * static_cast<float>(sceneExtent.x), (ndc.y * 0.5f + 0.5f) * static_cast<float>(sceneExtent.y) };
        };
        const auto middle = eye.location() + eye.forward() * distance;
        const float rowsPerMeter = toPixel(middle + eye.up()).y - toPixel(middle).y;
        m_row = static_cast<int>(sceneExtent.y / 2);
        const auto center = middle + eye.up() * ((static_cast<float>(m_row) + 0.5f - toPixel(middle).y) / rowsPerMeter);
        drawer.from = center - eye.right() * halfLength;
        drawer.to = center + eye.right() * halfLength;
        drawer.drawing = true;
        m_first = static_cast<int>(std::ceil(toPixel(drawer.from).x));
        m_last = static_cast<int>(std::floor(toPixel(drawer.to).x)) - 1;
        if (m_last - m_first < 100)
            return std::unexpected{ std::format("the line runs through the columns {} to {} only", m_first, m_last) };
        return {};
    }

    [[nodiscard]] auto verifyLine(std::span<const std::byte> pixels) const -> std::expected<void, std::string>
    {
        for (int column = m_first; column <= m_last; ++column)
        {
            const std::array color{ channel(pixels, column, m_row, 0), channel(pixels, column, m_row, 1), channel(pixels, column, m_row, 2) };
            if (color[0] > 4 || color[1] < 250 || color[2] > 4)
                return std::unexpected{ std::format("the line runs through the pixel ({}, {}), which is {}, not green", column, m_row, color) };
        }
        const auto changed = changedPixels(pixels, [this](int column, int row) {
            return std::abs(row - m_row) > lineRows || column < m_first - lineRows || column > m_last + lineRows;
        });
        if (changed != 0)
            return std::unexpected{ std::format("{} pixels away from the line changed with it", changed) };
        return {};
    }

    static auto channel(std::span<const std::byte> pixels, int column, int row, int index) -> int
    {
        return std::to_integer<int>(pixels[(static_cast<std::size_t>(row) * sceneExtent.x + static_cast<std::size_t>(column)) * 4 + static_cast<std::size_t>(index)]);
    }

    // The pixels 'counts' names in which a channel is off from the frame before the line by more than rounding
    [[nodiscard]] auto changedPixels(std::span<const std::byte> pixels, const std::function<bool(int column, int row)>& counts) const -> std::size_t
    {
        std::size_t changed{ 0 };
        for (int row = 0; row < static_cast<int>(sceneExtent.y); ++row)
        {
            for (int column = 0; column < static_cast<int>(sceneExtent.x); ++column)
            {
                if (!counts(column, row))
                    continue;
                int largest{ 0 };
                for (int index = 0; index < 3; ++index)
                    largest = std::max(largest, std::abs(channel(pixels, column, row, index) - channel(m_before, column, row, index)));
                changed += largest > 1 ? 1 : 0;
            }
        }
        return changed;
    }

    world::Entity m_drawer;
    std::vector<std::byte> m_before; // The frame before the line
    int m_row{ 0 };                  // The line's pixels: this row, from the column m_first to m_last
    int m_first{ 0 };
    int m_last{ 0 };
    bool m_verified{ false };
};

const RegisterSceneCheck<DebugDrawCheck> registered{ {
    .name = "debug-draw",
    .summary = "a script's debug line colours the pixels it runs through, and only while it is drawn",
    .frames = 8,
} };
}
}
