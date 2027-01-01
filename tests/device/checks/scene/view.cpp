module;

#include <imgui.h>

module aegis.test;

import std;
import aegis.assets;
import aegis.engine;
import aegis.math;
import aegis.render_graph;
import aegis.rhi;

namespace aegis::test
{
namespace
{
// The second view in the UI, and below it colors drawn with Presentation::drawLinearImage in a row of cells at the bottom
// right, over ImGui's own rectangles. The last frame reads the cells back from the frame before.
class ViewCheck final : public SecondViewCheck
{
public:
    auto afterUpdate(FrameContext& context, std::uint32_t frame) -> std::expected<void, std::string> override
    {
        const auto shown = SecondViewCheck::afterUpdate(context, frame);
        const auto drawn = drawCells(context, frame);
        if (!shown)
            return shown;
        if (!drawn || frame == 0 || !isLastFrame(frame))
            return drawn;
        return verifyCells(context);
    }

    void onShutdown() override
    {
        m_opaqueColor.reset();
        m_halfColor.reset();
    }

private:
    struct Cell
    {
        std::string_view what;
        std::array<int, 3> expected;
    };
    static constexpr std::array cells{
        Cell{ "a linear color, encoded", { 128, 0, 255 } },
        Cell{ "half of it over white, blended once encoded", { 191, 128, 255 } },
        Cell{ "a rectangle the image's clip leaves out", { 40, 60, 80 } },
        Cell{ "a rectangle drawn after the images", { 10, 200, 30 } },
    };
    static constexpr float cellSize{ 32.0f };

    // The left edge of a cell on the screen, 'down' cells below the row's top.
    static auto corner(std::size_t cell, float down) -> ImVec2
    {
        constexpr math::Float2 origin{ static_cast<float>(sceneExtent.x) - cellSize * (static_cast<float>(cells.size()) + 1.0f), static_cast<float>(sceneExtent.y) - cellSize * 2.0f };
        return { origin.x + cellSize * static_cast<float>(cell), origin.y + cellSize * down };
    }

    auto drawCells(FrameContext& context, std::uint32_t frame) -> std::expected<void, std::string>
    {
        if (frame == 0)
        {
            auto& device = context.frameGraph.pool().device();
            const math::Float3 color{ 0.2140411f, 0.0f, 1.0f }; // sRGB 0.5, 0 and 1
            for (auto [texture, alpha] : { std::pair{ &m_opaqueColor, 1.0f }, std::pair{ &m_halfColor, 0.5f } })
            {
                auto created = assets::Texture::solidColor(device, { color.x, color.y, color.z, alpha }, "Linear Color");
                if (!created)
                    return std::unexpected{ std::format("creating a linear image failed: {}", describe(created.error())) };
                *texture = std::move(*created);
            }
        }
        if (!m_opaqueColor || !m_halfColor)
            return {}; // Frame 0 reported it

        std::expected<void, std::string> result;
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{});
        ImGui::SetNextWindowPos(corner(0, 0.0f));
        ImGui::SetNextWindowSize(ImVec2{ cellSize * static_cast<float>(cells.size()), cellSize });
        ImGui::Begin("Linear Images", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs);
        auto& list = *ImGui::GetWindowDrawList();
        const auto drawImage = [&](const assets::Texture& texture, std::size_t first, std::size_t last) {
            const auto min = corner(first, 0.0f);
            const auto max = corner(last, 1.0f);
            if (auto drawn = context.presentation.drawLinearImage(texture.view(), rhi::Filter::Linear, { min.x, min.y }, { max.x, max.y }); !drawn)
                result = std::unexpected{ std::format("drawing a linear image failed: {}", describe(drawn.error())) };
        };
        list.AddRectFilled(corner(1, 0.0f), corner(2, 1.0f), IM_COL32_WHITE);
        list.AddRectFilled(corner(2, 0.0f), corner(3, 1.0f), IM_COL32(40, 60, 80, 255));
        drawImage(*m_opaqueColor, 0, 1);
        list.PushClipRect(corner(1, 0.0f), corner(2, 1.0f), true);
        drawImage(*m_halfColor, 1, 3);
        list.PopClipRect();
        list.AddRectFilled(corner(3, 0.0f), corner(4, 1.0f), IM_COL32(10, 200, 30, 255));
        ImGui::End();
        ImGui::PopStyleVar();
        return result;
    }

    static auto verifyCells(FrameContext& context) -> std::expected<void, std::string>
    {
        const auto pixels = context.engine.readFrame();
        if (!pixels)
            return std::unexpected{ std::format("reading the linear images back failed: {}", describe(pixels.error())) };
        std::string wrong;
        for (std::size_t cell = 0; cell < cells.size(); ++cell)
        {
            const auto middle = corner(cell, 0.5f);
            const auto offset = (static_cast<std::size_t>(middle.y) * sceneExtent.x + static_cast<std::size_t>(middle.x + cellSize / 2.0f)) * 4;
            std::array<int, 3> read{};
            for (std::size_t channel = 0; channel < read.size(); ++channel)
                read[channel] = std::to_integer<int>((*pixels)[offset + channel]);
            const auto& [what, expected] = cells[cell];
            if (!std::ranges::equal(read, expected, [](int a, int b) { return std::abs(a - b) <= 1; }))
                wrong += std::format("{}{} is {}, not {}", wrong.empty() ? "" : "; ", what, read, expected);
        }
        if (!wrong.empty())
            return std::unexpected{ std::format("linear images: {}", wrong) };
        std::println("Linear images read back: {} cells of the UI", cells.size());
        return {};
    }

    std::shared_ptr<assets::Texture> m_opaqueColor; // A linear color
    std::shared_ptr<assets::Texture> m_halfColor;   // The same, half transparent
};

const RegisterSceneCheck<ViewCheck> registered{ {
    .name = "view",
    .summary = "a second camera's view of its own size, shown in the UI and resized halfway, with linear images drawn below it",
} };
}
}
