module;

#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_stdlib.h>

#include "aegis/editor/theme.h"

module aegis.editor;
import std;
import aegis.editor.core;
import aegis.reflect;
import aegis.ui;
import :theme;
import :widgets;

namespace aegis::editor
{
void drawReadOnlyNote(const std::string& reason)
{
    ImGui::TextDisabled("%s", theme::icons::locked);
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("%s", reason.c_str());
    ImGui::PopStyleColor();
}

auto drawGoneFileNote(bool unsaved) -> bool
{
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    ImGui::TextWrapped("The file is no longer in the project: its edits cannot be saved");
    ImGui::PopStyleColor();
    if (!unsaved)
        return false;
    const bool discard = ImGui::Button("Discard Edits");
    ImGui::SetItemTooltip("Back to the file as it was last read or saved. Other files keep their edits; undo does not bring these back");
    return discard;
}

void drawSplit(bool beside, float& share, const std::function<void()>& first, const std::function<void()>& second, int secondFlags)
{
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 area = ImGui::GetContentRegionAvail();
    const float gap = ImGui::GetStyle().ItemSpacing.x * 0.5f;
    const float line = std::max(1.0f, std::round(theme::scale()));
    const float length = std::max((beside ? area.x : area.y) - 2.0f * gap - line, 2.0f);
    const float least = std::min(4.0f * ImGui::GetFrameHeight(), length * 0.5f);
    float firstSize = std::clamp(std::floor(share * length), least, length - least);
    float secondSize = length - firstSize;

    const ImVec2 lineMin = beside ? ImVec2{ origin.x + firstSize + gap, origin.y } : ImVec2{ origin.x, origin.y + firstSize + gap };
    const ImVec2 lineMax = beside ? ImVec2{ lineMin.x + line, origin.y + area.y } : ImVec2{ origin.x + area.x, lineMin.y + line };
    if (ImGui::SplitterBehavior(ImRect{ lineMin, lineMax }, ImGui::GetID("##splitter"), beside ? ImGuiAxis_X : ImGuiAxis_Y, &firstSize, &secondSize, least, least, gap))
        share = firstSize / length;

    ImGui::SetCursorScreenPos(origin);
    if (ImGui::BeginChild("##first", beside ? ImVec2{ firstSize, area.y } : ImVec2{ area.x, firstSize }))
        first();
    ImGui::EndChild();
    const float start = firstSize + 2.0f * gap + line;
    ImGui::SetCursorScreenPos(beside ? ImVec2{ origin.x + start, origin.y } : ImVec2{ origin.x, origin.y + start });
    if (ImGui::BeginChild("##second", beside ? ImVec2{ secondSize, area.y } : ImVec2{ area.x, secondSize }, ImGuiChildFlags_NavFlattened, secondFlags))
        second();
    ImGui::EndChild();
}

void setControlTypePayload(const ControlTypePayload& payload)
{
    // The document's ID, then the name
    std::vector<std::byte> bytes(sizeof(payload.document) + payload.type.size());
    std::memcpy(bytes.data(), &payload.document, sizeof(payload.document));
    std::ranges::copy(std::as_bytes(std::span{ payload.type }), bytes.begin() + sizeof(payload.document));
    ImGui::SetDragDropPayload(controlTypePayloadType, bytes.data(), bytes.size());
}

auto draggedControlType() -> std::optional<ControlTypePayload>
{
    const ImGuiPayload* dragged = ImGui::GetDragDropPayload();
    ControlTypePayload payload{};
    const auto size = dragged && dragged->IsDataType(controlTypePayloadType) ? static_cast<std::size_t>(dragged->DataSize) : 0;
    if (size <= sizeof(payload.document))
        return std::nullopt;
    std::memcpy(&payload.document, dragged->Data, sizeof(payload.document));
    payload.type.assign(static_cast<const char*>(dragged->Data) + sizeof(payload.document), size - sizeof(payload.document));
    return payload;
}

auto drawAnchorPresets(const std::optional<ui::Sides>& current) -> std::optional<ui::AnchorPreset>
{
    const float scale = theme::scale();
    const float side = std::round(ImGui::GetFrameHeight() * 1.5f);
    const float inset = std::round(5.0f * scale);                // From the button's edge to the parent's rectangle
    const float mark = std::max(std::round(2.0f * scale), 1.0f); // Half the side of an anchored point
    std::optional<ui::AnchorPreset> picked;
    for (std::size_t i = 0; i < anchorPresets.size(); ++i)
    {
        const auto preset = anchorPresets[i];
        const auto anchors = ui::presetAnchors(preset);
        if (i % 5 != 0)
            ImGui::SameLine();
        ImGui::PushID(static_cast<int>(i));
        const ImVec2 min = ImGui::GetCursorScreenPos();
        if (ImGui::InvisibleButton("##preset", ImVec2{ side, side }))
            picked = preset;
        const std::string name{ anchorPresetName(preset) };
        theme::nameItem(name.c_str());
        const bool hovered = ImGui::IsItemHovered();
        ImGui::SetItemTooltip("%s", name.c_str());
        ImGui::PopID();

        // The button, the parent's rectangle in it, and the anchored part: a point, an edge or all of it
        ImDrawList* drawList = ImGui::GetWindowDrawList();
        const ImVec2 max{ min.x + side, min.y + side };
        const bool lit = anchors == current;
        drawList->AddRectFilled(min, max, theme::packed(hovered ? theme::bgFrameHover : theme::bgFrame), ImGui::GetStyle().FrameRounding);
        if (lit)
            drawList->AddRect(min, max, theme::packed(theme::accent), ImGui::GetStyle().FrameRounding, 0, scale);
        const ImVec2 parentMin{ min.x + inset, min.y + inset };
        const float size = side - 2.0f * inset;
        drawList->AddRect(parentMin, ImVec2{ parentMin.x + size, parentMin.y + size }, theme::packed(theme::textMuted), 0.0f, 0, scale);
        const ImVec2 markMin{ parentMin.x + anchors.left * size - mark, parentMin.y + anchors.top * size - mark };
        const ImVec2 markMax{ parentMin.x + anchors.right * size + mark, parentMin.y + anchors.bottom * size + mark };
        drawList->AddRectFilled(markMin, markMax, theme::packed(lit || hovered ? theme::accentHover : theme::accent));
    }
    return picked;
}

auto barButton(const char* label) -> bool
{
    const ImGuiStyle& style = ImGui::GetStyle();
    const float inset = std::round(2.0f * theme::scale());
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2{ style.FramePadding.x, std::max(style.FramePadding.y - inset, 0.0f) });
    const bool pressed = ImGui::ButtonEx(label, ImVec2{ 0.0f, 0.0f }, ImGuiButtonFlags_AlignTextBaseLine);
    ImGui::PopStyleVar();
    return pressed;
}

auto labelButton(const char* id, std::span<const LabelPart> parts, bool lit) -> bool
{
    float width = 0.0f;
    for (const auto& part : parts)
        width += part.gap + ImGui::CalcTextSize(part.text.c_str()).x;
    const ImGuiStyle& style = ImGui::GetStyle();
    const ImVec2 padding{ style.FramePadding.x, std::max(style.FramePadding.y - std::round(2.0f * theme::scale()), 0.0f) };
    bool pressed = false;
    {
        const theme::AccentFillScope fill{ lit };
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, padding);
        const std::string label = std::format("##{}", id);
        pressed = ImGui::ButtonEx(label.c_str(), ImVec2{ width + 2.0f * padding.x, ImGui::GetFontSize() + 2.0f * padding.y }, ImGuiButtonFlags_AlignTextBaseLine);
        ImGui::PopStyleVar();
    }
    ImVec2 position{ ImGui::GetItemRectMin().x + padding.x, ImGui::GetItemRectMin().y + padding.y };
    for (const auto& part : parts)
    {
        position.x += part.gap;
        ImGui::GetWindowDrawList()->AddText(position, part.color, part.text.c_str());
        position.x += ImGui::CalcTextSize(part.text.c_str()).x;
    }
    return pressed;
}

TabularText::TabularText()
{
    for (char digit = '0'; digit <= '9'; ++digit)
        m_digit = std::max(m_digit, ImGui::CalcTextSize(&digit, &digit + 1).x);
}

namespace
{
// Calls 'visit' with each digit of 'text' and each run of the text between them, in order, so a character of several
// UTF-8 bytes ("×", "–") stays whole
template<typename Visit>
void forEachDigitOrRun(std::string_view text, Visit&& visit)
{
    const auto isDigit = [](char c) { return std::isdigit(static_cast<unsigned char>(c)) != 0; };
    while (!text.empty())
    {
        const bool digit = isDigit(text.front());
        const auto length = digit ? 1 : static_cast<std::size_t>(std::ranges::find_if(text, isDigit) - text.begin());
        visit(text.substr(0, length), digit);
        text.remove_prefix(length);
    }
}
}

auto TabularText::width(std::string_view text) const -> float
{
    float width = 0.0f;
    forEachDigitOrRun(text, [&](std::string_view part, bool digit) {
        width += digit ? m_digit : ImGui::CalcTextSize(part.data(), part.data() + part.size()).x;
    });
    return width;
}

void TabularText::draw(float x, float y, std::uint32_t color, std::string_view text) const
{
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    forEachDigitOrRun(text, [&](std::string_view part, bool digit) {
        const float advance = ImGui::CalcTextSize(part.data(), part.data() + part.size()).x;
        drawList->AddText(ImVec2{ std::round(x + (digit ? (m_digit - advance) * 0.5f : 0.0f)), y }, color, part.data(), part.data() + part.size());
        x += digit ? m_digit : advance;
    });
}

void TabularText::item(std::string_view text, bool alignRight) const
{
    const float textWidth = width(text);
    ImVec2 position = ImGui::GetCursorScreenPos();
    if (alignRight)
        position.x += std::max(0.0f, ImGui::GetContentRegionAvail().x - textWidth);
    draw(position.x, position.y, ImGui::GetColorU32(ImGuiCol_Text), text);
    // As wide as the text alone, also right-aligned, so a table column that fits its contents fits the widest
    ImGui::Dummy(ImVec2{ textWidth, ImGui::GetTextLineHeight() });
}

auto searchField(const char* id, const char* hint, std::string& text, int flags) -> bool
{
    // The text starts right of the icon: ImGui pads both ends alike, so the padding makes room for it at each
    const ImGuiStyle& style = ImGui::GetStyle();
    const float iconWidth = ImGui::CalcTextSize(theme::icons::search).x;
    const float gap = std::round(style.ItemInnerSpacing.x * 0.5f);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2{ style.FramePadding.x + iconWidth + gap, style.FramePadding.y });
    const bool changed = ImGui::InputTextWithHint(id, hint, &text, flags);
    ImGui::PopStyleVar();
    const ImVec2 min = ImGui::GetItemRectMin();
    ImGui::GetWindowDrawList()->AddText(ImVec2{ min.x + style.FramePadding.x, min.y + style.FramePadding.y }, theme::packed(theme::textMuted), theme::icons::search);
    return changed;
}

auto entityIcon(EntityKind kind) -> const char*
{
    switch (kind)
    {
    case EntityKind::Camera:
        return theme::icons::camera;
    case EntityKind::DirectionalLight:
        return theme::icons::sun;
    case EntityKind::PointLight:
        return theme::icons::light;
    case EntityKind::SpotLight:
        return theme::icons::spotLight;
    case EntityKind::AmbientLight:
        return theme::icons::ambientLight;
    case EntityKind::Sky:
        return theme::icons::environment;
    case EntityKind::Mesh:
        return theme::icons::mesh;
    case EntityKind::SceneInstance:
        return theme::icons::instance;
    case EntityKind::Scripted:
        return theme::icons::script;
    case EntityKind::Group:
        return theme::icons::group;
    case EntityKind::Empty:
        return theme::icons::empty;
    }
    return theme::icons::empty;
}

auto entityIconColor(EntityKind kind) -> std::uint32_t
{
    // The viewport's colors for the cameras and what lights the scene; meshes and instances their own
    switch (kind)
    {
    case EntityKind::Camera:
        return theme::packed(theme::cameraIcon);
    case EntityKind::DirectionalLight:
    case EntityKind::PointLight:
    case EntityKind::SpotLight:
    case EntityKind::AmbientLight:
    case EntityKind::Sky:
        return theme::packed(theme::lightIcon);
    case EntityKind::Mesh:
        return theme::packed(theme::meshIcon);
    case EntityKind::SceneInstance:
        return theme::packed(theme::instanceIcon);
    default:
        return theme::packed(theme::textDim);
    }
}

auto componentIcon(const reflect::TypeInfo& type) -> const char*
{
    if (type.category == reflect::TypeCategory::Script)
        return theme::icons::script;
    // The engine's components by their registered names; a game's get the generic icon
    static constexpr std::array<std::pair<std::string_view, const char*>, 16> icons{ {
        { "Transform", theme::icons::transform },
        { "DynamicTag", theme::icons::dynamic },
        { "MainCamera", theme::icons::mainCamera },
        { "Camera", theme::icons::camera },
        { "AmbientLight", theme::icons::ambientLight },
        { "DirectionalLight", theme::icons::sun },
        { "PointLight", theme::icons::light },
        { "SpotLight", theme::icons::spotLight },
        { "MeshRenderer", theme::icons::mesh },
        { "Sky", theme::icons::environment },
        { "SceneInstance", theme::icons::instance },
        { "ViewModel", theme::icons::viewModel },
        { "Billboard", theme::icons::billboard },
        { "Decal", theme::icons::decal },
        { "ParticleEmitter", theme::icons::particles },
        { "AudioSource", theme::icons::audio },
    } };
    const auto it = std::ranges::find(icons, std::string_view{ type.name }, [](const auto& entry) { return entry.first; });
    return it != icons.end() ? it->second : theme::icons::genericComponent;
}

auto controlIcon(std::string_view type) -> const char*
{
    // aegis.ui's control types by their registered names (ui::registerControls); a game's get the generic icon
    static constexpr std::array<std::pair<std::string_view, const char*>, 13> icons{ {
        { "Control", theme::icons::control },
        { "Row", theme::icons::rowControl },
        { "Column", theme::icons::columnControl },
        { "Grid", theme::icons::gridControl },
        { "Margin", theme::icons::marginControl },
        { "Center", theme::icons::centerControl },
        { "Label", theme::icons::labelControl },
        { "Box", theme::icons::boxControl },
        { "TextureRect", theme::icons::textureRectControl },
        { "ProgressBar", theme::icons::progressBarControl },
        { "Button", theme::icons::buttonControl },
        { "CheckBox", theme::icons::checkBoxControl },
        { "Slider", theme::icons::sliderControl },
    } };
    const auto it = std::ranges::find(icons, type, [](const auto& entry) { return entry.first; });
    return it != icons.end() ? it->second : theme::icons::genericControl;
}

auto assetIcon(AssetKind kind) -> const char*
{
    switch (kind)
    {
    case AssetKind::StaticMesh:
        return theme::icons::mesh;
    case AssetKind::Material:
        return theme::icons::material;
    case AssetKind::Texture:
        return theme::icons::texture;
    case AssetKind::Scene:
        return theme::icons::scene;
    case AssetKind::Environment:
        return theme::icons::environment;
    case AssetKind::Model:
        return theme::icons::model;
    case AssetKind::Other:
        return theme::icons::file;
    }
    return theme::icons::file;
}

auto assetIconColor(AssetKind kind) -> std::uint32_t
{
    switch (kind)
    {
    case AssetKind::StaticMesh:
        return theme::packed(theme::meshIcon);
    case AssetKind::Material:
        return theme::packed(theme::materialIcon);
    case AssetKind::Texture:
        return theme::packed(theme::textureIcon);
    case AssetKind::Scene:
        return theme::packed(theme::sceneIcon);
    case AssetKind::Environment:
        return theme::packed(theme::lightIcon);
    case AssetKind::Model:
        return theme::packed(theme::instanceIcon);
    case AssetKind::Other:
        return theme::packed(theme::textDim);
    }
    return theme::packed(theme::textDim);
}

auto acceptAssetPayload(const std::function<bool(const AssetPayload& payload)>& accepts) -> std::optional<AssetPayload>
{
    const ImGuiPayload* active = ImGui::GetDragDropPayload();
    if (!active || !active->IsDataType(assetPayloadType) || active->DataSize != static_cast<int>(sizeof(AssetPayload)))
        return std::nullopt;
    AssetPayload payload;
    std::memcpy(&payload, active->Data, sizeof(payload));
    if (!accepts(payload))
    {
        ImGui::SetTooltip("%s", std::format("A {} cannot go here", payload.assetType()).c_str());
        return std::nullopt;
    }
    return ImGui::AcceptDragDropPayload(assetPayloadType) ? std::optional{ payload } : std::nullopt;
}

auto acceptEntityPayload() -> std::optional<StableId>
{
    const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(entityPayloadType);
    if (!payload || payload->DataSize != static_cast<int>(sizeof(StableId)))
        return std::nullopt;
    StableId id;
    std::memcpy(&id, payload->Data, sizeof(id));
    return id;
}
}
