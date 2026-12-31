module;

#include <cfloat>

#include <imgui.h>

#include "aegis/editor/theme.h"

module aegis.editor;
import std;
import aegis.asset_library;
import aegis.assets;
import aegis.core;
import :edits;
import :import_settings;
import :theme;
import :widgets;

namespace aegis::editor
{
namespace
{
constexpr float labelShare{ 0.4f }; // Of the section's width

// A texture's color spaces as the combo lists them, by the value of its srgb setting.
constexpr std::array colorSpaces{
    std::pair{ "Default", std::optional<bool>{} },
    std::pair{ "sRGB", std::optional{ true } },
    std::pair{ "Linear", std::optional{ false } },
};
}

auto openImportSettings(EditorContext& editor, FrameContext& frame, std::uint64_t file) -> ImportSettingsDocument*
{
    if (auto* document = editor.importSettings().find(file))
        return document;
    const auto* entry = frame.assets.store().find(assets::AssetId{ file });
    const auto sidecar = frame.assets.fileSidecar(assets::AssetId{ file });
    if (!entry || !sidecar)
        return nullptr;
    auto& document = editor.importSettings().open(file, entry->path, sidecar->sidecar);
    document.setReadOnlyReason(sidecarReadOnlyReason(frame, file, document.path()));
    return &document;
}

auto beginImportSettings(const ImportSettingsDocument& document) -> bool
{
    if (!ImGui::CollapsingHeader("Import Settings", ImGuiTreeNodeFlags_DefaultOpen))
        return false;
    if (!document.readOnlyReason().empty())
        drawReadOnlyNote(document.readOnlyReason());
    if (document.dirty())
    {
        ImGui::PushStyleColor(ImGuiCol_Text, theme::textMuted);
        ImGui::TextWrapped("Save reimports '%s'", std::string{ document.fileName() }.c_str());
        ImGui::PopStyleColor();
    }
    if (!ImGui::BeginTable("##importSettings", 2, ImGuiTableFlags_SizingStretchProp))
        return false;
    ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthStretch, labelShare);
    ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 1.0f - labelShare);
    return true;
}

void endImportSettings()
{
    ImGui::EndTable();
}

void importSettingLabel(const std::string& label, const std::string& tooltip, bool set)
{
    ImGui::TableNextRow();
    ImGui::TableNextColumn();
    ImGui::AlignTextToFramePadding();
    if (set)
        ImGui::PushStyleColor(ImGuiCol_Text, theme::accent);
    ImGui::TextUnformatted(label.c_str());
    if (set)
        ImGui::PopStyleColor();
    ImGui::SetItemTooltip("%s", tooltip.c_str());
    ImGui::TableNextColumn();
}

void drawColorSpaceRow(EditorContext& editor, const ImportSettingsDocument& document, const std::string& part, const std::string& label,
    const std::string& tooltip)
{
    const auto current = document.value(part, ImportSetting::Srgb);
    importSettingLabel(label, tooltip, current.has_value());
    ImGui::PushID(part.c_str());
    ImGui::SetNextItemWidth(-FLT_MIN);
    ImGui::BeginDisabled(!document.editable());
    const auto shown = std::ranges::find(colorSpaces, current, &std::pair<const char*, std::optional<bool>>::second);
    if (ImGui::BeginCombo("##colorSpace", shown->first))
    {
        for (const auto& [name, srgb] : colorSpaces)
        {
            if (ImGui::Selectable(name, srgb == current) && srgb != current)
                editImportSetting(editor, document, part, ImportSetting::Srgb, srgb);
            if (srgb == current)
                ImGui::SetItemDefaultFocus();
        }
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();
    ImGui::PopID();
}

void editImportSetting(EditorContext& editor, const ImportSettingsDocument& document, std::string_view part, ImportSetting setting,
    std::optional<bool> value)
{
    if (auto changed = changeImportSetting(editor.edits(), editor.undoStack(), document.asset(), part, setting, value); !changed)
        log::warn("Cannot change an import setting of '{}': {}", document.path(), describe(changed.error()));
}
}
