module;

#include <imgui.h>

#include "aegis/editor/theme.h"

module aegis.editor;
import std;
import aegis.reflect;
import aegis.ui;
import :panels;
import :theme;
import :widgets;

namespace aegis::editor
{
namespace
{
// A control of the open document as a row: its place in the tree, top to bottom.
struct ControlRow
{
    ui::Control* control;
    int depth;
};

void addRows(ui::Control& control, int depth, std::vector<ControlRow>& rows)
{
    rows.push_back({ .control = &control, .depth = depth });
    for (const auto& child : control.children())
        addRows(*child, depth + 1, rows);
}

// The controls of the rows from 'from' to 'to', in that order, so 'to' is last (the active one); 'to' alone if 'from' is
// not a row.
auto rangeOf(std::span<const ControlRow> rows, ui::ControlId from, ui::ControlId to) -> std::vector<ui::ControlId>
{
    const auto indexOf = [&rows](ui::ControlId id) {
        return std::ranges::find_if(rows, [id](const ControlRow& row) { return row.control->id() == id; }) - rows.begin();
    };
    const auto first = indexOf(from);
    const auto last = indexOf(to);
    if (first == std::ssize(rows) || last == std::ssize(rows))
        return { to };
    std::vector<ui::ControlId> range;
    const auto step = first <= last ? 1 : -1;
    for (auto index = first;; index += step)
    {
        range.push_back(rows[static_cast<std::size_t>(index)].control->id());
        if (index == last)
            break;
    }
    return range;
}

// The document's file name, with a '*' while it has unsaved changes.
auto documentLabel(const EditedUiDocument& document, const reflect::TypeRegistry& types) -> std::string
{
    return std::format("{}{}", document.fileName(), document.dirty(types) ? "*" : "");
}

// The open UI documents: a picker of them, each with a '*' while it has unsaved changes, and the controls of the one it
// shows as rows, indented by their depth, with an icon by their type and their name. A click selects a control, Ctrl+click
// toggles it and Shift+click selects the rows from the active one to it (EditorContext::controlSelection), which the
// inspector then shows. The rows change only the selection: the documents' structure is edited elsewhere.
class UiDocumentPanel final : public Panel
{
public:
    [[nodiscard]] auto name() const -> std::string_view override { return panels::uiDocument; }
    [[nodiscard]] auto icon() const -> const char* override { return theme::icons::uiDocument; }
    [[nodiscard]] auto placement() const -> Placement override { return Placement::Column; }

    void draw(EditorContext& editor, FrameContext& frame) override
    {
        auto& documents = editor.uiDocuments();
        const auto open = documents.all();
        if (open.empty())
        {
            drawCenteredHint("Double-click a UI document (.ui) in Content to open it here");
            return;
        }
        auto* shown = documents.find(editor.shownUiDocument());
        if (!shown)
        {
            shown = open.front();
            editor.showUiDocument(shown->asset());
        }

        // The documents opened in this session, by file name
        ImGui::SetNextItemWidth(fillWidth());
        if (ImGui::BeginCombo("##document", documentLabel(*shown, frame.types).c_str()))
        {
            for (auto* document : open)
            {
                ImGui::PushID(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(document->asset())));
                if (ImGui::Selectable(documentLabel(*document, frame.types).c_str(), document == shown))
                    editor.showUiDocument(document->asset());
                ImGui::SetItemTooltip("%s", document->path().c_str());
                ImGui::PopID();
            }
            ImGui::EndCombo();
        }
        ImGui::SetItemTooltip("%s", shown->path().c_str());

        if (ImGui::BeginChild("##controls", ImVec2{ 0.0f, 0.0f }, ImGuiChildFlags_None))
            drawRows(*shown, editor, frame);
        ImGui::EndChild();
    }

private:
    static void drawRows(EditedUiDocument& document, EditorContext& editor, FrameContext& frame)
    {
        std::vector<ControlRow> rows;
        addRows(document.tree().root(), 0, rows);

        auto& selection = editor.controlSelection();
        const ImGuiIO& io = ImGui::GetIO();
        const float indent = ImGui::GetStyle().IndentSpacing;
        const float left = ImGui::GetCursorPosX();
        for (const auto& row : rows)
        {
            const auto id = row.control->id();
            const auto* type = frame.types.find(std::type_index{ typeid(*row.control) });
            const std::string_view typeName = type ? std::string_view{ type->name } : std::string_view{ "Unregistered" };

            ImGui::PushID(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(id.value)));
            const bool selected = selection.contains(document.asset(), id);
            if (ImGui::Selectable("##row", selected, ImGuiSelectableFlags_AllowOverlap))
            {
                if (io.KeyCtrl)
                    selection.toggle(document.asset(), id);
                else if (io.KeyShift)
                {
                    const auto anchor = selection.document() == document.asset() ? selection.active().value_or(id) : id;
                    selection.assign(document.asset(), rangeOf(rows, anchor, id));
                }
                else
                    selection.select(document.asset(), id);
            }
            ImGui::SetItemTooltip("%.*s", static_cast<int>(typeName.size()), typeName.data());

            // The icon and the name over the row, indented by the depth; a hidden control muted
            ImGui::SameLine(left + indent * static_cast<float>(row.depth));
            const bool hidden = !row.control->visible();
            ImGui::PushStyleColor(ImGuiCol_Text, hidden ? theme::textMuted : theme::textDim);
            ImGui::TextUnformatted(controlIcon(typeName));
            ImGui::PopStyleColor();
            ImGui::SameLine();
            if (hidden)
                ImGui::PushStyleColor(ImGuiCol_Text, theme::textMuted);
            ImGui::TextUnformatted(row.control->name().c_str());
            if (hidden)
                ImGui::PopStyleColor();
            ImGui::PopID();
        }
    }
};
}

auto makeUiDocumentPanel() -> std::unique_ptr<Panel>
{
    return std::make_unique<UiDocumentPanel>();
}
}
