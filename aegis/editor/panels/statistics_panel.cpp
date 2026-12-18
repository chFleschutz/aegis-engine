module;

#include <imgui.h>

module aegis.editor;
import std;
import aegis.core;
import aegis.math;
import aegis.render_graph;
import aegis.world;
import :panels;
import :statistics;
import :theme;

namespace aegis::editor
{
namespace
{
// Counts of the world's entities and components, of the instances the renderer draws, and of those each view drew,
// culled and occluded.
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
};
}

auto makeStatisticsPanel() -> std::unique_ptr<Panel>
{
    return std::make_unique<StatisticsPanel>();
}
}
