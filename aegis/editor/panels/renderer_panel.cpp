module;

#include <cassert>
#include <imgui.h>

module aegis.editor;
import std;
import aegis.core;
import aegis.reflect;
import aegis.render_graph;
import aegis.renderer;
import aegis.rhi;
import :panels;
import :theme;
import :widgets;

namespace aegis::editor
{
namespace
{
auto lifetimeName(render_graph::Lifetime lifetime) -> const char*
{
    switch (lifetime)
    {
    case render_graph::Lifetime::Frame: return "Frame";
    case render_graph::Lifetime::Persistent: return "Persistent";
    case render_graph::Lifetime::History: return "History";
    }
    return "Unknown";
}

// A row per resource the frame graph creates or imports (none per reference), in declaration order, as created now
auto resourceRows(const render_graph::ResourcePool& pool) -> std::vector<GraphResourceRow>
{
    using Kind = render_graph::ResourceDescription::Kind;
    std::vector<GraphResourceRow> rows;
    const auto descriptions = pool.describe();
    for (std::uint32_t index = 0; index < descriptions.size(); ++index)
    {
        const auto& description = descriptions[index];
        if (description.kind == Kind::Reference)
            continue;
        const render_graph::ResourceId id{ index };
        auto& row = rows.emplace_back(GraphResourceRow{
            .resource = index,
            .name = std::string{ description.name },
            .kind = description.kind == Kind::Texture ? "Texture" : "Buffer",
            .format = description.format ? std::string{ rhi::formatName(*description.format) } : std::string{},
        });
        if (description.imported)
        {
            row.lifetime = "Imported";
            continue;
        }
        row.size = pool.memorySize(id);
        if (description.texture)
        {
            const auto& image = pool.device().get(pool.texture(id).image);
            row.extent = std::array{ image.extent().x, image.extent().y };
            row.mips = image.mipLevels();
            row.layers = image.arrayLayers();
            row.lifetime = lifetimeName(description.texture->lifetime);
        }
        else if (description.buffer)
        {
            row.lifetime = description.buffer->perFrame ? "Per frame" : "Single";
        }
    }
    return rows;
}

// The renderer's extent, then a tab of the frame graph's resources with their sizes and one of its passes (with their
// settings) grouped by scope.
class RendererPanel final : public Panel
{
public:
    [[nodiscard]] auto name() const -> std::string_view override { return "Renderer"; }
    [[nodiscard]] auto icon() const -> const char* override { return theme::icons::renderer; }
    [[nodiscard]] auto placement() const -> Placement override { return Placement::Drawer; }
    [[nodiscard]] auto menu() const -> Menu override { return Menu::Debug; }

    // A pass's settings, set on the object the pass reads (the engine's RenderSettings, shared by every view's passes and
    // kept across graph rebuilds): runtime tunables, not scene data, so no undo entry.
    static void drawSettings(const render_graph::PassSettings& settings, FrameContext& frame)
    {
        const auto edit = [&](const PropertyRow& row, const reflect::Value& value, bool) {
            if (auto written = row.field->setter(settings.object, value); !written)
                log::warn("Cannot set {}.{}: {}", settings.type.name, row.field->name, describe(written.error()));
        };
        drawPropertyGrid(settings.type, settings.object, false, projectDatabase(frame.assets), edit);
    }

    void draw(EditorContext&, FrameContext& frame) override
    {
        // Renderer info
        ImGui::SeparatorText("Renderer Info");
        const auto extent = frame.renderer.extent();
        ImGui::Text("Extent: %d x %d", extent.x, extent.y);
        ImGui::Text("Aspect Ratio: %.2f", static_cast<float>(extent.x) / static_cast<float>(extent.y));

        // A tab each: a view's many scopes of passes would push the resources far down
        if (!ImGui::BeginTabBar("##frameGraph"))
            return;
        if (ImGui::BeginTabItem("Frame Graph Resources"))
        {
            drawResources(frame.frameGraph.pool());
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("Render Passes"))
        {
            drawPasses(frame);
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }

private:
    // A collapsing header per scope (a view's passes; "Unscoped" for the shared and the output passes), in the order of
    // each scope's first pass, and in it the scope's passes in execution order, each with its settings, reads and writes.
    static void drawPasses(FrameContext& frame)
    {
        const auto& pool = frame.frameGraph.pool();
        const auto passes = frame.frameGraph.describePasses();
        std::vector<std::string_view> scopes;
        scopes.reserve(passes.size());
        for (const auto& pass : passes)
            scopes.push_back(pass.scope);
        for (const auto& group : groupPassesByScope(scopes))
        {
            ImGui::PushID(group.scope.c_str());
            // "###": its ID stays when a rebuild changes the count, and with it whether it is open
            const std::string header = std::format("{} ({})###scope", group.scope.empty() ? "Unscoped" : group.scope, group.passes.size());
            if (ImGui::CollapsingHeader(header.c_str()))
            {
                for (const auto index : group.passes)
                {
                    const auto& description = passes[index];
                    // Inside its scope's header, a pass goes by its name without the scope's
                    std::string_view passName = description.name;
                    if (!group.scope.empty() && passName.starts_with(group.scope) && passName.substr(group.scope.size()).starts_with('/'))
                        passName.remove_prefix(group.scope.size() + 1);
                    ImGui::PushID(static_cast<int>(index));
                    if (ImGui::TreeNode(std::string{ passName }.c_str()))
                    {
                        if (const auto settings = description.pass->settings())
                            drawSettings(*settings, frame);
                        for (const auto& [label, handles] : { std::pair{ "Reads", &description.reads }, std::pair{ "Writes", &description.writes } })
                        {
                            if (handles->empty() || !ImGui::TreeNode(label))
                                continue;
                            for (const auto handle : *handles)
                            {
                                const std::string name{ pool.name(handle) };
                                ImGui::BulletText("%s", name.c_str());
                            }
                            ImGui::TreePop();
                        }
                        ImGui::TreePop();
                    }
                    ImGui::PopID();
                }
            }
            ImGui::PopID();
        }
    }

    // Each resource the graph creates or imports, once, sortable by any column (by size, largest first, at first), and
    // the total the graph holds as the last row. Numbers in tabular digits; "–" where a resource has no value.
    static void drawResources(const render_graph::ResourcePool& pool)
    {
        auto rows = resourceRows(pool);
        const auto total = graphResourcesSize(rows);
        assert(total == pool.totalMemorySize() && "The resource table's rows add up to what the frame graph holds");

        // It scrolls in the panel's height left (at least ten lines) under headers that stay, so the sort stays in reach
        const ImGuiTableFlags flags = ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_BordersOuterH | ImGuiTableFlags_RowBg | ImGuiTableFlags_Sortable | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollY;
        const float height = std::max(ImGui::GetContentRegionAvail().y, ImGui::GetTextLineHeightWithSpacing() * 10.0f);
        if (!ImGui::BeginTable("Resources", 8, flags, ImVec2{ 0.0f, height }))
            return;
        using Column = GraphResourceColumn;
        const auto setupColumn = [](const char* label, Column column, ImGuiTableColumnFlags columnFlags = ImGuiTableColumnFlags_None) {
            ImGui::TableSetupColumn(label, columnFlags, 0.0f, static_cast<ImGuiID>(column));
        };
        setupColumn("Name", Column::Name, ImGuiTableColumnFlags_WidthStretch);
        setupColumn("Kind", Column::Kind);
        setupColumn("Format", Column::Format);
        setupColumn("Extent", Column::Extent, ImGuiTableColumnFlags_PreferSortDescending);
        setupColumn("Mips", Column::Mips, ImGuiTableColumnFlags_PreferSortDescending);
        setupColumn("Layers", Column::Layers, ImGuiTableColumnFlags_PreferSortDescending);
        setupColumn("Lifetime", Column::Lifetime);
        setupColumn("Size", Column::Size, ImGuiTableColumnFlags_DefaultSort | ImGuiTableColumnFlags_PreferSortDescending);
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableHeadersRow();

        // Sorted anew every frame: the rows are, and a resize may change their sizes
        if (const ImGuiTableSortSpecs* specs = ImGui::TableGetSortSpecs(); specs && specs->SpecsCount > 0)
        {
            const auto& spec = specs->Specs[0];
            sortGraphResources(rows, static_cast<Column>(spec.ColumnUserID), spec.SortDirection == ImGuiSortDirection_Descending);
        }

        const TabularText tabular;
        const auto number = [&](const std::optional<std::uint32_t>& value) {
            tabular.item(value ? std::format("{}", *value) : std::string{ "–" }, true);
        };
        for (const auto& row : rows)
        {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(row.name.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(row.kind.c_str());
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(row.format.empty() ? "–" : row.format.c_str());
            ImGui::TableNextColumn();
            tabular.item(row.extent ? std::format("{} × {}", (*row.extent)[0], (*row.extent)[1]) : std::string{ "–" }, true);
            ImGui::TableNextColumn();
            number(row.mips);
            ImGui::TableNextColumn();
            number(row.layers);
            ImGui::TableNextColumn();
            ImGui::TextUnformatted(row.lifetime.c_str());
            ImGui::TableNextColumn();
            tabular.item(row.size ? formatMegabytes(*row.size) : std::string{ "–" }, true);
        }

        // The total, in the header's colors so it reads apart from the rows
        ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
        ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, ImGui::GetColorU32(ImGuiCol_TableHeaderBg));
        ImGui::TableNextColumn();
        ImGui::Text("Total (%d resources)", static_cast<int>(rows.size()));
        ImGui::TableSetColumnIndex(static_cast<int>(Column::Size));
        tabular.item(formatMegabytes(total), true);
        ImGui::EndTable();
    }
};
}

auto makeRendererPanel() -> std::unique_ptr<Panel>
{
    return std::make_unique<RendererPanel>();
}
}
