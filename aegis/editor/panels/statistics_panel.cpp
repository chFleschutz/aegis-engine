module;

#include <cfloat>
#include <imgui.h>

module aegis.editor;
import std;
import aegis.core;
import aegis.math;
import aegis.render_graph;
import aegis.rhi;
import aegis.world;
import :panels;
import :statistics;
import :theme;
import :widgets;

namespace aegis::editor
{
namespace
{
// Counts of the world's entities and components, of the instances the renderer draws, and of those each view drew,
// culled and occluded; the device's memory use per heap and the frame graph's.
class StatisticsPanel final : public Panel
{
public:
    [[nodiscard]] auto name() const -> std::string_view override { return "Statistics"; }
    [[nodiscard]] auto icon() const -> const char* override { return theme::icons::stats; }
    [[nodiscard]] auto placement() const -> Placement override { return Placement::Drawer; }
    [[nodiscard]] auto menu() const -> Menu override { return Menu::Debug; }

    void draw(EditorContext& editor, FrameContext& frame) override
    {
        auto& registry = editor.world()->registry();
        const auto& instances = frame.instances(*editor.world());
        const auto summary = statisticsSummary(editor, frame);

        ImGui::Text("Entities: %d", static_cast<int>(summary.entities));
        ImGui::Text(" - Dynamic Entities: %d", static_cast<int>(registry.view<DynamicTag>().size()));
        ImGui::Separator();
        ImGui::Text("Mesh renderers: %d", static_cast<int>(registry.view<MeshRenderer>().size()));
        ImGui::Text("Point Lights: %d", static_cast<int>(registry.view<PointLight>().size()));
        ImGui::Text("Spot Lights: %d", static_cast<int>(registry.view<SpotLight>().size()));
        ImGui::Text("Cameras: %d", static_cast<int>(registry.view<Camera>().size()));
        ImGui::Separator();
        ImGui::Text("Draw Batches: %d", static_cast<int>(summary.drawBatches));
        ImGui::Text("Total Instances: %d", static_cast<int>(summary.instances));
        ImGui::Text(" - Static Instances: %d", static_cast<int>(instances.staticInstanceCount()));
        ImGui::Text(" - Dynamic Instances: %d", static_cast<int>(instances.dynamicInstanceCount()));
        drawViews(frame);
        drawMemory(frame);
    }

private:
    // Each view's drawn, culled and occluded instances, "–" for a view without a camera this frame. With occlusion
    // culling on (GPU-driven main views) the three add up to the view's unblended instances (blended ones count as
    // none); occluded is 0 elsewhere.
    static void drawViews(const FrameContext& frame)
    {
        const auto views = viewCounts(frame);
        if (views.empty())
            return;
        ImGui::Separator();
        if (!ImGui::BeginTable("##views", 4, ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingFixedFit))
            return;
        ImGui::TableSetupColumn("View", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Drawn");
        ImGui::TableSetupColumn("Culled");
        ImGui::TableSetupColumn("Occluded");
        ImGui::TableHeadersRow();
        for (const auto& [view, counts] : views)
        {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(view.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(counts ? std::format("{}", counts->drawn).c_str() : "–");
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(counts ? std::format("{}", counts->culled).c_str() : "–");
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(counts ? std::format("{}", counts->occluded).c_str() : "–");
        }
        ImGui::EndTable();
    }

    // Each memory heap's usage of its budget, as a bar and in MB, and its allocations; then the bytes the frame graph's
    // resources take (ResourcePool::totalMemorySize).
    static void drawMemory(const FrameContext& frame)
    {
        const auto& pool = frame.frameGraph.pool();
        const auto stats = pool.device().memoryStats();
        const TabularText tabular;
        ImGui::SeparatorText("GPU memory");
        if (ImGui::BeginTable("##memory", 3, ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingFixedFit))
        {
            ImGui::TableSetupColumn("Heap");
            ImGui::TableSetupColumn("Usage of budget", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Allocations");
            ImGui::TableHeadersRow();
            for (std::size_t index = 0; index < stats.heaps.size(); ++index)
            {
                const auto& heap = stats.heaps[index];
                ImGui::PushID(static_cast<int>(index));
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::Text("%d  %s", static_cast<int>(index), heap.deviceLocal ? "Device local" : "Host visible");
                if (ImGui::BeginItemTooltip())
                {
                    ImGui::TextUnformatted(std::format("Heap size: {}", formatMegabytes(heap.size)).c_str());
                    ImGui::TextUnformatted(std::format("The engine's blocks: {}", formatMegabytes(heap.blockBytes)).c_str());
                    ImGui::TextUnformatted(std::format("Allocated in them: {}", formatMegabytes(heap.allocationBytes)).c_str());
                    ImGui::EndTooltip();
                }
                ImGui::TableNextColumn();
                const double fraction = heap.budget > 0 ? static_cast<double>(heap.usage) / static_cast<double>(heap.budget) : 0.0;
                ImGui::ProgressBar(static_cast<float>(std::min(fraction, 1.0)), ImVec2{ -FLT_MIN, 0.0f }, "");
                // The bar's figures in tabular digits, centered on it
                const std::string usage = std::format("{} / {}", formatMegabytes(heap.usage), formatMegabytes(heap.budget));
                const ImVec2 min = ImGui::GetItemRectMin();
                const ImVec2 max = ImGui::GetItemRectMax();
                tabular.draw(std::round((min.x + max.x - tabular.width(usage)) * 0.5f),
                    std::round((min.y + max.y - ImGui::GetTextLineHeight()) * 0.5f), ImGui::GetColorU32(ImGuiCol_Text), usage);
                ImGui::TableNextColumn();
                tabular.item(std::format("{}", heap.allocationCount), true);
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        ImGui::TextDisabled("%s", stats.budgetFromDriver ? "Usage and budgets from the driver" : "Usage and budgets estimated: 80% of each heap");
        ImGui::TextUnformatted("Frame graph:");
        ImGui::SameLine();
        tabular.item(formatMegabytes(pool.totalMemorySize()));
    }
};
}

auto makeStatisticsPanel() -> std::unique_ptr<Panel>
{
    return std::make_unique<StatisticsPanel>();
}
}
