module;

#include <cfloat>

#include <imgui.h>
#include <imgui_internal.h>

#include "aegis/editor/theme.h"

module aegis.editor;
import std;
import aegis.assets;
import aegis.world;
import :palette;
import :panel;
import :theme;
import :widgets;

namespace aegis::editor
{
namespace
{
constexpr const char* popupId = "##CommandPalette";
constexpr const char* queryHint = "Search actions and panels (>), entities (@), assets (#), scenes (:)";
// The palette's own action, which it doesn't list.
constexpr std::string_view paletteAction = "view.palette";
// The palette's width, its distance below the top of the main viewport's work area and its gap to the window's sides, in
// pixels at 100%; how many rows show before the list scrolls.
constexpr float paletteWidth = 600.0f;
constexpr float paletteTop = 48.0f;
constexpr float paletteMargin = 16.0f;
constexpr std::size_t visibleRows = 12;

// A part's name: its key without the type prefix ("Helmet/0" for "StaticMesh/Helmet/0").
auto partName(std::string_view key, std::string_view type) -> std::string_view
{
    if (key.starts_with(type) && key.size() > type.size() && key[type.size()] == '/')
        key.remove_prefix(type.size() + 1);
    return key;
}

// What an asset's entry matches and shows: its file's path, and a part's name after it.
auto assetText(const assets::AssetEntry& entry) -> std::string
{
    return entry.key.empty() ? entry.path : std::format("{} › {}", entry.path, partName(entry.key, entry.type));
}

// 'text' cut to 'width' with an ellipsis, measured in the current font.
auto fitted(std::string_view text, float width) -> std::string
{
    const auto measure = [](std::string_view part) { return ImGui::CalcTextSize(part.data(), part.data() + part.size()).x; };
    if (measure(text) <= width)
        return std::string{ text };
    constexpr std::string_view ellipsis = "...";
    std::size_t length = text.size();
    while (length > 0 && measure(text.substr(0, length)) + measure(ellipsis) > width)
        --length;
    // Not inside a UTF-8 sequence
    while (length > 0 && (static_cast<unsigned char>(text[length]) & 0xC0) == 0x80)
        --length;
    return std::format("{}{}", text.substr(0, length), ellipsis);
}
}

CommandPalette::CommandPalette(EditorContext& editor, ActionRegistry& actions, Workspace& workspace, std::function<void(std::uint64_t scene)> openScene) :
    m_editor{ editor },
    m_actions{ actions },
    m_workspace{ workspace },
    m_openScene{ std::move(openScene) }
{
}

void CommandPalette::open(std::string_view query)
{
    m_openRequest = std::string{ query };
}

void CommandPalette::setRecentFile(std::filesystem::path file)
{
    m_recentFile = std::move(file);
    m_recent = {};
    if (m_recentFile.empty())
        return;
    if (auto loaded = loadRecentPicks(m_recentFile))
        m_recent = std::move(*loaded);
    else
        log::warn("The command palette's recent picks are reset: {}", describe(loaded.error()));
}

void CommandPalette::saveRecent()
{
    if (m_recentFile.empty())
        return;
    if (const auto saved = saveRecentPicks(m_recent, m_recentFile); !saved)
        log::warn("The command palette's recent picks are not saved: {}", describe(saved.error()));
}

void CommandPalette::refresh(FrameContext& frame)
{
    m_entries.clear();
    m_looks.clear();
    m_targets.clear();
    const auto add = [this](PaletteKind kind, std::string key, std::string text, RowLook look, std::uint64_t target = 0) {
        m_entries.push_back({ .pick = { .kind = kind, .key = std::move(key) }, .text = std::move(text) });
        m_looks.push_back(std::move(look));
        m_targets.push_back(target);
    };
    const ImU32 muted = theme::packed(theme::textMuted);

    for (const auto& action : m_actions.actions())
    {
        if (action.id == paletteAction)
            continue;
        add(PaletteKind::Action,
            action.id,
            action.label,
            { .icon = action.icon ? action.icon : theme::icons::command,
                .iconColor = muted,
                .trailing = m_actions.shortcut(action.id),
                .enabled = !action.enabled || action.enabled() });
    }
    for (const auto& panel : m_workspace.panels())
    {
        // A drawer panel's toggle action, and the action that opens a dialog, are listed already
        if (panel->menu() == Menu::None || !panel->toggleAction().empty())
            continue;
        add(PaletteKind::Panel, std::string{ panel->name() }, std::string{ panel->title() }, { .icon = panel->icon() ? panel->icon() : theme::icons::panel, .iconColor = muted });
    }
    if (auto* world = m_editor.world())
    {
        auto& registry = world->registry();
        for (const auto handle : registry.view<StableId>())
        {
            const world::Entity entity{ handle };
            const auto id = registry.get<StableId>(entity).value;
            const auto kind = entityKind(registry, entity);
            add(PaletteKind::Entity,
                std::to_string(id),
                registry.has<Name>(entity) ? registry.get<Name>(entity).name : std::string{ "Entity" },
                { .icon = entityIcon(kind), .iconColor = entityIconColor(kind) },
                id);
        }
    }
    const auto& database = projectDatabase(frame.assets);
    for (const auto& entry : database.entries())
    {
        const auto kind = assetKind(entry.type, entry.path);
        add(PaletteKind::Asset, std::to_string(entry.id.value), assetText(entry), { .icon = assetIcon(kind), .iconColor = assetIconColor(kind), .trailing = "Reveal" }, entry.id.value);
        // The project's scene files, not the engine content's; a model file's main asset is a scene too, but not one to edit
        if (kind == AssetKind::Scene && !database.roots()[entry.root].readOnly)
            add(PaletteKind::Scene, entry.path, entry.path, { .icon = theme::icons::scene, .iconColor = theme::packed(theme::sceneIcon), .trailing = "Open" }, entry.id.value);
    }

    m_rows = rankPalette(m_entries, m_query, m_recent.picks);
    m_selected = 0;
    m_scrollToSelected = true;
}

void CommandPalette::draw(FrameContext& frame)
{
    // A picked panel's window, drawn since it was opened
    if (!m_focusWindow.empty())
        ImGui::SetWindowFocus(std::exchange(m_focusWindow, {}).c_str());
    if (m_openRequest)
    {
        m_query = *std::exchange(m_openRequest, std::nullopt);
        refresh(frame);
        ImGui::OpenPopup(popupId);
        m_focusField = true;
    }

    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    const float scale = theme::scale();
    const float width = std::min(paletteWidth * scale, viewport->WorkSize.x - 2.0f * paletteMargin * scale);
    ImGui::SetNextWindowPos(ImVec2{ viewport->WorkPos.x + viewport->WorkSize.x * 0.5f, viewport->WorkPos.y + paletteTop * scale }, ImGuiCond_Always, ImVec2{ 0.5f, 0.0f });
    ImGui::SetNextWindowSize(ImVec2{ width, 0.0f }); // Its height fits the list
    if (!ImGui::BeginPopup(popupId, ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoSavedSettings))
        return;

    // The arrow keys move the selection, not the keyboard focus: the palette owns them, so ImGui's keyboard navigation
    // (which reads only keys nobody owns) leaves them alone
    const ImGuiID arrowsOwner = ImGui::GetID("##arrows");
    ImGui::SetKeyOwner(ImGuiKey_UpArrow, arrowsOwner);
    ImGui::SetKeyOwner(ImGuiKey_DownArrow, arrowsOwner);
    if (std::exchange(m_focusField, false))
        ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (searchField("##query", queryHint, m_query))
        refresh(frame);
    // The field takes the keyboard with its text selected: put the cursor after a typed prefix instead
    if (ImGui::IsItemActivated())
    {
        if (auto* state = ImGui::GetInputTextState(ImGui::GetItemID()))
            state->ReloadUserBufAndMoveToEnd();
    }

    const bool down = ImGui::IsKeyPressed(ImGuiKey_DownArrow, ImGuiInputFlags_Repeat, arrowsOwner);
    const bool up = ImGui::IsKeyPressed(ImGuiKey_UpArrow, ImGuiInputFlags_Repeat, arrowsOwner);
    if (down && m_selected + 1 < m_rows.size())
        ++m_selected;
    if (up && m_selected > 0)
        --m_selected;
    m_scrollToSelected = m_scrollToSelected || down || up;

    std::optional<std::size_t> chosen = drawRows();
    const bool enter = ImGui::IsKeyPressed(ImGuiKey_Enter) || ImGui::IsKeyPressed(ImGuiKey_KeypadEnter);
    if (!chosen && !m_rows.empty() && enter)
        chosen = m_selected;
    if (chosen && pick(m_rows[*chosen], frame))
        ImGui::CloseCurrentPopup();
    else if (ImGui::IsKeyPressed(ImGuiKey_Escape))
        ImGui::CloseCurrentPopup();
    else if (chosen || enter)
        m_focusField = true; // Enter, or a click on a row, that picked nothing took the keyboard from the field
    ImGui::EndPopup();
}

auto CommandPalette::drawRows() -> std::optional<std::size_t>
{
    const ImGuiStyle& style = ImGui::GetStyle();
    if (m_rows.empty())
    {
        const auto query = parsePaletteQuery(m_query);
        ImGui::TextDisabled("%s", !query.source && query.text.empty() ? "No recent picks: type to search" : "Nothing matches");
        return std::nullopt;
    }

    const float rowHeight = ImGui::GetFrameHeight();
    const float listHeight = static_cast<float>(std::min(m_rows.size(), visibleRows)) * (rowHeight + style.ItemSpacing.y) - style.ItemSpacing.y;
    std::optional<std::size_t> clicked;
    if (ImGui::BeginChild("##rows", ImVec2{ 0.0f, listHeight }))
    {
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        const float padding = style.FramePadding.x;
        const float iconWidth = ImGui::GetFontSize() * 1.25f;
        for (std::size_t row = 0; row < m_rows.size(); ++row)
        {
            const auto index = m_rows[row];
            const auto& entry = m_entries[index];
            const auto& look = m_looks[index];
            const bool selected = row == m_selected;
            ImGui::PushID(static_cast<int>(row));
            if (ImGui::Selectable("##row", selected, ImGuiSelectableFlags_None, ImVec2{ 0.0f, rowHeight }))
                clicked = row;
            if (selected && m_scrollToSelected)
                ImGui::SetScrollHereY();
            ImGui::PopID();

            const ImVec2 min = ImGui::GetItemRectMin();
            const ImVec2 max = ImGui::GetItemRectMax();
            const float textY = min.y + std::round((rowHeight - ImGui::GetFontSize()) * 0.5f);
            const ImU32 textColor = theme::packed(look.enabled ? theme::text : theme::textDisabled);
            drawList->AddText(ImVec2{ min.x + padding, textY }, look.enabled ? look.iconColor : textColor, look.icon);

            float right = max.x - padding;
            if (!look.trailing.empty())
            {
                right -= ImGui::CalcTextSize(look.trailing.c_str()).x;
                drawList->AddText(ImVec2{ right, textY }, theme::packed(look.enabled ? theme::mutedText(selected) : theme::textDisabled), look.trailing.c_str());
                right -= style.ItemSpacing.x * 2.0f;
            }
            const float left = min.x + padding + iconWidth;
            const auto text = fitted(entry.text, right - left);
            drawList->AddText(ImVec2{ left, textY }, textColor, text.c_str());
        }
        m_scrollToSelected = false;
    }
    ImGui::EndChild();
    return clicked;
}

auto CommandPalette::pick(std::size_t index, FrameContext& frame) -> bool
{
    const auto& entry = m_entries[index];
    const auto& key = entry.pick.key;
    switch (entry.pick.kind)
    {
    case PaletteKind::Action:
    {
        const auto* action = m_actions.find(key);
        if (!action || (action->enabled && !action->enabled()))
            return false;
        break;
    }
    case PaletteKind::Panel:
    {
        const Panel* panel = m_workspace.find(key);
        if (!panel)
            return false;
        if (panel->placement() == Placement::Drawer)
        {
            m_workspace.showDrawer(key);
            break;
        }
        m_workspace.reveal(key);
        m_focusWindow = windowName(panel->title()); // Once its window is drawn
        break;
    }
    case PaletteKind::Entity:
    {
        // While playing, the play world's: the world the panels show
        auto* world = m_editor.world();
        const auto entity = world ? world->registry().find(StableId{ m_targets[index] }) : world::Entity{};
        if (!entity)
            return false;
        m_editor.select(entity);
        m_editor.requestFocus();
        break;
    }
    case PaletteKind::Asset:
        m_editor.requestReveal(m_targets[index]);
        break;
    case PaletteKind::Scene:
        m_openScene(m_targets[index]);
        break;
    }
    m_recent.add(entry.pick);
    saveRecent();
    // Last: an action may open the palette again (File > Open...)
    if (entry.pick.kind == PaletteKind::Action)
        m_actions.run(key, frame);
    return true;
}
}
