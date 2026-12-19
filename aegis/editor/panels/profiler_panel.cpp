module;

#include <imgui.h>

#include "aegis/editor/theme.h"

module aegis.editor;
import std;
import aegis.core;
import :panels;
import :theme;

namespace aegis::editor
{
namespace
{
// A CPU scope's times, as the profiler averages them.
struct CpuRow
{
    std::string name;
    double averageMs{ 0.0 };
    double maxMs{ 0.0 };
};

// One of the graph's lines.
struct Series
{
    FrameTime time;
    const char* label;
    ImVec4 color;
};

constexpr std::array series{
    Series{ FrameTime::Frame, "Frame", theme::plotFrame },
    Series{ FrameTime::Cpu, "CPU", theme::plotCpu },
    Series{ FrameTime::Gpu, "GPU", theme::plotGpu },
};

// The frame times marked in the graph: 60 and 30 fps.
constexpr std::array levels{ 1000.0f / 60.0f, 1000.0f / 30.0f };

// The graph's top is at least this (ms), so the 60 fps level shows with a fast frame.
constexpr float minGraphTop = 20.0f;

// The CPU scopes the profiler times, by name.
auto cpuRows(const Profiler& profiler) -> std::vector<CpuRow>
{
    std::vector<CpuRow> rows;
    rows.reserve(profiler.times().size());
    for (const auto& [name, times] : profiler.times())
        rows.push_back({ .name = name, .averageMs = times.average(), .maxMs = times.max() });
    std::ranges::sort(rows, {}, &CpuRow::name);
    return rows;
}

// 'part' of 'whole' in percent; 0 when there is no whole.
auto share(double part, double whole) -> double
{
    return whole > 0.0 ? part / whole * 100.0 : 0.0;
}

// The rows a times table shows before it scrolls.
constexpr std::size_t maxTableRows = 16;

// Name, average, maximum and share columns, as tall as its 'rows' up to maxTableRows; false when the table is clipped
// away.
auto beginTimesTable(const char* id, const char* first, const char* shareOf, std::size_t rows) -> bool
{
    ImGuiTableFlags flags = ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_BordersOuterH | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit;
    ImVec2 outerSize{ 0.0f, 0.0f }; // Its rows' height
    if (rows > maxTableRows)
    {
        flags |= ImGuiTableFlags_ScrollY;
        outerSize.y = (ImGui::GetTextLineHeight() + ImGui::GetStyle().CellPadding.y * 2.0f) * static_cast<float>(maxTableRows + 1);
    }
    if (!ImGui::BeginTable(id, 4, flags, outerSize))
        return false;
    ImGui::TableSetupScrollFreeze(0, 1); // The header stays
    ImGui::TableSetupColumn(first, ImGuiTableColumnFlags_WidthStretch);
    ImGui::TableSetupColumn("Average (ms)");
    ImGui::TableSetupColumn("Max (ms)");
    ImGui::TableSetupColumn(shareOf);
    ImGui::TableHeadersRow();
    return true;
}

// The numbers of a row of a times table; a maximum below 0 leaves its cell empty.
void timesCells(double averageMs, double maxMs, double percent)
{
    ImGui::TableNextColumn();
    ImGui::Text("%7.3f", averageMs);
    ImGui::TableNextColumn();
    if (maxMs >= 0.0)
        ImGui::Text("%7.3f", maxMs);
    ImGui::TableNextColumn();
    ImGui::Text("%6.1f", percent);
}

// The frame time, the CPU scopes (Profiler) and the frame graph's GPU passes: the last frames' times as a graph, and
// tables of averages and maxima (FrameTimeHistory, docs/editor.md).
class ProfilerPanel final : public Panel
{
public:
    [[nodiscard]] auto name() const -> std::string_view override { return "Profiler"; }
    [[nodiscard]] auto icon() const -> const char* override { return theme::icons::profiler; }
    [[nodiscard]] auto placement() const -> Placement override { return Placement::Drawer; }
    [[nodiscard]] auto menu() const -> Menu override { return Menu::Debug; }

    void draw(EditorContext& editor, FrameContext&) override
    {
        // Before the button, so a click on Pause keeps this frame's rows with this frame's history
        if (!m_paused)
            m_cpu = cpuRows(Profiler::instance());
        drawPauseButton(editor);
        const FrameTimeHistory& history = m_paused ? m_frozen : editor.frameTimes();

        ImGui::SameLine();
        drawAverages(history);
        drawGraph(history);
        ImGui::Spacing();
        drawCpuTable(history);
        ImGui::Spacing();
        drawGpuTable(history);
    }

private:
    // Pause keeps the times shown as they are while the frames go on; Resume shows the current ones again.
    void drawPauseButton(const EditorContext& editor)
    {
        const auto label = std::format("{} {}###pause", m_paused ? theme::icons::play : theme::icons::pause, m_paused ? "Resume" : "Pause");
        bool clicked = false;
        {
            const theme::AccentFillScope fill{ m_paused };
            clicked = ImGui::Button(label.c_str());
        }
        ImGui::SetItemTooltip(m_paused ? "Show the current times again" : "Keep the graph and the tables as they are now");
        if (!clicked)
            return;
        m_paused = !m_paused;
        if (m_paused)
            m_frozen = editor.frameTimes();
    }

    // The averages of the three times, each in its line's color, and the frame rate.
    static void drawAverages(const FrameTimeHistory& history)
    {
        ImGui::AlignTextToFramePadding();
        const double frameMs = history.average(FrameTime::Frame);
        for (const auto& line : series)
        {
            if (line.time != FrameTime::Frame)
                ImGui::SameLine(0.0f, ImGui::GetStyle().ItemSpacing.x * 3.0f);
            ImGui::TextColored(line.color, "%s %.2f ms", line.label, history.average(line.time));
        }
        ImGui::SameLine(0.0f, ImGui::GetStyle().ItemSpacing.x * 3.0f);
        ImGui::TextDisabled("%.0f fps", frameMs > 0.0 ? 1000.0 / frameMs : 0.0);
    }

    // The last frameHistoryLength frames' times as lines on one scale, the newest at the right, over the 60 and 30 fps
    // levels. Hovering shows a frame's three times.
    static void drawGraph(const FrameTimeHistory& history)
    {
        const ImGuiStyle& style = ImGui::GetStyle();
        const float top = std::max(history.peak() * 1.1f, minGraphTop);
        // The scale's labels in a column left of the plot: its top, and the levels
        const float textHeight = ImGui::GetTextLineHeight();
        const float labelsWidth = ImGui::CalcTextSize("000.0 ms").x + style.ItemSpacing.x;
        const ImVec2 start = ImGui::GetCursorScreenPos();
        const ImVec2 origin{ start.x + labelsWidth, start.y };
        const ImVec2 size{ std::max(ImGui::GetContentRegionAvail().x - labelsWidth, 1.0f), 96.0f * theme::scale() };
        const ImVec2 innerMin{ origin.x + style.FramePadding.x, origin.y + style.FramePadding.y };
        const ImVec2 innerMax{ origin.x + size.x - style.FramePadding.x, origin.y + size.y - style.FramePadding.y };
        const auto levelY = [&](float ms) { return innerMax.y - (innerMax.y - innerMin.y) * ms / top; };

        // The background and the levels under the lines; each label right-aligned beside its line, from the top down,
        // where it clears the label above it
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        drawList->AddRectFilled(origin, ImVec2{ origin.x + size.x, origin.y + size.y }, theme::packed(theme::bgFrame), style.FrameRounding);
        const auto label = [&](float ms, float y) {
            const auto text = std::format("{:.1f} ms", ms);
            const float x = origin.x - style.ItemSpacing.x - ImGui::CalcTextSize(text.c_str()).x;
            drawList->AddText(ImVec2{ x, y }, theme::packed(theme::textMuted), text.c_str());
        };
        label(top, innerMin.y);
        float labelsEnd = innerMin.y + textHeight;
        const float lineWidth = std::max(1.0f, std::round(theme::scale()));
        for (const float level : levels | std::views::reverse)
        {
            if (level >= top)
                continue;
            const float y = std::round(levelY(level));
            drawList->AddLine(ImVec2{ innerMin.x, y }, ImVec2{ innerMax.x, y }, theme::packed(theme::plotLevel), lineWidth);
            const float labelY = y - textHeight * 0.5f;
            if (labelY < labelsEnd)
                continue;
            label(level, labelY);
            labelsEnd = labelY + textHeight;
        }

        // A plot per time, on one scale, each over the last one's place
        ImGui::PushStyleColor(ImGuiCol_FrameBg, ImVec4{ 0.0f, 0.0f, 0.0f, 0.0f });
        for (const auto& line : series)
        {
            ImGui::SetCursorScreenPos(origin);
            ImGui::PushStyleColor(ImGuiCol_PlotLines, line.color);
            ImGui::PushStyleColor(ImGuiCol_PlotLinesHovered, line.color);
            const auto samples = history.samples(line.time);
            ImGui::PlotLines(std::format("##{}", line.label).c_str(), samples.data(), static_cast<int>(samples.size()), static_cast<int>(history.offset()), nullptr, 0.0f, top, size);
            ImGui::PopStyleColor(2);
        }
        ImGui::PopStyleColor();

        // One tooltip with the hovered frame's three times, in place of the plots' own (the last tooltip set wins)
        if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(innerMin, innerMax) && innerMax.x > innerMin.x)
        {
            const float t = std::clamp((ImGui::GetIO().MousePos.x - innerMin.x) / (innerMax.x - innerMin.x), 0.0f, 0.9999f);
            const auto index = static_cast<std::size_t>(t * static_cast<float>(frameHistoryLength - 1));
            ImGui::SetTooltip("%zu frames ago\nFrame %.2f ms\nCPU %.2f ms\nGPU %.2f ms", frameHistoryLength - 1 - index,
                history.at(FrameTime::Frame, index), history.at(FrameTime::Cpu, index), history.at(FrameTime::Gpu, index));
        }
    }

    // The CPU scopes by name, each with its share of the frame time.
    void drawCpuTable(const FrameTimeHistory& history) const
    {
        if (!beginTimesTable("CPU Times", "CPU Scope", "Frame (%)", m_cpu.size()))
            return;
        const double frameMs = history.average(FrameTime::Frame);
        for (const auto& row : m_cpu)
        {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(row.name.c_str());
            timesCells(row.averageMs, row.maxMs, share(row.averageMs, frameMs));
        }
        ImGui::EndTable();
    }

    // The GPU passes grouped by scope (a view), each group with its summed average, in execution order, each with its
    // share of the GPU total; the total last.
    static void drawGpuTable(const FrameTimeHistory& history)
    {
        const auto passes = history.passes();
        const auto groups = history.groups();
        if (!beginTimesTable("GPU Times", "GPU Pass", "GPU (%)", groups.size() + passes.size() + 1))
            return;
        const double gpuMs = history.average(FrameTime::Gpu);
        for (const auto& group : groups)
        {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            const char* scope = group.scope.empty() ? "Unscoped" : group.scope.c_str();
            const bool open = ImGui::TreeNodeEx(scope, ImGuiTreeNodeFlags_DefaultOpen | ImGuiTreeNodeFlags_SpanAllColumns);
            timesCells(group.averageMs, -1.0, share(group.averageMs, gpuMs));
            if (!open)
                continue;
            for (const auto index : group.passes)
            {
                const auto& pass = passes[index];
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                const auto label = FrameTimeHistory::nameInScope(pass.name);
                ImGui::PushID(static_cast<int>(index));
                ImGui::TreeNodeEx("##pass", ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen | ImGuiTreeNodeFlags_SpanAllColumns, "%.*s", static_cast<int>(label.size()), label.data());
                ImGui::PopID();
                timesCells(pass.gpuMs.average(), pass.gpuMs.max(), share(pass.gpuMs.average(), gpuMs));
            }
            ImGui::TreePop();
        }
        if (!passes.empty())
        {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted("Total");
            timesCells(gpuMs, history.max(FrameTime::Gpu), 100.0);
        }
        ImGui::EndTable();
    }

    bool m_paused{ false };
    FrameTimeHistory m_frozen; // The times Pause keeps
    std::vector<CpuRow> m_cpu; // The CPU scopes as last read, kept while paused
};
}

auto makeProfilerPanel() -> std::unique_ptr<Panel>
{
    return std::make_unique<ProfilerPanel>();
}
}
