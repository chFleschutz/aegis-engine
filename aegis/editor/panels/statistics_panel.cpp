module;

#include <cfloat>
#include <imgui.h>

#include "aegis/editor/theme.h"

module aegis.editor;
import std;
import aegis.core;
import aegis.math;
import aegis.render_graph;
import aegis.render_passes;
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
// The least width of a section, in font sizes: as many stand side by side as fit.
constexpr float sectionWidth{ 22.0f };

// A count in tabular digits at the right of its table cell, dimmed when zero, "–" for none.
void drawCount(const TabularText& tabular, std::optional<std::uint64_t> count)
{
    ImGui::PushStyleColor(ImGuiCol_Text, count.value_or(0) == 0 ? theme::textMuted : theme::text);
    tabular.item(count ? std::format("{}", *count) : std::string{ "–" }, true);
    ImGui::PopStyleColor();
}

// Counts of the world's entities and components, of the instances the renderer draws, and of those each view drew,
// culled and occluded; the device's memory use per heap and the frame graph's. Each in a section, side by side where the
// panel is wide enough.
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

        // Short of the pin button over the first row
        const float width = std::max(ImGui::GetContentRegionAvail().x - trailingWidth(), 1.0f);
        const int columns = std::clamp(static_cast<int>(width / (sectionWidth * ImGui::GetFontSize())), 1, 4);
        if (!ImGui::BeginTable("##sections", columns, ImGuiTableFlags_SizingStretchSame, ImVec2{ width, 0.0f }))
            return;
        ImGui::TableNextColumn();
        drawCounts("Scene",
            {
                { "Entities", summary.entities },
                { "Dynamic", registry.view<DynamicTag>().size(), true },
                { "Mesh renderers", registry.view<MeshRenderer>().size() },
                { "Point lights", registry.view<PointLight>().size() },
                { "Spot lights", registry.view<SpotLight>().size() },
                { "Cameras", registry.view<Camera>().size() },
            });
        ImGui::TableNextColumn();
        drawCounts("Drawing",
            {
                { "Draw batches", summary.drawBatches },
                { "Instances", summary.instances },
                { "Static", instances.staticInstanceCount(), true },
                { "Dynamic", instances.dynamicInstanceCount(), true },
            });
        ImGui::TableNextColumn();
        drawViews(frame);
        ImGui::TableNextColumn();
        drawMemory(frame);
        ImGui::EndTable();
    }

private:
    struct Count
    {
        const char* label;
        std::uint64_t count;
        bool part{ false }; // Of the count above it: indented and dimmed
    };

    // A section of counts, each beside its label.
    static void drawCounts(const char* title, std::initializer_list<Count> counts)
    {
        ImGui::SeparatorText(title);
        if (!ImGui::BeginTable(title, 2, ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_NoHostExtendX))
            return;
        // As wide in every section, so the numbers line up
        ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 9.0f);
        ImGui::TableSetupColumn("Count", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFontSize() * 4.0f);
        const TabularText tabular;
        for (const auto& [label, count, part] : counts)
        {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (part)
            {
                ImGui::Indent();
                ImGui::TextDisabled("%s", label);
                ImGui::Unindent();
            }
            else
                ImGui::TextUnformatted(label);
            ImGui::TableNextColumn();
            drawCount(tabular, count);
        }
        ImGui::EndTable();
    }

    // Each view's drawn, culled and occluded instances, "–" for a view without a camera this frame. With occlusion
    // culling on (GPU-driven main views) the three add up to the view's unblended instances (blended ones count as
    // none); occluded is 0 elsewhere. The shadow views, of which there are many, are folded into a row with their sums.
    static void drawViews(const FrameContext& frame)
    {
        const auto views = viewCounts(frame);
        if (views.empty())
            return;
        ImGui::SeparatorText("Views");
        if (!ImGui::BeginTable("##views", 4, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit))
            return;
        ImGui::TableSetupColumn("View", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Drawn");
        ImGui::TableSetupColumn("Culled");
        ImGui::TableSetupColumn("Occluded");
        ImGui::TableHeadersRow();

        const auto& plan = frame.presentation.viewPlan();
        const auto isShadow = [&plan](const render_passes::ViewDrawCounts& each) {
            const auto view = std::ranges::find(plan.views(), each.view, &render_passes::ViewPlan::View::name);
            return view != plan.views().end() && view->kind == render_passes::ViewKind::Shadow;
        };
        const TabularText tabular;
        const auto countCells = [&tabular](const std::optional<render_passes::DrawCounts>& counts) {
            for (const auto count : { &render_passes::DrawCounts::drawn, &render_passes::DrawCounts::culled, &render_passes::DrawCounts::occluded })
            {
                ImGui::TableNextColumn();
                drawCount(tabular, counts ? std::optional<std::uint64_t>{ (*counts).*count } : std::nullopt);
            }
        };
        const auto viewRow = [&](const render_passes::ViewDrawCounts& each) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TreeNodeEx(each.view.c_str(), ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen | ImGuiTreeNodeFlags_SpanAllColumns);
            countCells(each.counts);
        };

        std::size_t shadows{ 0 };
        std::optional<render_passes::DrawCounts> sum; // None while no shadow view has a camera
        for (const auto& each : views)
        {
            if (!isShadow(each))
            {
                viewRow(each);
                continue;
            }
            ++shadows;
            if (!each.counts)
                continue;
            if (!sum)
                sum.emplace();
            sum->drawn += each.counts->drawn;
            sum->culled += each.counts->culled;
            sum->occluded += each.counts->occluded;
        }
        if (shadows > 0)
        {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            const bool open = ImGui::TreeNodeEx("Shadows", ImGuiTreeNodeFlags_SpanAllColumns);
            ImGui::SameLine();
            ImGui::TextDisabled("%s", std::format("{} {}", shadows, shadows == 1 ? "view" : "views").c_str());
            countCells(sum);
            if (open)
            {
                for (const auto& each : views | std::views::filter(isShadow))
                    viewRow(each);
                ImGui::TreePop();
            }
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
        if (ImGui::BeginTable("##memory", 3, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit))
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
                ImGui::AlignTextToFramePadding();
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
                // On the bar's text line: tabular text doesn't follow AlignTextToFramePadding
                ImGui::SetCursorPosY(ImGui::GetCursorPosY() + ImGui::GetStyle().FramePadding.y);
                tabular.item(std::format("{}", heap.allocationCount), true);
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        ImGui::TextDisabled("%s", stats.budgetFromDriver ? "Usage and budgets from the driver" : "Usage and budgets estimated: 80% of each heap");
        ImGui::TextUnformatted("Frame graph");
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
