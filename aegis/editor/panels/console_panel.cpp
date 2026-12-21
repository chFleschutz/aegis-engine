module;

#include <imgui.h>
#include <imgui_stdlib.h>

#include "aegis/editor/theme.h"

module aegis.editor;
import std;
import aegis.asset_library;
import aegis.assets;
import aegis.core;
import aegis.world;
import :panels;
import :theme;
import :widgets;

namespace aegis::editor
{
namespace
{
auto levelColor(log::Level level) -> ImVec4
{
    switch (level)
    {
    case log::Level::Info:
        return theme::textDim;
    case log::Level::Warn:
        return theme::warning;
    case log::Level::Error:
    case log::Level::Fatal:
        return theme::error;
    }
    std::unreachable();
}

// The main asset whose source file is 'path': relative to one of the database's roots (as AssetEntry::path), or absolute.
auto sourceAsset(const assets::AssetDatabase& database, std::string_view path) -> std::optional<assets::AssetId>
{
    const auto file = std::filesystem::path{ path }.lexically_normal();
    const auto& roots = database.roots();
    for (std::size_t root = 0; root < roots.size(); ++root)
    {
        auto relative = file;
        if (file.is_absolute())
        {
            relative = file.lexically_relative(roots[root].path.lexically_normal());
            if (relative.empty() || *relative.begin() == "..")
                continue;
        }
        if (const auto id = database.find(root, relative.generic_string()))
            return id;
    }
    return std::nullopt;
}

// What a line's tooltip says about its subject: the entity's name or the asset's file, and what a double click does.
auto describeSubject(const EditorContext& editor, const assets::AssetDatabase& database, const log::Subject& subject) -> std::string
{
    switch (subject.kind)
    {
    case log::Subject::Kind::None:
        return {};
    case log::Subject::Kind::Entity:
    {
        auto* world = editor.world();
        const auto entity = world ? world->registry().find(StableId{ subject.id }) : world::Entity{};
        if (!entity)
            return std::format("Entity {:016x}, not in this world", subject.id);
        const auto& registry = world->registry();
        const auto name = registry.has<Name>(entity) ? std::string_view{ registry.get<Name>(entity).name } : std::string_view{ "Entity" };
        return std::format("Entity '{}'\nDouble-click to select it", name);
    }
    case log::Subject::Kind::Asset:
    {
        const auto* entry = database.find(assets::AssetId{ subject.id });
        if (!entry)
            return std::format("Asset {}, not in the project", assets::AssetId{ subject.id });
        const auto key = entry->key.empty() ? std::string{} : std::format(" ({})", entry->key);
        return std::format("{} '{}'{}\nDouble-click to show it in Content", entry->type, entry->path, key);
    }
    case log::Subject::Kind::Path:
        if (!sourceAsset(database, subject.path))
            return std::format("File '{}', no asset's source", subject.path);
        return std::format("File '{}'\nDouble-click to show its asset in Content", subject.path);
    }
    std::unreachable();
}

// Selects and frames the entity a subject names in the world the panels show (while playing, the play world, which
// keeps the StableIds), or reveals its asset in the Content panel. Nothing when the subject names nothing there.
void goToSubject(EditorContext& editor, const assets::AssetDatabase& database, const log::Subject& subject)
{
    switch (subject.kind)
    {
    case log::Subject::Kind::None:
        return;
    case log::Subject::Kind::Entity:
    {
        auto* world = editor.world();
        const auto entity = world ? world->registry().find(StableId{ subject.id }) : world::Entity{};
        if (!entity)
            return;
        editor.select(entity);
        editor.requestFocus();
        return;
    }
    case log::Subject::Kind::Asset:
        if (database.find(assets::AssetId{ subject.id }))
            editor.requestReveal(subject.id);
        return;
    case log::Subject::Kind::Path:
        if (const auto asset = sourceAsset(database, subject.path))
            editor.requestReveal(asset->value);
        return;
    }
}

// The mark after a line that links to its subject, in the UI font (the console's monospace font has no icons).
void drawSubjectMark()
{
    ImGui::SameLine();
    ImGui::PushFont(theme::fonts().ui, 0.0f);
    ImGui::PushStyleColor(ImGuiCol_Text, theme::textDim);
    ImGui::TextUnformatted(theme::icons::subject);
    ImGui::PopStyleColor();
    ImGui::PopFont();
}

// A button showing whether 'on' is set, which flips it. A '###id' in 'label' keeps the ID while the text changes.
void toggleButton(const std::string& label, bool& on)
{
    const theme::AccentFillScope fill{ on };
    if (ImGui::Button(label.c_str()))
        on = !on;
}

// The mark after a line whose message has 'more' lines than the row shows ("+2 lines").
void drawMoreLines(std::size_t more)
{
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Text, theme::textMuted);
    ImGui::TextUnformatted(std::format("+{} {}", more, more == 1 ? "line" : "lines").c_str());
    ImGui::PopStyleColor();
}

// The repeat count ("x25") after a line that stands for 'repeats' messages (Collapse).
void drawRepeats(std::size_t repeats)
{
    const auto label = std::format("\u00D7{}", repeats);
    const float padding = 4.0f * theme::scale();
    ImGui::SameLine();
    const ImVec2 position = ImGui::GetCursorScreenPos();
    const ImVec2 size = ImGui::CalcTextSize(label.c_str());
    ImGui::GetWindowDrawList()->AddRectFilled(position, ImVec2{ position.x + size.x + 2.0f * padding, position.y + size.y }, theme::packed(theme::bgFrameActive), size.y * 0.5f);
    ImGui::SetCursorScreenPos(ImVec2{ position.x + padding, position.y });
    ImGui::TextUnformatted(label.c_str());
}

// The log lines of the editor (EditorContext::console) with level toggles and their counts, Collapse, a search, Clear
// and Copy. A message with line breaks takes one row: its first line and how many follow, the whole message in its
// tooltip (Copy keeps it whole). A line about a subject (log::SubjectScope) is marked, names it in its tooltip and goes
// to it on a double click: an entity is selected and framed, an asset (or the asset of a file) shown in the Content
// panel. A right click on a line opens its menu: Copy, Copy All (the lines shown, as the Copy button) and Go to Subject.
class ConsolePanel final : public Panel
{
public:
    ConsolePanel() { setOpen(true); }

    [[nodiscard]] auto name() const -> std::string_view override { return panels::console; }
    [[nodiscard]] auto icon() const -> const char* override { return theme::icons::console; }
    [[nodiscard]] auto placement() const -> Placement override { return Placement::Drawer; }
    [[nodiscard]] auto toggleAction() const -> std::string_view override { return "view.console"; }
    [[nodiscard]] auto statusButton() const -> bool override { return true; }

    // The warning and the error count while there are any
    [[nodiscard]] auto statusBadges(const EditorContext& editor) const -> std::vector<StatusBadge> override
    {
        const auto counts = editor.console().counts();
        std::vector<StatusBadge> badges;
        if (counts.warnings > 0)
            badges.push_back({ .icon = theme::icons::warning, .count = counts.warnings, .level = log::Level::Warn });
        if (counts.errors > 0)
            badges.push_back({ .icon = theme::icons::error, .count = counts.errors, .level = log::Level::Error });
        return badges;
    }

    // The last problem
    [[nodiscard]] auto statusTooltip(const EditorContext& editor) const -> std::string override
    {
        const auto problem = editor.console().lastProblem();
        return problem ? std::format("{}: {}", log::levelName(problem->level), problem->message) : std::string{};
    }

    void draw(EditorContext& editor, FrameContext& frame) override
    {
        auto& console = editor.console();
        const auto counts = console.counts();
        toggleButton(std::format("Info {}###info", counts.info), m_filter.info);
        ImGui::SameLine();
        toggleButton(std::format("Warn {}###warn", counts.warnings), m_filter.warn);
        ImGui::SameLine();
        toggleButton(std::format("Error {}###error", counts.errors), m_filter.error);
        ImGui::SameLine();
        toggleButton("Collapse", m_filter.collapse);
        ImGui::SetItemTooltip("Merges repeated messages, also those that differ only in their numbers");
        ImGui::SameLine();
        if (ImGui::Button("Clear"))
            console.clear();
        ImGui::SameLine();
        if (ImGui::Button("Copy"))
            ImGui::SetClipboardText(console.text(m_filter).c_str());
        ImGui::SameLine();
        ImGui::SetNextItemWidth(fillWidth());
        searchField("##search", "Search", m_filter.search);

        ImGui::Separator();
        if (ImGui::BeginChild("Lines", ImVec2{ 0.0f, 0.0f }, ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar))
        {
            const bool atBottom = ImGui::GetScrollY() >= ImGui::GetScrollMaxY() - 1.0f;
            const theme::MonospaceScope mono;
            refilter(console);
            ImGuiListClipper clipper; // Only the lines in view are drawn
            clipper.Begin(static_cast<int>(m_lines.size()));
            while (clipper.Step())
            {
                for (int line = clipper.DisplayStart; line < clipper.DisplayEnd; ++line)
                {
                    const auto& entry = m_lines[static_cast<std::size_t>(line)];
                    // One text line per row, as the clipper takes every row to be as high as the first: the rest of
                    // a message with line breaks goes into the tooltip
                    const auto shown = firstLine(entry.message);
                    ImGui::PushStyleColor(ImGuiCol_Text, levelColor(entry.level));
                    ImGui::TextUnformatted(std::format("[{}] {}", log::levelName(entry.level), shown.text).c_str());
                    ImGui::PopStyleColor();
                    bool hovered = ImGui::IsItemHovered();
                    if (shown.more > 0)
                    {
                        drawMoreLines(shown.more);
                        hovered = hovered || ImGui::IsItemHovered();
                    }
                    if (entry.repeats > 1)
                        drawRepeats(entry.repeats);
                    if (entry.subject)
                    {
                        drawSubjectMark();
                        hovered = hovered || ImGui::IsItemHovered();
                    }
                    if (hovered && (shown.more > 0 || entry.subject))
                    {
                        std::string tooltip = shown.more > 0 ? entry.message : std::string{};
                        if (tooltip.ends_with('\n')) // The one break that ends the message, as firstLine counts it
                            tooltip.pop_back();
                        if (tooltip.ends_with('\r'))
                            tooltip.pop_back();
                        if (entry.subject)
                        {
                            const auto& database = projectDatabase(frame.assets);
                            tooltip += std::format("{}{}", tooltip.empty() ? "" : "\n\n", describeSubject(editor, database, entry.subject));
                            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
                                goToSubject(editor, database, entry.subject);
                        }
                        ImGui::SetTooltip("%s", tooltip.c_str());
                    }
                    if (hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right))
                    {
                        m_menuLine = entry;
                        ImGui::OpenPopup("LineMenu");
                    }
                }
            }
            drawLineMenu(editor, frame);
            if (atBottom) // Follows new lines until the user scrolls up
                ImGui::SetScrollHereY(1.0f);
        }
        ImGui::EndChild();
    }

private:
    // The menu of the line right-clicked last (m_menuLine): a copy of its entry, so it outlives a refilter or a clear.
    void drawLineMenu(EditorContext& editor, FrameContext& frame)
    {
        if (!ImGui::BeginPopup("LineMenu"))
            return;
        // The menu's text in the UI font, not the lines' monospace one
        ImGui::PushFont(theme::fonts().ui, 0.0f);
        if (ImGui::MenuItem("Copy"))
            ImGui::SetClipboardText(lineText(m_menuLine).c_str());
        if (ImGui::MenuItem("Copy All"))
            ImGui::SetClipboardText(editor.console().text(m_filter).c_str());
        ImGui::SetItemTooltip("The lines the filter shows");
        if (ImGui::MenuItem("Go to Subject", nullptr, false, static_cast<bool>(m_menuLine.subject)))
            goToSubject(editor, projectDatabase(frame.assets), m_menuLine.subject);
        ImGui::PopFont();
        ImGui::EndPopup();
    }

    // Keeps the lines the filter shows until entries arrive or the filter changes.
    void refilter(const ConsoleBuffer& console)
    {
        const auto revision = console.revision(); // Before the entries: one that arrives in between refilters next frame
        if (m_linesRevision == revision && m_linesFilter == m_filter)
            return;
        m_lines = console.entries(m_filter);
        m_linesRevision = revision;
        m_linesFilter = m_filter;
    }

    ConsoleFilter m_filter;
    ConsoleEntry m_menuLine;                      // The line the open context menu is for
    std::vector<ConsoleEntry> m_lines;            // The entries m_linesFilter shows, at m_linesRevision
    std::optional<std::uint64_t> m_linesRevision; // None until the first filtering
    ConsoleFilter m_linesFilter;
};
}

auto makeConsolePanel() -> std::unique_ptr<Panel>
{
    return std::make_unique<ConsolePanel>();
}
}
