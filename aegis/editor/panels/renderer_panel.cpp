module;

#include <cassert>
#include <imgui.h>

#include "aegis/editor/theme.h"

module aegis.editor;
import std;
import aegis.core;
import aegis.reflect;
import aegis.render_graph;
import aegis.render_passes;
import aegis.renderer;
import aegis.rhi;
import :panels;
import :texture_preview;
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

// The section of the pass list a pass declared in 'scope' goes into
auto passSection(std::string_view scope, const render_passes::ViewPlan& plan) -> PassSection
{
    if (scope.empty())
        return PassSection::Shared;
    const auto view = std::ranges::find(plan.views(), scope, &render_passes::ViewPlan::View::name);
    if (view == plan.views().end())
        return PassSection::View;
    if (view->ownWorld)
        return PassSection::Preview;
    return view->kind == render_passes::ViewKind::Shadow ? PassSection::Shadow : PassSection::View;
}

// 'name' without "<scope>/", if it has it: what a pass or resource is called among those of its scope
auto nameIn(std::string_view scope, std::string_view name) -> std::string_view
{
    if (!scope.empty() && name.starts_with(scope) && name.substr(scope.size()).starts_with('/'))
        name.remove_prefix(scope.size() + 1);
    return name;
}

// The full name of the resource 'handle' of a pass declared in 'scope': a reference has the name it was declared with,
// which finds the scope's resource first, then the unscoped one (ResourceDeclarations)
auto fullName(const render_graph::ResourceDeclarations& declarations, render_graph::ResourceId handle, std::string_view scope) -> std::string
{
    const auto name = declarations.name(handle);
    if (!scope.empty() && !name.contains('/'))
    {
        if (auto scoped = render_graph::scopedName(scope, name); declarations.find(scoped))
            return scoped;
    }
    return std::string{ name };
}

auto extentText(const GraphResourceRow& row) -> std::string
{
    return row.extent ? std::format("{} × {}", (*row.extent)[0], (*row.extent)[1]) : std::string{};
}

// The image the preview shows: the viewport's view's "Inspect" (TexturePreview declares it there)
auto previewImage() -> std::string
{
    return render_graph::scopedName(render_passes::names::mainView, render_passes::names::inspect);
}

// Whether 'resource' (its full name) is in the scope of a view with a world of its own, an asset editor's preview: the
// inspection is declared in the viewport's scope and doesn't take it.
auto ofPreview(std::string_view resource, std::span<const ViewTarget> views) -> bool
{
    return std::ranges::any_of(views, [resource](const ViewTarget& view) { return view.ownWorld && resource.starts_with(view.name + '/'); });
}

// A tab of the frame graph's passes, by view and with their GPU times, and one of its resources with their sizes. Each
// lists them on the left and shows the selected one on the right: a pass's settings and what it reads and writes, a
// resource's facts and, of a texture, its preview (TexturePreview). A click on what a pass reads or writes shows it
// among the resources.
class RendererPanel final : public Panel
{
public:
    explicit RendererPanel(TexturePreview& preview) :
        m_preview{ preview }
    {
    }

    [[nodiscard]] auto name() const -> std::string_view override { return "Renderer"; }
    [[nodiscard]] auto icon() const -> const char* override { return theme::icons::renderer; }
    [[nodiscard]] auto placement() const -> Placement override { return Placement::Drawer; }
    [[nodiscard]] auto menu() const -> Menu override { return Menu::Debug; }

    void draw(EditorContext& editor, FrameContext& frame) override
    {
        // A texture inspected from outside (--editor-inspect)
        if (m_preview.inspecting() && m_resource != m_preview.inspection().name)
            showResource(m_preview.inspection().name);

        drawHeader(frame);
        ImGui::PushID(static_cast<int>(m_tab));
        if (m_tab == Tab::Passes)
            drawPasses(editor, frame);
        else
            drawResources(frame);
        ImGui::PopID();
    }

private:
    enum class Tab
    {
        Passes,
        Resources,
    };

    // The tabs, the shown one's filter and the output's extent, in one row.
    void drawHeader(const FrameContext& frame)
    {
        const ImGuiStyle& style = ImGui::GetStyle();
        const ImVec2 start = ImGui::GetCursorScreenPos();
        const float end = start.x + ImGui::GetContentRegionAvail().x - trailingWidth();
        float tabsEnd = start.x;
        // The panel's own tabs are as dark as the window where they are not selected: an underline marks the one that is
        ImGui::PushStyleColor(ImGuiCol_Tab, theme::bgWindow);
        if (ImGui::BeginTabBar("##tabs"))
        {
            const auto front = std::exchange(m_frontTab, std::nullopt);
            const auto shown = m_tab;
            for (const auto& [tab, label] : { std::pair{ Tab::Passes, "Passes" }, std::pair{ Tab::Resources, "Resources" } })
            {
                ImGui::PushStyleColor(ImGuiCol_Text, tab == shown ? theme::text : theme::textDim);
                const bool selected = ImGui::BeginTabItem(label, nullptr, front == tab ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None);
                ImGui::PopStyleColor();
                const ImVec2 min = ImGui::GetItemRectMin();
                const ImVec2 max = ImGui::GetItemRectMax();
                tabsEnd = max.x;
                if (!selected)
                    continue;
                m_tab = tab;
                const float line = std::max(1.0f, std::round(2.0f * theme::scale()));
                ImGui::GetWindowDrawList()->AddRectFilled(ImVec2{ min.x, max.y - line }, max, theme::packed(theme::accent));
                ImGui::EndTabItem();
            }
            ImGui::EndTabBar();
        }
        ImGui::PopStyleColor();

        // The filter beside the tabs, then the extent at the row's end where there is room for both
        const float gap = 2.0f * style.ItemSpacing.x;
        const float space = end - tabsEnd - gap;
        const float field = std::min(ImGui::GetFontSize() * 16.0f, space);
        if (field > ImGui::GetFontSize() * 4.0f)
        {
            ImGui::SetCursorScreenPos(ImVec2{ tabsEnd + gap, start.y });
            ImGui::SetNextItemWidth(field);
            ImGui::PushID(static_cast<int>(m_tab));
            searchField("##filter", m_tab == Tab::Passes ? "Filter passes" : "Filter resources", filter());
            ImGui::PopID();
        }
        const TabularText tabular;
        const auto extent = frame.renderer.extent();
        const auto output = std::format("Output {} × {}", extent.x, extent.y);
        if (const float width = tabular.width(output); space >= field + gap + width)
            tabular.draw(end - width, start.y + style.FramePadding.y, theme::packed(theme::textMuted), output);
        ImGui::SetCursorScreenPos(ImVec2{ start.x, start.y + ImGui::GetFrameHeight() + style.ItemSpacing.y });
    }

    // The shown tab's filter.
    [[nodiscard]] auto filter() -> std::string& { return m_filters[static_cast<std::size_t>(m_tab)]; }

    // --- The passes ---

    void drawPasses(const EditorContext& editor, FrameContext& frame)
    {
        const auto passes = frame.frameGraph.describePasses();
        std::unordered_map<std::string_view, double> times; // The rolling averages by the passes' full names
        for (const auto& pass : editor.frameTimes().passes())
            times.emplace(pass.name, pass.gpuMs.average());
        drawSplit(
            true, m_share,
            [&] { drawPassList(passes, times, frame.presentation.viewPlan()); },
            [&] {
                const auto selected = std::ranges::find(passes, std::string_view{ m_pass }, &render_graph::PassDescription::name);
                if (selected == passes.end())
                    drawCenteredHint("Select a pass to see its settings and what it reads and writes");
                else
                    drawPass(*selected, times, frame);
            });
    }

    using PassTimes = std::unordered_map<std::string_view, double>;

    // The passes the filter lets through with their GPU times: each view's in a group of its own, the shadow views' and the
    // asset editors' previews' groups in one each, all with the sum of their passes. The main view starts open. A filter
    // opens every group.
    void drawPassList(std::span<const render_graph::PassDescription> passes, const PassTimes& times, const render_passes::ViewPlan& plan)
    {
        std::vector<std::size_t> shown;
        std::vector<PassScope> scopes;
        for (std::size_t index = 0; index < passes.size(); ++index)
        {
            if (!core::containsIgnoringCase(passes[index].name, filter()))
                continue;
            shown.push_back(index);
            scopes.push_back({ .name = passes[index].scope, .section = passSection(passes[index].scope, plan) });
        }
        const auto groups = groupPassesByScope(scopes);
        if (groups.empty())
        {
            drawCenteredHint("No pass matches the filter");
            return;
        }
        if (!ImGui::BeginTable("##passes", 2, ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollY))
            return;
        ImGui::TableSetupColumn("Pass", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("GPU ms");
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableHeadersRow();

        // Under an ID of their own while filtered, so the groups are as they were once the filter is empty again
        const bool filtered = !filter().empty();
        ImGui::PushID(filtered ? "filtered" : "all");
        const TabularText tabular;
        // Dimmed where it rounds to nothing, so the passes that cost something stand out
        const auto milliseconds = [&](std::optional<double> ms) {
            const auto text = ms ? std::format("{:.2f}", *ms) : std::string{ "–" };
            ImGui::PushStyleColor(ImGuiCol_Text, text == "0.00" || !ms ? theme::textMuted : theme::text);
            tabular.item(text, true);
            ImGui::PopStyleColor();
        };
        const auto sum = [&](const PassGroup& group) {
            double total{ 0.0 };
            for (const auto index : group.passes)
                if (const auto time = times.find(passes[shown[index]].name); time != times.end())
                    total += time->second;
            return total;
        };
        // A group's row; 'note' says what is in it. Whether it is open: end it with TreePop.
        const auto groupRow = [&](const char* label, const std::string& note, double ms, bool open) {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            const bool opened = ImGui::TreeNodeEx(label, ImGuiTreeNodeFlags_SpanAllColumns | (open || filtered ? ImGuiTreeNodeFlags_DefaultOpen : ImGuiTreeNodeFlags_None));
            ImGui::SameLine();
            ImGui::TextDisabled("%s", note.c_str());
            ImGui::TableNextColumn();
            milliseconds(ms);
            return opened;
        };
        const auto passRows = [&](const PassGroup& group) {
            for (const auto index : group.passes)
            {
                const auto& pass = passes[shown[index]];
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::PushID(static_cast<int>(shown[index]));
                // Right of its group's label, which starts after the arrow
                const float indent = ImGui::GetTreeNodeToLabelSpacing();
                ImGui::Indent(indent);
                if (ImGui::Selectable(std::string{ nameIn(group.scope, pass.name) }.c_str(), pass.name == m_pass, ImGuiSelectableFlags_SpanAllColumns))
                    m_pass = pass.name;
                ImGui::Unindent(indent);
                ImGui::PopID();
                ImGui::TableNextColumn();
                const auto time = times.find(pass.name);
                milliseconds(time != times.end() ? std::optional{ time->second } : std::nullopt);
            }
        };
        const auto passCount = [](const PassGroup& group) { return std::format("{} {}", group.passes.size(), group.passes.size() == 1 ? "pass" : "passes"); };
        const auto scopeRow = [&](const PassGroup& group, const char* label, bool open) {
            if (!groupRow(label, passCount(group), sum(group), open))
                return;
            passRows(group);
            ImGui::TreePop();
        };
        for (auto section = groups.begin(); section != groups.end();)
        {
            const auto next = std::find_if(section, groups.end(), [&](const PassGroup& group) { return group.section != section->section; });
            const std::span views{ section, next };
            switch (section->section)
            {
            case PassSection::View:
                for (const auto& group : views)
                    scopeRow(group, group.scope.c_str(), &group == &views.front());
                break;
            case PassSection::Shared: scopeRow(views.front(), "Shared", false); break;
            case PassSection::Shadow:
            case PassSection::Preview:
            {
                const double total = std::ranges::fold_left(views, 0.0, [&](double ms, const PassGroup& group) { return ms + sum(group); });
                const char* label = section->section == PassSection::Shadow ? "Shadows" : "Previews";
                if (!groupRow(label, std::format("{} {}", views.size(), views.size() == 1 ? "view" : "views"), total, false))
                    break;
                for (const auto& group : views)
                    scopeRow(group, group.scope.c_str(), false);
                ImGui::TreePop();
                break;
            }
            }
            section = next;
        }
        ImGui::PopID();
        ImGui::EndTable();
    }

    // The selected pass: its name, scope and GPU time, its settings, and the resources it reads and writes.
    void drawPass(const render_graph::PassDescription& pass, const PassTimes& times, FrameContext& frame)
    {
        ImGui::TextUnformatted(std::string{ nameIn(pass.scope, pass.name) }.c_str());
        ImGui::SameLine();
        ImGui::TextDisabled("%s", pass.scope.empty() ? "Shared" : std::string{ pass.scope }.c_str());
        if (const auto time = times.find(pass.name); time != times.end())
        {
            ImGui::SameLine();
            ImGui::TextDisabled("·");
            ImGui::SameLine();
            const ImVec4 muted = ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
            ImGui::PushStyleColor(ImGuiCol_Text, muted);
            TabularText{}.item(std::format("{:.3f} ms", time->second));
            ImGui::PopStyleColor();
        }

        const auto settings = pass.pass->settings();
        if (settings)
        {
            ImGui::SeparatorText("Settings");
            drawSettings(*settings, frame);
        }
        const auto rows = resourceRows(frame.frameGraph.pool());
        drawAccesses("Reads", pass.reads, pass.scope, rows, frame);
        drawAccesses("Writes", pass.writes, pass.scope, rows, frame);
        if (!settings && pass.reads.empty() && pass.writes.empty())
            ImGui::TextDisabled("It has no settings and declares no resources.");
    }

    // A pass's settings, set on the object the pass reads (the engine's RenderSettings: one that the shown world's
    // views share, one that the asset editors' previews share, both kept across graph rebuilds): runtime tunables, not
    // scene data, so no undo entry.
    static void drawSettings(const render_graph::PassSettings& settings, FrameContext& frame)
    {
        const auto edit = [&](const PropertyRow& row, const reflect::Value& value, VectorElements, bool) {
            if (auto written = row.field->setter(settings.object, value); !written)
                log::warn("Cannot set {}.{}: {}", settings.type.name, row.field->name, describe(written.error()));
        };
        drawPropertyGrid(settings.type, settings.object, false, projectDatabase(frame.assets), edit);
    }

    // The resources 'handles' of a pass declared in 'scope', each once, by its name in the scope, with its format and
    // extent ('rows' has them). A click shows it in the Resources tab.
    void drawAccesses(const char* label, std::span<const render_graph::ResourceId> handles, std::string_view scope, std::span<const GraphResourceRow> rows, const FrameContext& frame)
    {
        if (handles.empty())
            return;
        ImGui::SeparatorText(label);
        if (!ImGui::BeginTable(label, 3, ImGuiTableFlags_SizingFixedFit))
            return;
        ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch);
        ImGui::TableSetupColumn("Format");
        ImGui::TableSetupColumn("Extent");
        const auto& declarations = frame.frameGraph.declarations();
        const TabularText tabular;
        std::vector<std::string> names;
        for (const auto handle : handles)
        {
            auto name = fullName(declarations, handle, scope);
            const auto row = std::ranges::find(rows, name, &GraphResourceRow::name);
            if (row == rows.end() || std::ranges::contains(names, name))
                continue;
            names.push_back(std::move(name));
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            if (resourceSelectable(*row, nameIn(scope, row->name), false))
            {
                select(*row, frame);
                showResource(row->name);
            }
            // A history texture's image of the last frame, which the pass may write anew in this one
            const auto* reference = std::get_if<render_graph::ResourceDeclarations::Reference>(&declarations.entries()[handle.index].info);
            if (reference && reference->previous)
            {
                ImGui::SameLine();
                ImGui::TextDisabled("previous frame");
            }
            ImGui::TableNextColumn();
            ImGui::TextDisabled("%s", row->format.empty() ? "Buffer" : row->format.c_str());
            ImGui::TableNextColumn();
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            tabular.item(extentText(*row), true);
            ImGui::PopStyleColor();
        }
        ImGui::EndTable();
    }

    // --- The resources ---

    void drawResources(FrameContext& frame)
    {
        const auto& pool = frame.frameGraph.pool();
        auto rows = resourceRows(pool);
        assert(graphResourcesSize(rows) == pool.totalMemorySize() && "The resource table's rows add up to what the frame graph holds");
        drawSplit(
            true, m_share,
            [&] { drawResourceList(rows, frame); },
            [&] {
                if (m_resource.empty())
                    drawCenteredHint("Select a resource to see its details; a texture is previewed here");
                else
                    drawResource(rows, frame);
            });
    }

    // A row's name after the icon of its kind, as the item that selects it, across the table's columns. Its tooltip is the
    // full name, which a narrow list cuts off.
    static auto resourceSelectable(const GraphResourceRow& row, std::string_view name, bool selected) -> bool
    {
        const char* icon = row.format.empty() ? theme::icons::buffer : theme::icons::texture;
        const bool clicked = ImGui::Selectable(std::format("{} {}", icon, name).c_str(), selected, ImGuiSelectableFlags_SpanAllColumns);
        ImGui::SetItemTooltip("%s", row.name.c_str());
        return clicked;
    }

    // Each resource the graph creates or imports that the filter lets through, once, sortable by any column (by size,
    // largest first, at first), and the total they take as the last row. Numbers in tabular digits; "–" where a resource
    // has no value.
    void drawResourceList(std::vector<GraphResourceRow>& rows, const FrameContext& frame)
    {
        std::vector<GraphResourceRow> shown;
        std::ranges::copy_if(rows, std::back_inserter(shown), [&](const GraphResourceRow& row) { return core::containsIgnoringCase(row.name, filter()); });
        if (shown.empty())
        {
            drawCenteredHint("No resource matches the filter");
            return;
        }

        // It scrolls under headers that stay, so the sort stays in reach
        const ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_Sortable | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollY;
        if (!ImGui::BeginTable("##resources", 4, flags))
            return;
        using Column = GraphResourceColumn;
        const auto setupColumn = [](const char* label, Column column, ImGuiTableColumnFlags columnFlags = ImGuiTableColumnFlags_None) {
            ImGui::TableSetupColumn(label, columnFlags, 0.0f, static_cast<ImGuiID>(column));
        };
        setupColumn("Name", Column::Name, ImGuiTableColumnFlags_WidthStretch);
        setupColumn("Format", Column::Format);
        setupColumn("Extent", Column::Extent, ImGuiTableColumnFlags_PreferSortDescending);
        setupColumn("Size", Column::Size, ImGuiTableColumnFlags_DefaultSort | ImGuiTableColumnFlags_PreferSortDescending);
        ImGui::TableSetupScrollFreeze(0, 1);
        ImGui::TableHeadersRow();

        // Sorted anew every frame: the rows are, and a resize may change their sizes
        if (const ImGuiTableSortSpecs* specs = ImGui::TableGetSortSpecs(); specs && specs->SpecsCount > 0)
        {
            const auto& spec = specs->Specs[0];
            sortGraphResources(shown, static_cast<Column>(spec.ColumnUserID), spec.SortDirection == ImGuiSortDirection_Descending);
        }

        const TabularText tabular;
        for (const auto& row : shown)
        {
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            // By its name: the rows are sorted anew every frame
            const bool selected = row.name == m_resource;
            if (resourceSelectable(row, row.name, selected))
                select(row, frame);
            if (selected && std::exchange(m_scrollToResource, false))
                ImGui::SetScrollHereY();
            ImGui::TableNextColumn();
            if (row.format.empty())
                ImGui::TextDisabled("Buffer");
            else
                ImGui::TextUnformatted(row.format.c_str());
            ImGui::TableNextColumn();
            tabular.item(row.extent ? extentText(row) : std::string{ "–" }, true);
            ImGui::TableNextColumn();
            tabular.item(row.size ? formatMegabytes(*row.size) : std::string{ "–" }, true);
        }

        // The total, in the header's colors so it reads apart from the rows
        ImGui::TableNextRow(ImGuiTableRowFlags_Headers);
        ImGui::TableSetBgColor(ImGuiTableBgTarget_RowBg0, ImGui::GetColorU32(ImGuiCol_TableHeaderBg));
        ImGui::TableNextColumn();
        ImGui::TextUnformatted(std::format("{} ({} {})", filter().empty() ? "Total" : "Total of these", shown.size(), shown.size() == 1 ? "resource" : "resources").c_str());
        ImGui::TableSetColumnIndex(static_cast<int>(Column::Size));
        tabular.item(formatMegabytes(graphResourcesSize(shown)), true);
        ImGui::EndTable();
    }

    // Whether the viewport's view can show the resource: a texture the graph creates, but for those of an asset editor's
    // preview and the preview's own image.
    static auto previewable(const GraphResourceRow& row, const FrameContext& frame) -> bool
    {
        return row.extent && row.name != previewImage() && !ofPreview(row.name, frame.views);
    }

    // Selects the resource, and previews it if it can be.
    void select(const GraphResourceRow& row, const FrameContext& frame)
    {
        m_resource = row.name;
        if (previewable(row, frame))
            m_preview.inspect(row.name);
        else
            m_preview.clear();
    }

    // Brings the resource 'name' into view, selected, in the Resources tab, whatever that was filtered by.
    void showResource(const std::string& name)
    {
        m_resource = name;
        m_scrollToResource = true;
        m_filters[static_cast<std::size_t>(Tab::Resources)].clear();
        m_frontTab = Tab::Resources;
    }

    // The selected resource: its name, what the list leaves out, and its preview.
    void drawResource(std::span<const GraphResourceRow> rows, FrameContext& frame)
    {
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(m_resource.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("Close"))
        {
            m_resource.clear();
            m_preview.clear(); // The graph keeps the pass until the rebuild at the next frame's start
            return;
        }

        const auto row = std::ranges::find(rows, m_resource, &GraphResourceRow::name);
        if (row != rows.end())
        {
            std::string facts = row->kind;
            const auto add = [&facts](std::string_view fact) { facts += std::format(" · {}", fact); };
            const auto counted = [](std::uint32_t count, std::string_view one) { return std::format("{} {}{}", count, one, count == 1 ? "" : "s"); };
            if (!row->format.empty())
                add(row->format);
            if (row->extent)
                add(extentText(*row));
            if (row->mips)
                add(counted(*row->mips, "mip"));
            if (row->layers)
                add(counted(*row->layers, "layer"));
            if (row->size)
                add(formatMegabytes(*row->size));
            if (row->lifetime == "Imported")
                add(row->lifetime);
            else
                add(std::format("{}: {}", row->extent ? "Lifetime" : "Copies", row->lifetime));
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
            ImGui::TextWrapped("%s", facts.c_str());
            ImGui::PopStyleColor();
        }

        if (m_preview.inspecting())
            drawPreview(frame);
        else if (row == rows.end())
            ImGui::TextDisabled("The frame graph no longer has it.");
        else if (!row->format.empty())
            ImGui::TextDisabled("Only the textures the viewport's frame graph creates can be previewed.");
    }

    // The previewed texture's mip, layer, channels and range, and the viewport's "Inspect" at the texture's aspect ratio in
    // the space left, with the texel under the cursor in a tooltip. Until the graph has the inspection, why not.
    void drawPreview(FrameContext& frame)
    {
        auto& inspection = m_preview.inspection();
        const auto& declarations = frame.frameGraph.declarations();
        const auto source = declarations.find(inspection.name);
        // The editor renders no view while the viewport is closed, so no graph declares the inspection
        if (frame.views.empty())
        {
            ImGui::TextDisabled("Open the viewport to preview it.");
            return;
        }
        const auto image = declarations.find(previewImage());
        switch (m_preview.state())
        {
        case TexturePreview::State::None: return;
        case TexturePreview::State::Pending:
            ImGui::TextDisabled("The frame graph is rebuilt for it at the next frame.");
            return;
        case TexturePreview::State::Missing:
            ImGui::TextDisabled("The viewport's frame graph has no texture of this name.");
            return;
        case TexturePreview::State::Uninspectable:
            ImGui::TextDisabled("Its format, %s, can't be previewed.", source ? std::string{ rhi::formatName(frame.frameGraph.pool().format(*source)) }.c_str() : "unknown");
            return;
        case TexturePreview::State::Shown: break;
        }
        if (!source || !image)
        {
            ImGui::TextDisabled("The frame graph is rebuilt for it at the next frame.");
            return;
        }

        const auto& pool = frame.frameGraph.pool();
        const auto format = pool.format(*source);
        const auto& texture = pool.device().get(pool.texture(*source).image);
        const rhi::Extent2D extent{ texture.extent().x, texture.extent().y };
        const std::uint32_t mips = texture.mipLevels();
        const std::uint32_t layers = texture.arrayLayers();

        inspection.mip = std::min(inspection.mip, mips - 1);
        inspection.layer = std::min(inspection.layer, layers - 1);
        const float slider = ImGui::GetFontSize() * 8.0f;
        if (mips > 1)
        {
            int mip = static_cast<int>(inspection.mip);
            ImGui::SetNextItemWidth(slider);
            if (ImGui::SliderInt("Mip", &mip, 0, static_cast<int>(mips) - 1))
                inspection.mip = static_cast<std::uint32_t>(std::clamp(mip, 0, static_cast<int>(mips) - 1));
            ImGui::SameLine();
        }
        if (pool.isArray(*source) && layers > 1)
        {
            int layer = static_cast<int>(inspection.layer);
            ImGui::SetNextItemWidth(slider);
            if (ImGui::SliderInt("Layer", &layer, 0, static_cast<int>(layers) - 1))
                inspection.layer = static_cast<std::uint32_t>(std::clamp(layer, 0, static_cast<int>(layers) - 1));
            ImGui::SameLine();
        }
        // A channel the format lacks reads as 0 (alpha as 1): its toggle is off
        const auto has = formatChannels(format);
        using Channels = render_passes::InspectChannels;
        for (const auto& [label, channel] : { std::pair{ "R", Channels::Red }, std::pair{ "G", Channels::Green }, std::pair{ "B", Channels::Blue }, std::pair{ "A", Channels::Alpha } })
        {
            bool on = core::hasFlag(inspection.channels, channel);
            ImGui::BeginDisabled(!core::hasFlag(has, channel));
            if (ImGui::Checkbox(label, &on))
                inspection.channels = on ? inspection.channels | channel : inspection.channels & ~channel;
            ImGui::EndDisabled();
            ImGui::SameLine();
        }
        ImGui::SetNextItemWidth(slider * 1.5f);
        ImGui::DragFloatRange2("Range", &inspection.rangeMin, &inspection.rangeMax, 0.001f, 0.0f, 0.0f, "%.3f", "%.3f");
        ImGui::SameLine();
        if (ImGui::SmallButton("Reset"))
            resetInspection(inspection, format);

        // The whole texture at its aspect ratio, as large as the space left allows, but at least eight lines tall: in a
        // short drawer the panel scrolls to it
        const ImVec2 space = ImGui::GetContentRegionAvail();
        const float aspect = static_cast<float>(extent.x) / static_cast<float>(std::max(extent.y, 1u));
        const float height = std::max(space.y, ImGui::GetTextLineHeightWithSpacing() * 8.0f);
        const float width = std::max(std::min(space.x, height * aspect), 1.0f);
        const ImVec2 size{ width, std::max(width / aspect, 1.0f) };
        const auto shown = frame.presentation.uiTexture(pool.texture(*image).view);
        if (!shown)
            return;
        ImGui::Image(ImTextureRef{ shown }, size);
        if (ImGui::IsItemVisible())
            m_preview.markShown();
        if (ImGui::IsItemHovered())
        {
            const ImVec2 min = ImGui::GetItemRectMin();
            const ImVec2 mouse = ImGui::GetIO().MousePos;
            const auto mipSize = mipExtent(extent, inspection.mip);
            const auto texel = texelAt((mouse.x - min.x) / size.x, (mouse.y - min.y) / size.y, mipSize);
            ImGui::SetTooltip("Texel %u, %u of mip %u (%u × %u)", texel[0], texel[1], inspection.mip, mipSize.x, mipSize.y);
        }
    }

    TexturePreview& m_preview;
    Tab m_tab{ Tab::Passes };
    std::optional<Tab> m_frontTab;        // Brought to the front at the next frame
    std::array<std::string, 2> m_filters; // By Tab
    std::string m_pass;                   // The selected pass's full name
    std::string m_resource;               // The selected resource's full name: the inspected texture's while there is one
    bool m_scrollToResource{ false };     // Once its row is drawn
    float m_share{ 0.42f };               // The lists' share of the panel's width
};
}

auto makeRendererPanel(TexturePreview& preview) -> std::unique_ptr<Panel>
{
    return std::make_unique<RendererPanel>(preview);
}
}
