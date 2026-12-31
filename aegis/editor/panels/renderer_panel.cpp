module;

#include <cassert>
#include <imgui.h>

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

// The renderer's extent, then a tab of the frame graph's resources with their sizes, where a click on a texture previews
// it below the table (TexturePreview), and one of its passes (with their settings) grouped by scope.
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
            drawResources(frame);
            if (m_preview.inspecting())
                drawPreview(frame);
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
    // the total the graph holds as the last row. Numbers in tabular digits; "–" where a resource has no value. A click on
    // a texture the graph creates, but for those of an asset editor's preview, previews it; the one previewed is highlighted.
    void drawResources(FrameContext& frame)
    {
        const auto& pool = frame.frameGraph.pool();
        auto rows = resourceRows(pool);
        const auto total = graphResourcesSize(rows);
        assert(total == pool.totalMemorySize() && "The resource table's rows add up to what the frame graph holds");
        // The preview's own image is no texture to preview
        const auto inspect = previewImage();

        // It scrolls in the panel's height left (at least ten lines; with a preview below, a third of it, at least five
        // lines) under headers that stay, so the sort stays in reach
        const ImGuiTableFlags flags = ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_BordersOuterH | ImGuiTableFlags_RowBg | ImGuiTableFlags_Sortable | ImGuiTableFlags_SizingFixedFit | ImGuiTableFlags_ScrollY;
        const float line = ImGui::GetTextLineHeightWithSpacing();
        const float available = ImGui::GetContentRegionAvail().y;
        const float height = m_preview.inspecting() ? std::max(available / 3.0f, line * 5.0f) : std::max(available, line * 10.0f);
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
            // A created texture, by its name: the rows are sorted anew every frame
            if (row.extent && row.name != inspect && !ofPreview(row.name, frame.views))
            {
                const bool selected = row.name == m_preview.inspection().name;
                if (ImGui::Selectable(row.name.c_str(), selected, ImGuiSelectableFlags_SpanAllColumns))
                    m_preview.inspect(row.name);
            }
            else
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

    // The previewed texture: its name, format and extent, Close, then its mip, layer, channels and range, and the
    // viewport's "Inspect" at the texture's aspect ratio in the space left, with the texel under the cursor in a tooltip.
    // Until the graph has the inspection, why not.
    void drawPreview(FrameContext& frame)
    {
        auto& inspection = m_preview.inspection();
        ImGui::SeparatorText("Preview");
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(inspection.name.c_str());
        ImGui::SameLine();
        if (ImGui::SmallButton("Close"))
        {
            m_preview.clear(); // The graph keeps the pass until the rebuild at the next frame's start
            return;
        }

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
        ImGui::SameLine();
        ImGui::TextDisabled("%s, %u × %u", std::string{ rhi::formatName(format) }.c_str(), extent.x, extent.y);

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
};
}

auto makeRendererPanel(TexturePreview& preview) -> std::unique_ptr<Panel>
{
    return std::make_unique<RendererPanel>(preview);
}
}
