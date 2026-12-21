module;

#include <cfloat>

#include <imgui.h>
#include <imgui_internal.h> // ImGuiItemFlags_MixedValue, GetActiveID
#include <imgui_stdlib.h>

#include "aegis/editor/theme.h"

module aegis.editor;
import std;
import aegis.asset_library;
import aegis.assets;
import aegis.core;
import aegis.math;
import aegis.reflect;
import aegis.scripting;
import aegis.serialize;
import aegis.ui;
import aegis.world;
import :edits;
import :panels;
import :theme;
import :widgets;

namespace aegis::editor
{
namespace
{
// The Euler angles (degrees) of the rotation being dragged. Converting the quaternion back every frame would make
// the drag jump at the gimbal boundaries, so they are kept while the widget is active.
struct RotationDrag
{
    ImGuiID id{ 0 };
    math::Float3 euler{ 0.0f };
};

// The value held as T, or 'fallback' for a value of another kind (a getter always returns its field's kind). A type
// whose default state is not zero (a rotation) names its fallback.
template<class T>
auto as(const reflect::Value& value, T fallback = {}) -> T
{
    const T* held = std::get_if<T>(&value);
    return held ? *held : fallback;
}

template<class T>
constexpr auto dataType() -> ImGuiDataType
{
    if constexpr (std::same_as<T, float>)
        return ImGuiDataType_Float;
    else if constexpr (std::same_as<T, double>)
        return ImGuiDataType_Double;
    else if constexpr (std::same_as<T, std::int64_t>)
        return ImGuiDataType_S64;
    else
        return ImGuiDataType_U64;
}

// The printf format of a value of T with 'decimals' digits after a floating-point value's point and 'unit' after it:
// spaced, but degrees right after the number. Empty for an integer without a unit (ImGui's default).
template<class T>
auto valueFormat(std::string_view unit, int decimals) -> std::string
{
    std::string suffix{ unit.empty() || unit == "°" ? "" : " " };
    for (const char c : unit)
        suffix += c == '%' ? std::string_view{ "%%" } : std::string_view{ &c, 1 }; // printf's percent sign is doubled
    if constexpr (std::floating_point<T>)
        return std::format("%.{}f{}", decimals, suffix);
    else if (unit.empty())
        return {};
    else
        return std::format("{}{}", std::signed_integral<T> ? "%lld" : "%llu", suffix);
}

// What a mixed number shows in place of its value (VectorElements).
constexpr const char* mixedNumber{ "\xe2\x80\x94" }; // An em dash
// What a mixed checkbox-less widget (an enum, an asset slot, a string, a color) shows.
constexpr const char* mixedText{ "Mixed" };

// Whether element 'i' of a field is mixed.
auto isMixed(VectorElements mixed, int i) -> bool
{
    return core::hasFlag(mixed, vectorElement(i));
}

// Drags a value of T, or slides it for a Slider row, within the row's limits; a floating-point value shows 'decimals'
// digits after the point (and a drag rounds it to them). A 'mixed' value shows a dash until it is grabbed (then the
// value it starts from, also to type over).
template<class T>
auto dragValue(const PropertyRow& row, T& value, int decimals = 3, bool mixed = false) -> bool
{
    const std::optional<T> min = row.min ? std::optional<T>{ static_cast<T>(*row.min) } : std::nullopt;
    const std::optional<T> max = row.max ? std::optional<T>{ static_cast<T>(*row.max) } : std::nullopt;
    const T* minPtr = min ? &*min : nullptr;
    const T* maxPtr = max ? &*max : nullptr;
    const bool dash = mixed && ImGui::GetActiveID() != ImGui::GetID("##value");
    const std::string format = dash ? std::string{ mixedNumber } : valueFormat<T>(row.unit, decimals);
    if (row.widget == PropertyWidget::Slider && min && max)
        return ImGui::SliderScalar("##value", dataType<T>(), &value, minPtr, maxPtr, format.empty() ? nullptr : format.c_str(), ImGuiSliderFlags_AlwaysClamp);
    return ImGui::DragScalar("##value", dataType<T>(), &value, static_cast<float>(row.step), minPtr, maxPtr, format.empty() ? nullptr : format.c_str(), ImGuiSliderFlags_AlwaysClamp);
}

// The axis strip's width at 100% scale, and the decimals a vector's components show (one-value fields show three:
// a camera's near plane can be 0.001).
constexpr float axisStripWidth{ 4.0f };
constexpr int axisDecimals{ 2 };
// Degrees of a rotation's angles below which they are shown as zero: the quaternion's conversion leaves that much.
constexpr float rotationNoise{ 1e-4f };

// The letter of a vector's component, in the strip's tooltip.
auto axisLetter(int component) -> const char*
{
    constexpr std::array letters{ "X", "Y", "Z", "W" };
    return letters[static_cast<std::size_t>(component)];
}

// The color of that strip: the axis colors, and a neutral for W.
auto axisColor(int component) -> ImVec4
{
    switch (component)
    {
    case 0: return theme::axisX;
    case 1: return theme::axisY;
    case 2: return theme::axisZ;
    default: return theme::textDisabled;
    }
}

// Drags the 'count' components of a vector, sharing the width equally, each field marked by a thin strip in its axis
// color along its left edge. A click on the strip resets that component to its value in 'defaults', which is called
// only while a strip is hovered or clicked. The components form one group, so the caller sees the whole vector as one
// item: a drag stays one undo entry. The 'mixed' components show a dash. Returns the components changed this frame.
template<class Defaults>
auto dragAxes(const PropertyRow& row, float* values, int count, Defaults&& defaults, VectorElements mixed = VectorElements::None) -> VectorElements
{
    const ImGuiStyle& style = ImGui::GetStyle();
    const float spacing = style.ItemSpacing.x;
    const float stripWidth = std::round(axisStripWidth * theme::scale());
    const float height = ImGui::GetFrameHeight();
    const float componentWidth = (ImGui::GetContentRegionAvail().x - spacing * static_cast<float>(count - 1)) / static_cast<float>(count);

    VectorElements changed{ VectorElements::None };
    ImGui::BeginGroup();
    for (int i = 0; i < count; ++i)
    {
        ImGui::PushID(i);
        if (i > 0)
            ImGui::SameLine(0.0f, spacing);

        // The strip's button first: of two overlapping items the first takes the hover, so the field gets the rest
        const ImVec2 start = ImGui::GetCursorScreenPos();
        const bool reset = ImGui::InvisibleButton("##reset", ImVec2{ stripWidth, height });
        const bool stripHovered = ImGui::IsItemHovered();
        if (reset)
        {
            values[i] = defaults()[i];
            changed |= vectorElement(i);
        }
        else if (ImGui::BeginItemTooltip())
        {
            ImGui::Text("Reset %s to %g", axisLetter(i), static_cast<double>(defaults()[i]));
            ImGui::EndTooltip();
        }

        ImGui::SetCursorScreenPos(start);
        ImGui::SetNextItemWidth(componentWidth);
        if (dragValue(row, values[i], axisDecimals, isMixed(mixed, i)))
            changed |= vectorElement(i);

        // Over the field's left edge, its corners rounded as the field's are
        const ImVec4 color = axisColor(i);
        const ImVec4 shown = stripHovered ? ImVec4{ std::min(color.x * 1.2f, 1.0f), std::min(color.y * 1.2f, 1.0f), std::min(color.z * 1.2f, 1.0f), color.w } : color;
        ImGui::GetWindowDrawList()->AddRectFilled(start, ImVec2{ start.x + stripWidth, start.y + height }, theme::packed(shown), style.FrameRounding, ImDrawFlags_RoundCornersLeft);
        ImGui::PopID();
    }
    ImGui::EndGroup();
    return changed;
}

// The vector field 'row' in a default-constructed instance of its type, padded with zeros to four components.
auto fieldDefaults(const reflect::TypeInfo& type, const PropertyRow& row) -> math::Float4
{
    math::Float4 defaults{ 0.0f };
    const auto instance = type.create();
    if (!instance)
        return defaults;
    const auto value = row.field->getter(instance->get());
    if (const auto* v2 = std::get_if<math::Float2>(&value))
        defaults = math::Float4{ *v2, 0.0f, 0.0f };
    else if (const auto* v3 = std::get_if<math::Float3>(&value))
        defaults = math::Float4{ *v3, 0.0f };
    else if (const auto* v4 = std::get_if<math::Float4>(&value))
        defaults = *v4;
    return defaults;
}

// A value a widget edited this frame, and the elements of it the edit wrote: those of a vector the user dragged or reset,
// All for the whole value.
struct EditedValue
{
    reflect::Value value;
    VectorElements elements{ VectorElements::All };
};

// 'edited' as an edit of the whole value.
auto whole(std::optional<reflect::Value> edited) -> std::optional<EditedValue>
{
    return edited ? std::optional{ EditedValue{ .value = std::move(*edited) } } : std::nullopt;
}

template<class T>
auto dragField(const reflect::TypeInfo& type, const PropertyRow& row, const reflect::Value& value, VectorElements mixed) -> std::optional<EditedValue>
{
    T edited = as<T>(value);
    if constexpr (std::same_as<T, math::Float2> || std::same_as<T, math::Float3> || std::same_as<T, math::Float4>)
    {
        if (const auto changed = dragAxes(row, &edited.x, row.components, [&] { return fieldDefaults(type, row); }, mixed); changed != VectorElements::None)
            return EditedValue{ .value = reflect::Value{ edited }, .elements = changed };
    }
    else if (dragValue(row, edited, 3, mixed != VectorElements::None))
    {
        return EditedValue{ .value = reflect::Value{ edited } };
    }
    return std::nullopt;
}

auto drawNumber(const reflect::TypeInfo& type, const PropertyRow& row, const reflect::Value& value, VectorElements mixed) -> std::optional<EditedValue>
{
    switch (row.field->kind)
    {
    case reflect::FieldKind::Int: return dragField<std::int64_t>(type, row, value, mixed);
    case reflect::FieldKind::UInt: return dragField<std::uint64_t>(type, row, value, mixed);
    case reflect::FieldKind::Float: return dragField<float>(type, row, value, mixed);
    case reflect::FieldKind::Double: return dragField<double>(type, row, value, mixed);
    case reflect::FieldKind::Vec2: return dragField<math::Float2>(type, row, value, mixed);
    case reflect::FieldKind::Vec3: return dragField<math::Float3>(type, row, value, mixed);
    case reflect::FieldKind::Vec4: return dragField<math::Float4>(type, row, value, mixed);
    default: return std::nullopt;
    }
}

// Radians in the field, degrees in the widget (the row's limits are in degrees already).
auto drawAngle(const PropertyRow& row, const reflect::Value& value, bool mixed) -> std::optional<reflect::Value>
{
    const bool isDouble = row.field->kind == reflect::FieldKind::Double;
    const double radians = isDouble ? as<double>(value) : static_cast<double>(as<float>(value));
    float degrees = static_cast<float>(math::degrees(radians));
    if (!dragValue(row, degrees, 3, mixed))
        return std::nullopt;
    const double edited = math::radians(static_cast<double>(degrees));
    return isDouble ? reflect::Value{ edited } : reflect::Value{ static_cast<float>(edited) };
}

// A linear color, shown and picked in sRGB: the swatch and hex, with floats in the picker, converted back on an edit.
// A channel the pick leaves alone keeps its stored value, so an unchanged pick writes nothing. A 'mixed' color shows
// only its swatch, then "Mixed" (the hex or channels cannot show a dash).
auto drawColor(const PropertyRow& row, const reflect::Value& value, bool mixed) -> std::optional<reflect::Value>
{
    const bool isVec4 = row.field->kind == reflect::FieldKind::Vec4;
    const math::Float4 stored = isVec4 ? as<math::Float4>(value) : math::Float4{ as<math::Float3>(value), 1.0f };
    // A color above 1, or a field allowed above 1, is HDR: no clamping, and shown as floats since hex cannot
    const bool hdr = (row.max && *row.max > 1.0) || std::max({ stored.x, stored.y, stored.z }) > 1.0f;
    const ImGuiColorEditFlags flags = ImGuiColorEditFlags_Float | ImGuiColorEditFlags_NoTooltip | (hdr ? ImGuiColorEditFlags_HDR | ImGuiColorEditFlags_DisplayRGB : ImGuiColorEditFlags_DisplayHex) | (mixed ? ImGuiColorEditFlags_NoInputs : ImGuiColorEditFlags_None);

    const math::Float3 shown = linearToSrgb(math::Float3{ stored });
    math::Float4 edited{ shown, stored.w };
    ImGui::BeginGroup(); // The swatch and its label are one item for the caller, active while the swatch is
    const bool changed = isVec4 ? ImGui::ColorEdit4("##value", &edited.x, flags) : ImGui::ColorEdit3("##value", &edited.x, flags);
    if (mixed)
    {
        ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
        ImGui::AlignTextToFramePadding();
        ImGui::TextDisabled("%s", mixedText);
    }
    ImGui::EndGroup();
    ImGui::SetItemTooltip(mixed ? "Mixed values, stored linear" : "Stored linear");
    if (!changed)
        return std::nullopt;

    const math::Float3 linear = linearAfterEdit(math::Float3{ stored }, shown, math::Float3{ edited });
    return isVec4 ? reflect::Value{ math::Float4{ linear, edited.w } } : reflect::Value{ linear };
}

// A 'mixed' rotation shows a dash in each angle: the quaternions differ as a whole, and an edit writes one whole.
auto drawRotation(const PropertyRow& row, const reflect::Value& value, bool mixed) -> std::optional<reflect::Value>
{
    static RotationDrag s_drag;
    const ImGuiID id = ImGui::GetID("##value");
    math::Float3 euler = s_drag.id == id ? s_drag.euler : math::degrees(math::eulerAngles(as<math::Quat>(value, math::Quat::identity())));
    // The conversion leaves noise around zero, which would show as -0.00: a zero is a zero
    for (int i = 0; i < 3; ++i)
        euler[i] = std::abs(euler[i]) < rotationNoise ? 0.0f : euler[i];
    const bool changed = dragAxes(row, &euler.x, 3, [] { return math::Float4{ 0.0f }; }, mixed ? VectorElements::X | VectorElements::Y | VectorElements::Z : VectorElements::None) != VectorElements::None;
    if (ImGui::IsItemActive())
        s_drag = { .id = id, .euler = euler };
    else if (s_drag.id == id)
        s_drag = {};
    return changed ? std::optional{ reflect::Value{ math::Quat::fromEuler(math::radians(euler)) } } : std::nullopt;
}

auto drawCombo(const PropertyRow& row, const reflect::Value& value, bool mixed) -> std::optional<reflect::Value>
{
    const auto current = as<std::int64_t>(value);
    const auto& entries = row.field->enumEntries;
    const auto selected = std::ranges::find(entries, current, &reflect::EnumEntry::value);
    std::optional<reflect::Value> edited;
    const std::string shown = mixed ? mixedText : selected != entries.end() ? fieldLabel(selected->name)
                                                                            : "?";
    if (ImGui::BeginCombo("##value", shown.c_str()))
    {
        for (const auto& entry : entries)
        {
            if (ImGui::Selectable(fieldLabel(entry.name).c_str(), entry.value == current))
                edited = reflect::Value{ entry.value };
        }
        ImGui::EndCombo();
    }
    return edited;
}

// A 'mixed' text is empty, with "Mixed" as its hint, until typed in.
auto drawText(const reflect::Value& value, bool mixed) -> std::optional<reflect::Value>
{
    auto text = mixed ? std::string{} : as<std::string>(value);
    return ImGui::InputTextWithHint("##value", mixed ? mixedText : "", &text) ? std::optional{ reflect::Value{ std::move(text) } } : std::nullopt;
}

// A text over several lines, about four high with its own scroll: Enter types a line break. A 'mixed' text is empty
// until typed in (a multi-line field takes no hint).
auto drawMultilineText(const reflect::Value& value, bool mixed) -> std::optional<reflect::Value>
{
    auto text = mixed ? std::string{} : as<std::string>(value);
    const ImVec2 size{ -FLT_MIN, 4.0f * ImGui::GetTextLineHeight() + 2.0f * ImGui::GetStyle().FramePadding.y };
    return ImGui::InputTextMultiline("##value", &text, size) ? std::optional{ reflect::Value{ std::move(text) } } : std::nullopt;
}

// An asset as an asset slot and its picker show it.
struct SlotAsset
{
    std::uint64_t id{ 0 };
    const char* icon{ theme::icons::none };
    std::uint32_t iconColor{ 0 }; // Its kind's
    std::string name;             // Its short name (assetDisplayName)
    std::string location;         // Its file's path, and the key of a part
    std::string file;             // Its file's name
    std::string type;
    bool readOnly{ false }; // Engine content
    bool missing{ false };  // Not in the database
};

auto slotAsset(const assets::AssetDatabase& database, std::uint64_t id) -> SlotAsset
{
    if (id == 0)
        return SlotAsset{ .name = "None" };
    const auto* entry = database.find(assets::AssetId{ id });
    if (!entry)
        return SlotAsset{ .id = id, .icon = theme::icons::warning, .name = "Missing asset", .location = std::format("{} is not in the project", assets::AssetId{ id }), .missing = true };
    const auto& roots = database.roots();
    const auto kind = assetKind(entry->type, entry->path);
    return SlotAsset{
        .id = id,
        .icon = assetIcon(kind),
        .iconColor = assetIconColor(kind),
        .name = assetDisplayName(entry->path, entry->key, entry->type),
        .location = entry->key.empty() ? entry->path : std::format("{} : {}", entry->path, entry->key),
        .file = entry->path.substr(entry->path.rfind('/') + 1),
        .type = entry->type,
        .readOnly = entry->root < roots.size() && roots[entry->root].readOnly,
    };
}

// Draws 'asset' on the line from 'left' to 'right' whose text starts at 'top': its icon, its name and, for engine
// content, the lock, which stays in view and cuts a long name short. Returns where the name (or the lock) ends.
auto drawAssetLabel(ImDrawList* drawList, float left, float right, float top, const SlotAsset& asset, bool selected) -> float
{
    const float spacing = ImGui::GetStyle().ItemInnerSpacing.x;
    const ImU32 muted = theme::packed(theme::mutedText(selected));
    const ImU32 iconColor = asset.missing ? theme::packed(theme::warning) : asset.id == 0 ? muted
                                                                                          : asset.iconColor;
    const ImU32 nameColor = asset.id == 0 || asset.readOnly ? muted : ImGui::GetColorU32(ImGuiCol_Text);
    drawList->AddText(ImVec2{ left, top }, iconColor, asset.icon);
    const float nameX = left + ImGui::CalcTextSize(asset.icon).x + spacing;
    const float lockWidth = asset.readOnly ? ImGui::CalcTextSize(theme::icons::locked).x + spacing : 0.0f;
    const float nameEnd = std::min(nameX + ImGui::CalcTextSize(asset.name.c_str()).x, right - lockWidth);
    const ImVec4 clip{ nameX, top, nameEnd, top + ImGui::GetFontSize() };
    drawList->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2{ nameX, top }, nameColor, asset.name.c_str(), nullptr, 0.0f, &clip);
    if (!asset.readOnly)
        return nameEnd;
    drawList->AddText(ImVec2{ nameEnd + spacing, top }, muted, theme::icons::locked);
    return nameEnd + lockWidth;
}

// The assets an asset slot's picker lists: those of its type whose name or location holds its search, by name.
struct PickerList
{
    std::string type;
    std::string filter;
    std::size_t databaseSize{ 0 };
    std::vector<SlotAsset> assets;
};

// The picker's rows in view before it scrolls; a row's padding above and below its label, the gap between rows and the
// rounding of a row's highlight, in pixels at 100% (the hierarchy's); the picker's least width, in font sizes.
constexpr int pickerRows{ 12 };
constexpr float pickerRowPadding{ 3.0f };
constexpr float pickerRowGap{ 1.0f };
constexpr float pickerRounding{ 2.0f };
constexpr float pickerMinWidth{ 22.0f };

// 'text' in lower case, for sorting by name.
auto lowered(std::string_view text) -> std::string
{
    std::string result{ text };
    std::ranges::transform(result, result.begin(), [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
    return result;
}

// A row of the picker across its width: the asset, and its file's name right-aligned where there is room (its location in
// the tooltip). The highlight
// is drawn by hand, with rounded corners (ImGui's is square). True when it was picked.
auto pickerRow(const SlotAsset& asset, bool selected, float height) -> bool
{
    const ImVec2 position = ImGui::GetCursorScreenPos();
    const ImVec4 clear{ 0.0f, 0.0f, 0.0f, 0.0f };
    ImGui::PushStyleColor(ImGuiCol_Header, clear);
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, clear);
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, clear);
    const bool picked = ImGui::Selectable("##asset", selected, ImGuiSelectableFlags_None, ImVec2{ 0.0f, height });
    ImGui::PopStyleColor(3);

    // The item also covers the gap to the next row and half the spacing at its left: the highlight covers the row
    const float left = ImGui::GetItemRectMin().x;
    const float right = ImGui::GetItemRectMax().x;
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    if (selected || ImGui::IsItemHovered())
    {
        const ImGuiCol highlight = selected ? ImGuiCol_Header : ImGui::IsItemActive() ? ImGuiCol_HeaderActive
                                                                                      : ImGuiCol_HeaderHovered;
        drawList->AddRectFilled(ImVec2{ left, position.y }, ImVec2{ right, position.y + height }, ImGui::GetColorU32(highlight), std::round(pickerRounding * theme::scale()));
    }

    const float top = position.y + std::round((height - ImGui::GetFontSize()) * 0.5f);
    const float textRight = right - (position.x - left);
    const float nameEnd = drawAssetLabel(drawList, position.x, textRight, top, asset, selected);
    if (asset.location.empty())
        return picked;
    // The file tells assets of one name apart: after the name, if it fits
    const float width = ImGui::CalcTextSize(asset.file.c_str()).x;
    if (textRight - width >= nameEnd + 2.0f * ImGui::GetStyle().ItemSpacing.x)
        drawList->AddText(ImVec2{ textRight - width, top }, theme::packed(theme::mutedText(selected)), asset.file.c_str());
    ImGui::SetItemTooltip("%s", asset.location.c_str());
    return picked;
}

// The asset in the slot by its icon and short name, and a picker of the assets of the field's type (and None): a search
// that takes the keyboard and stays in place above the list, Enter picking the first match, and the list by name, opened
// at the asset in the slot. An 'editable' slot takes an asset of its type dragged from the content browser. A 'mixed'
// slot shows "Mixed" (its picker opens at the reference's asset). A slot of a UI document that names one has an Edit
// button after it while 'openDocument' is set, which opens the document with it.
auto drawAssetSlot(const PropertyRow& row, const reflect::Value& value, const assets::AssetDatabase& database, bool editable, bool mixed,
    const std::function<void(std::uint64_t document)>& openDocument) -> std::optional<reflect::Value>
{
    static std::string s_filter;
    static PickerList s_list;
    const auto current = as<std::uint64_t>(value);
    const SlotAsset shown = mixed ? SlotAsset{ .name = mixedText } : slotAsset(database, current);
    const ImGuiStyle& style = ImGui::GetStyle();
    const float fontSize = ImGui::GetFontSize();
    const bool editButton = openDocument && !mixed && current != 0 && row.field->assetType == serialize::UiDocument::assetType;
    constexpr const char* editLabel = "Edit";
    if (editButton)
        ImGui::SetNextItemWidth(ImGui::CalcItemWidth() - ImGui::CalcTextSize(editLabel).x - 2.0f * style.FramePadding.x - style.ItemSpacing.x);

    // The slot draws its own preview over an empty one: ImGui's is text of one color
    ImDrawList* slotDrawList = ImGui::GetWindowDrawList();
    const ImVec2 slotMin = ImGui::GetCursorScreenPos();
    const float slotWidth = ImGui::CalcItemWidth();
    ImGui::SetNextWindowSizeConstraints(ImVec2{ std::max(slotWidth, pickerMinWidth * fontSize), 0.0f }, ImVec2{ FLT_MAX, FLT_MAX });
    const bool open = ImGui::BeginCombo("##value", "", ImGuiComboFlags_NoArrowButton);
    const float slotRight = slotMin.x + slotWidth - style.FramePadding.x;
    slotDrawList->PushClipRect(slotMin, ImVec2{ slotMin.x + slotWidth, slotMin.y + ImGui::GetFrameHeight() }, true);
    drawAssetLabel(slotDrawList, slotMin.x + style.FramePadding.x, slotRight, slotMin.y + style.FramePadding.y, shown, false);
    slotDrawList->PopClipRect();

    std::optional<reflect::Value> edited;
    if (!open && editable && ImGui::BeginDragDropTarget())
    {
        const auto& slotType = row.field->sourceType;
        if (const auto dropped = acceptAssetPayload([&slotType](const AssetPayload& payload) { return acceptsAsset(slotType, payload); }))
            edited = reflect::Value{ dropped->id };
        ImGui::EndDragDropTarget();
    }
    if (open)
    {
        const bool appearing = ImGui::IsWindowAppearing();
        if (appearing)
        {
            s_filter.clear();
            ImGui::SetKeyboardFocusHere();
        }
        ImGui::SetNextItemWidth(-FLT_MIN);
        const bool entered = searchField("##filter", "Search", s_filter, ImGuiInputTextFlags_EnterReturnsTrue);

        // The matching assets, listed again when the picker opens or the search, the slot's type or the database changed
        if (appearing || s_list.filter != s_filter || s_list.type != row.field->sourceType || s_list.databaseSize != database.size())
        {
            s_list = PickerList{ .type = row.field->sourceType, .filter = s_filter, .databaseSize = database.size() };
            for (const auto& entry : database.entries())
            {
                if (entry.type != row.field->sourceType)
                    continue;
                auto asset = slotAsset(database, entry.id.value);
                if (core::containsIgnoringCase(asset.name, s_filter) || core::containsIgnoringCase(asset.location, s_filter))
                    s_list.assets.push_back(std::move(asset));
            }
            std::ranges::sort(s_list.assets, {}, [](const SlotAsset& asset) { return std::pair{ lowered(asset.name), lowered(asset.location) }; });
        }
        if (entered && !s_filter.empty() && !s_list.assets.empty())
        {
            edited = reflect::Value{ s_list.assets.front().id };
            ImGui::CloseCurrentPopup();
        }

        // None comes first while there is no search
        const float scale = theme::scale();
        const float rowHeight = std::round(fontSize + 2.0f * pickerRowPadding * scale);
        const float rowGap = std::round(pickerRowGap * scale);
        const int noneRows = s_filter.empty() ? 1 : 0;
        const int count = static_cast<int>(s_list.assets.size()) + noneRows;
        const float listHeight = static_cast<float>(std::clamp(count, 1, pickerRows)) * (rowHeight + rowGap) - rowGap;
        if (ImGui::BeginChild("##assets", ImVec2{ 0.0f, listHeight }, ImGuiChildFlags_NavFlattened))
        {
            if (count == 0)
                ImGui::TextDisabled("No %s matches the search", row.field->assetType.c_str());

            static const SlotAsset none{ .name = "None" };
            const auto found = std::ranges::find(s_list.assets, current, &SlotAsset::id);
            const int currentIndex = current == 0 ? 0 : found != s_list.assets.end() ? static_cast<int>(found - s_list.assets.begin()) + noneRows
                                                                                     : -1;
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{ style.ItemSpacing.x, rowGap });
            ImGuiListClipper clipper; // Only the rows in view are drawn
            clipper.Begin(count, rowHeight + rowGap);
            if (appearing && currentIndex >= 0)
                clipper.IncludeItemByIndex(currentIndex);
            while (clipper.Step())
            {
                for (int index = clipper.DisplayStart; index < clipper.DisplayEnd; ++index)
                {
                    const SlotAsset& asset = index < noneRows ? none : s_list.assets[static_cast<std::size_t>(index - noneRows)];
                    ImGui::PushID(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(asset.id)));
                    if (pickerRow(asset, asset.id == current, rowHeight))
                        edited = reflect::Value{ asset.id };
                    if (appearing && index == currentIndex)
                        ImGui::SetScrollHereY(0.5f);
                    ImGui::PopID();
                }
            }
            ImGui::PopStyleVar();
        }
        ImGui::EndChild();
        ImGui::EndCombo();
    }
    if (mixed)
        ImGui::SetItemTooltip("Different %s assets", row.field->assetType.c_str());
    else if (shown.location.empty())
        ImGui::SetItemTooltip("No %s", row.field->assetType.c_str());
    else
        ImGui::SetItemTooltip("%s\n%s", shown.location.c_str(), shown.missing ? row.field->assetType.c_str() : shown.type.c_str());
    if (editButton)
    {
        ImGui::SameLine();
        if (ImGui::Button(editLabel))
            openDocument(current);
        ImGui::SetItemTooltip("Open the UI document in the UI Document panel");
    }
    return edited;
}

// The entity in an entity slot by its icon and name, "None" muted and "Missing" in the warning color, drawn on the line
// from 'left' to 'right' whose text starts at 'top'.
void drawEntityLabel(ImDrawList* drawList, float left, float right, float top, const SlotAsset& entity)
{
    const ImU32 muted = theme::packed(theme::mutedText(false));
    const ImU32 warning = theme::packed(theme::warning);
    const ImU32 iconColor = entity.missing ? warning : entity.id == 0 ? muted
                                                                      : entity.iconColor;
    const ImU32 nameColor = entity.missing ? warning : entity.id == 0 ? muted
                                                                      : ImGui::GetColorU32(ImGuiCol_Text);
    drawList->AddText(ImVec2{ left, top }, iconColor, entity.icon);
    const float nameX = left + ImGui::CalcTextSize(entity.icon).x + ImGui::GetStyle().ItemInnerSpacing.x;
    const ImVec4 clip{ nameX, top, right, top + ImGui::GetFontSize() };
    drawList->AddText(ImGui::GetFont(), ImGui::GetFontSize(), ImVec2{ nameX, top }, nameColor, entity.name.c_str(), nullptr, 0.0f, &clip);
}

// The entity with the StableId value 'id' as an entity slot shows it: its kind's icon, its name and its parent path as its
// location; the warning icon for an ID no entity of 'registry' has.
auto slotEntity(const world::Registry& registry, std::uint64_t id) -> SlotAsset
{
    auto label = entityRefLabel(registry, id);
    if (id == 0)
        return SlotAsset{ .name = std::move(label.text) };
    if (label.missing)
        return SlotAsset{ .id = id, .icon = theme::icons::warning, .name = std::move(label.text), .missing = true };
    const auto entity = registry.find(StableId{ id });
    const auto kind = entityKind(registry, entity);
    return SlotAsset{ .id = id, .icon = entityIcon(kind), .iconColor = entityIconColor(kind), .name = std::move(label.text), .location = parentPath(registry, entity) };
}

// The entities an entity slot's picker lists, and the search they were listed for.
struct EntityPickerList
{
    std::string filter;
    std::vector<SlotAsset> entities;
};

// An entity slot without a registry to name its entity by, read-only: "None", or the ID in hex. A 'mixed' slot shows
// "Mixed".
void drawEntityId(std::uint64_t id, bool mixed)
{
    const std::string shown = mixed ? std::string{ mixedText } : id == 0 ? std::string{ "None" }
                                                                         : std::format("{:016x}", id);
    ImGui::BeginDisabled();
    if (ImGui::BeginCombo("##value", shown.c_str(), ImGuiComboFlags_NoArrowButton))
        ImGui::EndCombo();
    ImGui::EndDisabled();
}

// The entity an entity slot names by its kind's icon and its name, "None", or "Missing" for an ID no entity of 'registry'
// (the edited world) has; and a picker of None and the registry's entities: a search above the list as in an asset slot's
// picker, the list by name, entities of one name with their parent path in a tooltip. An 'editable' slot takes a dropped
// hierarchy row; one that isn't is disabled, but its button still works. The button at its right calls 'select' with the
// entity named. A 'mixed' slot shows "Mixed" and its button is disabled. Without a registry the slot shows the ID, read-only.
auto drawEntitySlot(const reflect::Value& value, bool editable, bool mixed, const world::Registry* registry,
    const std::function<void(world::Entity)>& select) -> std::optional<reflect::Value>
{
    const auto current = as<std::uint64_t>(value);
    if (!registry)
    {
        drawEntityId(current, mixed);
        return std::nullopt;
    }

    static std::string s_filter;
    static EntityPickerList s_list;
    const SlotAsset shown = mixed ? SlotAsset{ .name = mixedText } : slotEntity(*registry, current);
    const ImGuiStyle& style = ImGui::GetStyle();
    const float fontSize = ImGui::GetFontSize();
    const float side = ImGui::GetFrameHeight();

    // The slot and its button are one item for the caller; only the slot is disabled when it isn't editable
    ImGui::BeginGroup();
    ImGui::BeginDisabled(!editable);
    ImDrawList* slotDrawList = ImGui::GetWindowDrawList();
    const ImVec2 slotMin = ImGui::GetCursorScreenPos();
    const float slotWidth = std::max(ImGui::CalcItemWidth() - side - style.ItemInnerSpacing.x, side);
    ImGui::SetNextItemWidth(slotWidth);
    ImGui::SetNextWindowSizeConstraints(ImVec2{ std::max(slotWidth, pickerMinWidth * fontSize), 0.0f }, ImVec2{ FLT_MAX, FLT_MAX });
    const bool open = ImGui::BeginCombo("##value", "", ImGuiComboFlags_NoArrowButton);
    slotDrawList->PushClipRect(slotMin, ImVec2{ slotMin.x + slotWidth, slotMin.y + side }, true);
    drawEntityLabel(slotDrawList, slotMin.x + style.FramePadding.x, slotMin.x + slotWidth - style.FramePadding.x, slotMin.y + style.FramePadding.y, shown);
    slotDrawList->PopClipRect();

    std::optional<reflect::Value> edited;
    if (!open && editable && ImGui::BeginDragDropTarget())
    {
        if (const auto dropped = acceptEntityPayload())
            edited = reflect::Value{ dropped->value };
        ImGui::EndDragDropTarget();
    }
    if (open)
    {
        const bool appearing = ImGui::IsWindowAppearing();
        if (appearing)
        {
            s_filter.clear();
            ImGui::SetKeyboardFocusHere();
        }
        ImGui::SetNextItemWidth(-FLT_MIN);
        const bool entered = searchField("##filter", "Search", s_filter, ImGuiInputTextFlags_EnterReturnsTrue);

        // Listed again only when the picker opens or the search changed: a played world can hold many entities
        if (appearing || s_list.filter != s_filter)
        {
            s_list = EntityPickerList{ .filter = s_filter };
            for (auto& choice : entityChoices(*registry, s_filter))
                s_list.entities.push_back(SlotAsset{ .id = choice.id.value, .icon = entityIcon(choice.kind), .iconColor = entityIconColor(choice.kind), .name = std::move(choice.name), .location = std::move(choice.path) });
        }
        if (entered && !s_filter.empty() && !s_list.entities.empty())
        {
            edited = reflect::Value{ s_list.entities.front().id };
            ImGui::CloseCurrentPopup();
        }

        // None comes first while there is no search
        const float scale = theme::scale();
        const float rowHeight = std::round(fontSize + 2.0f * pickerRowPadding * scale);
        const float rowGap = std::round(pickerRowGap * scale);
        const int noneRows = s_filter.empty() ? 1 : 0;
        const int count = static_cast<int>(s_list.entities.size()) + noneRows;
        const float listHeight = static_cast<float>(std::clamp(count, 1, pickerRows)) * (rowHeight + rowGap) - rowGap;
        if (ImGui::BeginChild("##entities", ImVec2{ 0.0f, listHeight }, ImGuiChildFlags_NavFlattened))
        {
            if (count == 0)
                ImGui::TextDisabled("No entity matches the search");

            static const SlotAsset none{ .name = "None" };
            const auto found = std::ranges::find(s_list.entities, current, &SlotAsset::id);
            const int currentIndex = current == 0 ? 0 : found != s_list.entities.end() ? static_cast<int>(found - s_list.entities.begin()) + noneRows
                                                                                       : -1;
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{ style.ItemSpacing.x, rowGap });
            ImGuiListClipper clipper; // Only the rows in view are drawn
            clipper.Begin(count, rowHeight + rowGap);
            if (appearing && currentIndex >= 0)
                clipper.IncludeItemByIndex(currentIndex);
            while (clipper.Step())
            {
                for (int index = clipper.DisplayStart; index < clipper.DisplayEnd; ++index)
                {
                    const SlotAsset& entity = index < noneRows ? none : s_list.entities[static_cast<std::size_t>(index - noneRows)];
                    ImGui::PushID(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(entity.id)));
                    if (pickerRow(entity, entity.id == current, rowHeight))
                        edited = reflect::Value{ entity.id };
                    if (appearing && index == currentIndex)
                        ImGui::SetScrollHereY(0.5f);
                    ImGui::PopID();
                }
            }
            ImGui::PopStyleVar();
        }
        ImGui::EndChild();
        ImGui::EndCombo();
    }
    ImGui::EndDisabled();
    const std::string id = std::format("ID {:016x}", current);
    if (mixed)
        ImGui::SetItemTooltip("Different entities");
    else if (current == 0)
        ImGui::SetItemTooltip("No entity");
    else if (shown.missing)
        ImGui::SetItemTooltip("No entity has the %s", id.c_str());
    else if (shown.location.empty())
        ImGui::SetItemTooltip("%s", id.c_str());
    else
        ImGui::SetItemTooltip("%s\n%s", shown.location.c_str(), id.c_str());

    // The button selects the entity named and frames it
    ImGui::SameLine(0.0f, style.ItemInnerSpacing.x);
    const auto target = mixed || current == 0 ? world::Entity{} : registry->find(StableId{ current });
    ImGui::BeginDisabled(!target || !select);
    if (ImGui::Button(theme::icons::focus, ImVec2{ side, side }))
        select(target);
    ImGui::SetItemTooltip("Select and frame it");
    ImGui::EndDisabled();
    ImGui::EndGroup();
    return edited;
}

// The row's widget for 'value', showing the 'mixed' elements as mixed; the new value and the elements the edit wrote
// when it was edited this frame.
auto drawValue(const reflect::TypeInfo& type, const PropertyRow& row, const reflect::Value& value, const assets::AssetDatabase& database, bool editable,
    VectorElements mixed = VectorElements::None, const world::Registry* registry = nullptr, const std::function<void(world::Entity)>& select = {},
    const std::function<void(std::uint64_t document)>& openDocument = {}) -> std::optional<EditedValue>
{
    switch (row.widget)
    {
    case PropertyWidget::Checkbox:
    {
        // A click on a mixed checkbox checks it
        bool checked = mixed == VectorElements::None && as<bool>(value);
        ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, mixed != VectorElements::None);
        const bool clicked = ImGui::Checkbox("##value", &checked);
        ImGui::PopItemFlag();
        return clicked ? std::optional{ EditedValue{ .value = reflect::Value{ checked } } } : std::nullopt;
    }
    case PropertyWidget::Drag:
    case PropertyWidget::Slider: return drawNumber(type, row, value, mixed);
    case PropertyWidget::Angle: return whole(drawAngle(row, value, mixed != VectorElements::None));
    case PropertyWidget::Color: return whole(drawColor(row, value, mixed != VectorElements::None));
    case PropertyWidget::Rotation: return whole(drawRotation(row, value, mixed != VectorElements::None));
    case PropertyWidget::Combo: return whole(drawCombo(row, value, mixed != VectorElements::None));
    case PropertyWidget::Text: return whole(drawText(value, mixed != VectorElements::None));
    case PropertyWidget::MultilineText: return whole(drawMultilineText(value, mixed != VectorElements::None));
    case PropertyWidget::AssetSlot: return whole(drawAssetSlot(row, value, database, editable, mixed != VectorElements::None, openDocument));
    case PropertyWidget::EntitySlot: return whole(drawEntitySlot(value, editable, mixed != VectorElements::None, registry, select));
    }
    return std::nullopt;
}

// The types whose advanced rows the property grid shows, by name: kept for the session, not saved.
std::set<std::string, std::less<>> s_advancedShown;

// The label column's share of a section's width: at least, and at most for a long label.
constexpr float labelMinShare{ 0.3f };
constexpr float labelMaxShare{ 0.4f };

// The entities a section edits: the active one first (the reference for the values shown, the order and Copy), the
// script of a single entity, and the most restrictive access among them.
struct SectionTarget
{
    std::span<const world::Entity> entities;
    std::optional<std::size_t> scriptIndex;
    EntityAccess access{ EntityAccess::Plain };

    [[nodiscard]] auto entity() const -> world::Entity { return entities.front(); }
    [[nodiscard]] auto several() const -> bool { return entities.size() > 1; }
};

// The registered fields of 'object' (the active entity's component or script of 'type') as a two-column property grid,
// the 'overridden' ones marked, the 'mixed' ones shown as mixed and the 'inactive' ones left out. Each edit is recorded in
// the undo stack, on every entity of 'target' as one entry; a widget still being dragged or typed in extends one entry.
void drawFields(const reflect::TypeInfo& type, void* object, const SectionTarget& target, bool readOnly,
    std::span<const std::string> overridden, std::span<const MixedField> mixed, std::span<const std::string> inactive, EditorContext& editor, FrameContext& frame)
{
    const auto edit = [&](const PropertyRow& row, const reflect::Value& value, VectorElements elements, bool active) {
        // Only an asset slot loads what it names
        auto edits = editWorld(editor, frame);
        if (row.widget != PropertyWidget::AssetSlot)
            edits.prepare = {};
        auto written = target.several() ? editField(edits, editor.undoStack(), target.entities, type, row.field->name, value, elements, active)
                                        : editField(edits, editor.undoStack(), target.entity(), type, target.scriptIndex, row.field->name, value, active);
        if (!written)
            log::warn("Cannot set {}.{}: {}", type.name, row.field->name, describe(written.error()));
    };
    // An entity slot's button selects the entity it names and frames it, as Focus does
    const auto select = [&editor](world::Entity entity) {
        editor.select(entity);
        editor.requestFocus();
    };
    // A canvas's document opens in the UI Document panel
    const auto openDocument = [&editor](std::uint64_t document) { editor.requestOpenUiDocument(document); };
    drawPropertyGrid(type, object, readOnly, projectDatabase(frame.assets), edit, [&] { editor.undoStack().seal(); }, overridden, mixed, inactive, &editor.world()->registry(), select, openDocument);
}
}

auto drawPropertyValue(const reflect::TypeInfo& type, const PropertyRow& row, const reflect::Value& value,
    const assets::AssetDatabase& database, bool editable) -> std::optional<reflect::Value>
{
    auto edited = drawValue(type, row, value, database, editable);
    return edited ? std::optional{ std::move(edited->value) } : std::nullopt;
}

void drawPropertyGrid(const reflect::TypeInfo& type, const void* object, bool readOnly, const assets::AssetDatabase& database,
    const std::function<void(const PropertyRow& row, const reflect::Value& value, VectorElements elements, bool active)>& edit,
    const std::function<void()>& released, std::span<const std::string> overridden, std::span<const MixedField> mixed,
    std::span<const std::string> inactive, const world::Registry* registry, const std::function<void(world::Entity)>& select,
    const std::function<void(std::uint64_t document)>& openDocument, const std::function<void(const std::string& group)>& groupHeader)
{
    // A field that means nothing for one of the edited objects (a sphere Collider's half extents) has no row
    auto rows = drawOrder(propertyRows(type));
    std::erase_if(rows, [&](const PropertyRow& row) { return !type.isActive(object, *row.field) || std::ranges::contains(inactive, row.field->name); });
    // The values take most of the width (three axes share a row): the labels get what their widest needs, at least
    // labelMinShare of the width so the sections line up, and at most labelMaxShare. Hidden advanced rows count too, so
    // the Advanced toggle doesn't move the values.
    float widest = 0.0f;
    for (const auto& row : rows)
        widest = std::max(widest, ImGui::CalcTextSize(row.label.c_str()).x);
    const float width = ImGui::GetContentRegionAvail().x;
    const float labelWidth = std::clamp(widest + 2.0f * ImGui::GetStyle().CellPadding.x, labelMinShare * width, labelMaxShare * width);

    // Advanced rows only on request, except one whose value differs from the default on any edited object: on the
    // reference, or mixed (the values differ among themselves, so not all are the default). A type that cannot be
    // created hides none.
    const bool hasAdvanced = std::ranges::any_of(type.fields, [](const reflect::FieldInfo& field) { return field.meta.advanced; });
    bool showAdvanced = s_advancedShown.contains(type.name);
    if (hasAdvanced && !showAdvanced)
    {
        const auto defaults = type.create();
        std::erase_if(rows, [&](const PropertyRow& row) {
            if (!row.advanced || !defaults || std::ranges::contains(mixed, row.field->name, &MixedField::field))
                return false;
            return differingElements(row.field->getter(object), row.field->getter(defaults->get())) == VectorElements::None;
        });
    }

    // A block of rows per group, under its sub-header (none for a group whose rows are all hidden: it has none here),
    // each block a table of its own, the label column the same width in all of them. A group's table is named by the
    // group, so rows hidden or shown before it don't rename it.
    bool tableOpen = false;
    int ungroupedBlocks = 0;
    for (std::size_t i = 0; i < rows.size(); ++i)
    {
        const auto& row = rows[i];
        if (i == 0 || row.group != rows[i - 1].group)
        {
            if (tableOpen)
                ImGui::EndTable();
            if (!row.group.empty())
            {
                ImGui::PushStyleColor(ImGuiCol_Text, theme::textDim);
                ImGui::SeparatorText(row.group.c_str());
                ImGui::PopStyleColor();
                if (groupHeader)
                    groupHeader(row.group);
            }
            else if (i > 0)
            {
                ImGui::Separator(); // The ungrouped rows after a group don't belong to it
            }
            const std::string tableId = row.group.empty() ? std::format("##fields{}", ungroupedBlocks++) : std::format("##group {}", row.group);
            tableOpen = ImGui::BeginTable(tableId.c_str(), 2, ImGuiTableFlags_SizingStretchProp);
            if (tableOpen)
            {
                ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthFixed, labelWidth);
                ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);
            }
        }
        if (!tableOpen)
            continue;

        ImGui::PushID(row.field->name.c_str());
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        const bool isOverridden = std::ranges::contains(overridden, row.field->name);
        if (isOverridden)
        {
            // A bar at the row's left edge, in the cell's padding, the height of the value's frame
            const ImVec2 position = ImGui::GetCursorScreenPos();
            const float barWidth = std::max(1.0f, std::round(2.0f * theme::scale()));
            const float left = position.x - ImGui::GetStyle().CellPadding.x;
            ImGui::GetWindowDrawList()->AddRectFilled(ImVec2{ left, position.y }, ImVec2{ left + barWidth, position.y + ImGui::GetFrameHeight() }, theme::packed(theme::accent));
        }
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted(row.label.c_str());
        if (!row.field->meta.tooltip.empty())
            ImGui::SetItemTooltip("%s%s", row.field->meta.tooltip.c_str(), isOverridden ? "\nOverridden by this instance" : "");
        else if (isOverridden)
            ImGui::SetItemTooltip("Overridden by this instance");

        ImGui::TableNextColumn();
        ImGui::SetNextItemWidth(-FLT_MIN);
        // An entity slot disables only its own field: its button still selects what a read-only reference names
        ImGui::BeginDisabled((readOnly || row.readOnly) && row.widget != PropertyWidget::EntitySlot);
        const auto current = row.field->getter(object);
        const auto mix = std::ranges::find(mixed, row.field->name, &MixedField::field);
        const auto edited = drawValue(type, row, current, database, !readOnly && !row.readOnly, mix != mixed.end() ? mix->elements : VectorElements::None, registry, select, openDocument);
        const bool active = ImGui::IsItemActive();
        const bool deactivated = ImGui::IsItemDeactivated();
        ImGui::EndDisabled();
        if (edited)
            edit(row, edited->value, edited->elements, active);
        if (deactivated && released)
            released();
        ImGui::PopID();
    }
    if (tableOpen)
        ImGui::EndTable();

    // One toggle per type, for every object of it the grid draws
    if (hasAdvanced)
    {
        ImGui::PushID(type.name.c_str());
        ImGui::PushStyleColor(ImGuiCol_Text, theme::textDim);
        if (ImGui::Checkbox("Advanced", &showAdvanced))
        {
            if (showAdvanced)
                s_advancedShown.insert(type.name);
            else
                s_advancedShown.erase(type.name);
        }
        ImGui::PopStyleColor();
        ImGui::SetItemTooltip("Shows the rarely tuned fields; one changed from its default shows either way");
        ImGui::PopID();
    }
}

namespace
{
// The Add menu's items: 'types' (sorted by category) as selectable rows, under a heading per category when
// 'categories'. 'highlighted' (the first match) is drawn selected. The type clicked this frame, if any.
auto drawTypeGroups(std::span<const reflect::TypeInfo* const> types, const reflect::TypeInfo* highlighted, bool categories) -> const reflect::TypeInfo*
{
    const reflect::TypeInfo* picked = nullptr;
    const std::string* category = nullptr;
    for (const auto* type : types)
    {
        if (categories && (!category || *category != type->meta.category))
        {
            category = &type->meta.category;
            ImGui::SeparatorText(category->empty() ? "General" : category->c_str());
        }
        const std::string label = std::format("{} {}", componentIcon(*type), type->displayName());
        ImGui::PushID(type->name.c_str());
        if (ImGui::Selectable(label.c_str(), type == highlighted))
            picked = type;
        ImGui::PopID();
    }
    return picked;
}

// A square "more" button (three dots) of 'side' at the cursor: true when clicked. 'id' is unique among the window's items.
auto menuButton(const char* id, float side) -> bool
{
    const bool pressed = ImGui::InvisibleButton(id, ImVec2{ side, side });
    const ImVec2 min = ImGui::GetItemRectMin();
    const ImVec2 max = ImGui::GetItemRectMax();
    auto* drawList = ImGui::GetWindowDrawList();
    if (ImGui::IsItemHovered() || ImGui::IsItemActive())
        drawList->AddRectFilled(min, max, ImGui::GetColorU32(ImGui::IsItemActive() ? ImGuiCol_ButtonActive : ImGuiCol_ButtonHovered), ImGui::GetStyle().FrameRounding);
    const float radius = std::max(1.0f, std::round(side * 0.075f));
    const float spacing = radius * 3.0f;
    const ImVec2 center{ (min.x + max.x) * 0.5f, (min.y + max.y) * 0.5f };
    for (int i = -1; i <= 1; ++i)
        drawList->AddCircleFilled(ImVec2{ center.x, center.y + static_cast<float>(i) * spacing }, radius, ImGui::GetColorU32(ImGuiCol_Text));
    return pressed;
}

// What a section's menu asks for.
enum class SectionAction
{
    None,
    Remove, ///< Remove the component, detach the script
};

// Whether the fields of a section of an entity with 'access' are read-only: those of a scene instance's entity are
// overridable, except its scripts'.
auto fieldsReadOnly(EntityAccess access, std::optional<std::size_t> scriptIndex) -> bool
{
    return access == EntityAccess::Locked || (access == EntityAccess::Overridable && scriptIndex);
}

// The menu of a section: Reset, Copy, Paste, Revert Overrides (for a single scene instance's entity) and Remove (Detach
// for a script), applied to the component or script 'type' of the target's entities; Copy copies the active one's at
// 'object'. Reset, Paste and Revert are one undo entry each.
auto drawSectionMenu(const reflect::TypeInfo& type, void* object, const SectionTarget& target, std::span<const std::string> overridden,
    EditorContext& editor, FrameContext& frame) -> SectionAction
{
    auto action = SectionAction::None;
    if (!ImGui::BeginPopup("##section"))
        return action;

    const auto entity = target.entity();
    const auto scriptIndex = target.scriptIndex;
    const auto access = target.access;
    const bool readOnly = fieldsReadOnly(access, scriptIndex);
    const bool hasFields = !type.fields.empty();
    if (ImGui::MenuItem("Reset", nullptr, false, !readOnly && hasFields))
    {
        auto reset = target.several() ? resetFields(editWorld(editor, frame), editor.undoStack(), target.entities, type)
                                      : resetFields(editWorld(editor, frame), editor.undoStack(), entity, type, scriptIndex);
        if (!reset)
            log::warn("Cannot reset {}: {}", type.name, describe(reset.error()));
    }
    if (ImGui::MenuItem("Copy", nullptr, false, hasFields))
    {
        if (auto text = componentToText(type, object))
            ImGui::SetClipboardText(text->c_str());
        else
            log::warn("{}", describe(text.error()));
    }
    const char* clipboard = ImGui::GetClipboardText();
    const bool pastable = !readOnly && hasFields && clipboard && componentFromText(type, clipboard).has_value();
    if (ImGui::MenuItem("Paste", nullptr, false, pastable))
    {
        auto pasted = target.several() ? pasteFields(editWorld(editor, frame), editor.undoStack(), target.entities, type, clipboard)
                                       : pasteFields(editWorld(editor, frame), editor.undoStack(), entity, type, scriptIndex, clipboard);
        if (!pasted)
            log::warn("Cannot paste {}: {}", type.name, describe(pasted.error()));
    }
    if (access == EntityAccess::Overridable && !scriptIndex && !target.several() && ImGui::MenuItem("Revert Overrides", nullptr, false, !overridden.empty()))
    {
        if (auto reverted = revertOverrides(editWorld(editor, frame), editor.undoStack(), entity, type); !reverted)
            log::warn("Cannot revert {}: {}", type.name, describe(reverted.error()));
    }
    ImGui::Separator();
    // A scene instance's entities keep the components of its scene, and its holder the link to it (Unpack or Delete ends that)
    const bool removable = access == EntityAccess::Plain && !type.meta.required && !isInstanceLink(type);
    if (ImGui::MenuItem(scriptIndex ? "Detach" : "Remove", nullptr, false, removable))
        action = SectionAction::Remove;
    ImGui::EndPopup();
    return action;
}

// The width of the open chevron's ink, as a share of the font size (Lucide's chevron-down spans 0.58 of its em).
constexpr float chevronShare{ 0.6f };

// A header per type: open with its fields, a leaf for a tag (no fields), a right click opening its menu. 'object' is the
// active entity's component or script; the target's other entities have the component too. Returns false when the menu
// asked to remove the component or detach the script.
auto drawSection(const reflect::TypeInfo& type, void* object, const SectionTarget& target, EditorContext& editor, FrameContext& frame) -> bool
{
    // ImGui's header in the controls' grey, its own label and triangle invisible: the chevron, the icon and the name
    // are drawn over it. Identified by the name (the ID stack holds the type), so its open state stays.
    const std::string id = std::format("###{}", type.displayName());
    const bool leaf = type.fields.empty();
    const ImGuiTreeNodeFlags flags = (leaf ? ImGuiTreeNodeFlags_Leaf : ImGuiTreeNodeFlags_DefaultOpen);
    const float left = ImGui::GetCursorScreenPos().x;
    ImGui::PushStyleColor(ImGuiCol_Header, theme::bgFrame);
    ImGui::PushStyleColor(ImGuiCol_HeaderHovered, theme::bgFrameHover);
    ImGui::PushStyleColor(ImGuiCol_HeaderActive, theme::bgFrameActive);
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4{ 0.0f, 0.0f, 0.0f, 0.0f });
    const bool open = ImGui::CollapsingHeader(id.c_str(), flags);
    ImGui::PopStyleColor(4);
    const bool menuRequested = ImGui::IsItemClicked(ImGuiMouseButton_Right);
    const ImVec2 min = ImGui::GetItemRectMin();

    // Each in a slot of its own, the same gap apart: the chevron's as wide as its open ink (the closed one is narrower,
    // centered in it), the icon's its advance (the icons' ink is centered in it), so the names line up across the
    // sections and don't move as one opens. A tag's section has no chevron; its slot stays empty.
    const ImGuiStyle& style = ImGui::GetStyle();
    const float fontSize = ImGui::GetFontSize();
    const float gap = style.ItemInnerSpacing.x;
    const float chevronSlot = std::round(chevronShare * fontSize);
    const float textY = min.y + style.FramePadding.y;
    const float chevronX = left + style.FramePadding.x;
    const float iconX = chevronX + chevronSlot + gap;
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    const ImU32 textColor = theme::packed(theme::text);
    if (!leaf)
        drawList->AddText(ImVec2{ std::round(chevronX + (chevronSlot - fontSize) * 0.5f), textY }, textColor, open ? theme::icons::expanded : theme::icons::collapsed);
    drawList->AddText(ImVec2{ iconX, textY }, textColor, componentIcon(type));
    const std::string name{ type.displayName() };
    drawList->AddText(ImVec2{ iconX + fontSize + gap, textY }, textColor, name.c_str());

    if (menuRequested)
        ImGui::OpenPopup("##section");
    // The fields any of the entities' holders override, those whose values differ between the entities, and those
    // inactive on one of them
    auto& registry = editor.world()->registry();
    std::vector<std::string> overridden;
    std::vector<MixedField> mixed;
    std::vector<std::string> inactive;
    if (!target.scriptIndex)
    {
        for (const auto entity : target.entities)
        {
            for (auto& field : overriddenFields(registry, entity, type.name))
            {
                if (!std::ranges::contains(overridden, field))
                    overridden.push_back(std::move(field));
            }
        }
    }
    if (target.several())
    {
        const auto* storage = type.attachment<world::ComponentStorage>();
        std::vector<const void*> objects;
        for (const auto entity : target.entities)
            objects.push_back(storage->find(registry, entity));
        mixed = mixedFields(type, objects);
        inactive = inactiveFields(type, objects);
    }
    const auto action = drawSectionMenu(type, object, target, overridden, editor, frame);

    if (open)
        drawFields(type, object, target, fieldsReadOnly(target.access, target.scriptIndex), overridden, mixed, inactive, editor, frame);
    ImGui::Spacing();
    return action != SectionAction::Remove;
}

// The selected entity: its name (the ID in a tooltip), its registered components and its scripts, each generated from
// the type registry, and the Add menu. Of several selected entities, the components they share, with the fields whose
// values differ shown as mixed, edited on all of them. Edits apply directly: the panel runs at the frame's safe point.
// While the selected controls of a UI document changed last (EditorContext::inspected), it shows them instead.
class InspectorPanel final : public Panel
{
public:
    InspectorPanel() { setOpen(true); }

    [[nodiscard]] auto name() const -> std::string_view override { return panels::inspector; }
    [[nodiscard]] auto icon() const -> const char* override { return theme::icons::inspector; }
    [[nodiscard]] auto placement() const -> Placement override { return Placement::Column; }

    void draw(EditorContext& editor, FrameContext& frame) override
    {
        if (editor.inspected() == Inspected::Controls)
        {
            drawControls(editor, frame);
            return;
        }
        const auto entity = editor.selectedEntity();
        if (!entity)
        {
            drawCenteredHint("Select an entity in the Hierarchy or the viewport");
            return;
        }

        auto& registry = editor.world()->registry();
        // The selected entities that exist, the active one first: the reference for the values shown, the order and Copy
        std::vector<world::Entity> entities{ entity };
        for (const auto id : editor.selection().ids())
        {
            if (const auto selected = registry.find(id); selected && selected != entity)
                entities.push_back(selected);
        }

        ImGui::PushID(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(registry.get<StableId>(entity).value)));
        // A scene instance's entities are not saved (the holder's SceneInstance recreates them): only their component
        // fields can be edited, as overrides the holder keeps, and not even those inside a nested instance
        const SectionTarget target{ .entities = entities, .access = commonAccess(registry, entities) };
        if (target.several())
            drawSeveralHeader(target, editor);
        else
            drawHeader(registry, entity, target.access, editor, frame);
        drawComponents(registry, target, editor, frame);
        if (!target.several()) // Scripts belong to one entity
            drawScripts(registry, entity, target.access, editor, frame);
        if (target.several() || target.access == EntityAccess::Plain)
            drawAddMenu(registry, target, editor, frame);
        ImGui::PopID();
    }

private:
    // The selected controls of a UI document: a header, and the property grid of their type (of the registered Control
    // type for several types), the fields whose values differ shown as mixed. Edits are recorded as control field edits,
    // a drag over several controls one undo entry.
    void drawControls(EditorContext& editor, FrameContext& frame)
    {
        const auto& selection = editor.controlSelection();
        auto* document = editor.uiDocuments().find(selection.document());
        const auto active = selection.active();
        ui::Control* activeControl = document && active ? document->tree().find(*active) : nullptr;
        if (!activeControl)
        {
            (void)editor.takeRenameRequest(); // No name to edit
            drawCenteredHint("Select a control in the UI Document panel or, in UI mode, the viewport");
            return;
        }
        // The selected controls that exist, the active one first: the reference for the values shown
        std::vector<ui::Control*> controls{ activeControl };
        std::vector<ui::ControlId> ids{ *active };
        for (const auto id : selection.controls())
        {
            if (auto* control = document->tree().find(id); control && control != activeControl)
            {
                controls.push_back(control);
                ids.push_back(id);
            }
        }

        // Of one type, that type's fields read from the control object itself; of several, the Control type's, which
        // takes each as a ui::Control*
        const auto typeOf = [&frame](const ui::Control& control) { return frame.types.find(std::type_index{ typeid(control) }); };
        const reflect::TypeInfo* own = typeOf(*activeControl);
        const bool oneType = std::ranges::all_of(controls, [&](const ui::Control* control) { return typeOf(*control) == own; });
        const reflect::TypeInfo* type = oneType ? own : frame.types.find<ui::Control>();

        ImGui::PushID(reinterpret_cast<const void*>(static_cast<std::uintptr_t>(document->asset() ^ active->value)));
        if (controls.size() > 1)
            drawControlsHeader(controls.size(), type);
        else
            drawControlHeader(*document, *activeControl, own, editor, frame);
        if (!type || type->category != reflect::TypeCategory::Control)
        {
            ImGui::TextWrapped("The control's type is not registered as a control: its fields can't be shown.");
            ImGui::PopID();
            return;
        }

        std::vector<const void*> objects;
        for (const auto* control : controls)
            objects.push_back(oneType ? dynamic_cast<const void*>(control) : static_cast<const void*>(control));
        const auto mixed = mixedFields(*type, objects);
        const auto inactive = inactiveFields(*type, objects);
        const auto edit = [&](const PropertyRow& row, const reflect::Value& value, VectorElements elements, bool widgetActive) {
            if (auto written = editControlFields(editWorld(editor, frame), editor.undoStack(), document->asset(), ids, row.field->name, value, elements, widgetActive); !written)
                log::warn("Cannot set {}.{} in '{}': {}", type->name, row.field->name, document->fileName(), describe(written.error()));
        };
        // The Layout group's anchor presets, above its anchor fields
        const auto groupHeader = [&](const std::string& group) {
            if (group == "Layout")
                drawAnchorsButton(*document, *activeControl, editor, frame);
        };
        drawPropertyGrid(*type, objects.front(), false, projectDatabase(frame.assets), edit, [&] { editor.undoStack().seal(); }, {}, mixed, inactive, nullptr, {}, {}, groupHeader);
        if (controls.size() == 1) // Override sets of several controls differ: they are edited one control at a time
            drawThemeOverrides(*document, *activeControl, editor, frame);
        ImGui::PopID();
    }

    // The active control's own theme overrides (ui::Control::themeOverrides), one state at a time: a row per property the
    // state sets, with a menu that removes it, a style box's fields under its row, and the Add Override menu with the
    // names the themes have for the control's type. Each change is one ControlThemeEdit of the whole set; a drag extends
    // one. The edit is recorded after the rows are drawn, since it replaces the maps they read.
    void drawThemeOverrides(const EditedUiDocument& document, const ui::Control& control, EditorContext& editor, FrameContext& frame)
    {
        ImGui::PushStyleColor(ImGuiCol_Text, theme::textDim);
        ImGui::SeparatorText("Theme Overrides");
        ImGui::PopStyleColor();
        ImGui::PushID("##themeOverrides");

        // The state picker, each state with the number of properties it sets
        const auto setCount = [&control](ui::ControlState state) { return setThemeOverrides(control.themeOverrides()[state]).size(); };
        const auto stateLabel = [&](ui::ControlState state) {
            const auto count = setCount(state);
            return count == 0 ? std::string{ controlStateName(state) } : std::format("{} ({})", controlStateName(state), count);
        };
        ImGui::AlignTextToFramePadding();
        ImGui::TextUnformatted("State");
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-FLT_MIN);
        if (ImGui::BeginCombo("##state", stateLabel(m_themeState).c_str()))
        {
            for (const auto state : controlStates)
            {
                if (ImGui::Selectable(stateLabel(state).c_str(), state == m_themeState))
                    m_themeState = state;
                if (state == m_themeState)
                    ImGui::SetItemDefaultFocus();
            }
            ImGui::EndCombo();
        }
        ImGui::SetItemTooltip("The state whose overrides are shown; a state without one takes the Normal state's");
        const auto state = m_themeState;
        if (state == ui::ControlState::Hover || state == ui::ControlState::Pressed || state == ui::ControlState::Focused)
            drawHint("Canvases take no input in edit mode: the viewport doesn't show this state.");
        else if (state == ui::ControlState::Disabled && !control.disabled())
            drawHint("The viewport shows this state while the control's Disabled field is set.");

        std::optional<ui::ThemeStates> changed; // The new set, recorded after the rows
        bool continuous = false;
        bool released = false;
        const auto change = [&](ui::ThemeStates overrides) {
            changed = std::move(overrides);
            continuous = ImGui::IsItemActive();
        };
        const auto& database = projectDatabase(frame.assets);
        const ui::ThemeProperties& properties = control.themeOverrides()[state];
        const auto set = setThemeOverrides(properties);
        if (set.empty())
            ImGui::TextDisabled("This state sets no property: the control's themes give them all.");
        else if (ImGui::BeginTable("##overrides", 3, ImGuiTableFlags_SizingStretchProp))
        {
            ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthFixed, labelMaxShare * ImGui::GetContentRegionAvail().x);
            ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);
            ImGui::TableSetupColumn("Menu", ImGuiTableColumnFlags_WidthFixed, ImGui::GetFrameHeight());
            for (const auto& property : set)
            {
                ImGui::PushID(static_cast<int>(property.kind));
                ImGui::PushID(property.name.c_str());
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::AlignTextToFramePadding();
                const std::string label = themeOverrideLabel(property);
                ImGui::TextUnformatted(label.c_str());
                if (!property.name.empty())
                    ImGui::SetItemTooltip("%s", property.name.c_str());

                ImGui::TableNextColumn();
                ImGui::SetNextItemWidth(-FLT_MIN);
                const ui::StyleBox* box = property.kind == ThemeOverrideKind::StyleBox ? &properties.styleBoxes.at(property.name) : nullptr;
                if (box)
                {
                    // The kind of box: a change starts the other kind afresh, keeping the content margins
                    const bool textured = std::holds_alternative<ui::TextureStyleBox>(*box);
                    if (ImGui::BeginCombo("##kind", textured ? "Texture" : "Flat"))
                    {
                        for (const bool kind : { false, true })
                        {
                            if (ImGui::Selectable(kind ? "Texture" : "Flat", kind == textured) && kind != textured)
                            {
                                auto overrides = control.themeOverrides();
                                overrides[state].styleBoxes[property.name] = withStyleBoxKind(*box, kind);
                                change(std::move(overrides));
                                continuous = false;
                            }
                        }
                        ImGui::EndCombo();
                    }
                    ImGui::SetItemTooltip("Flat: a rounded rectangle with a border and a shadow. Texture: a nine-slice texture.");
                }
                else if (const auto* field = themeValueField(property.kind))
                {
                    const auto row = propertyRow(*field);
                    const auto value = themeOverrideValue(properties, property);
                    if (const auto edited = value ? drawPropertyValue(themeValueType(), row, *value, database, true) : std::nullopt)
                    {
                        auto overrides = control.themeOverrides();
                        if (setThemeOverrideValue(overrides[state], property, *edited))
                            change(std::move(overrides));
                    }
                    released |= ImGui::IsItemDeactivated();
                }

                ImGui::TableNextColumn();
                if (theme::iconButton(theme::icons::rowMenu, "##menu"))
                    ImGui::OpenPopup("##row");
                if (ImGui::BeginPopup("##row"))
                {
                    if (ImGui::MenuItem("Remove"))
                    {
                        change(withoutThemeOverride(control.themeOverrides(), state, property));
                        continuous = false;
                    }
                    ImGui::EndPopup();
                }
                if (box)
                    released |= drawStyleBoxFields(control, state, property.name, *box, database, change);
                ImGui::PopID();
                ImGui::PopID();
            }
            ImGui::EndTable();
        }
        drawAddOverride(control, state, frame, change);
        ImGui::PopID();

        if (changed)
        {
            if (auto edited = editControlTheme(editWorld(editor, frame), editor.undoStack(), document.asset(), control.id(), std::move(*changed), continuous); !edited)
                log::warn("Cannot set the theme overrides of '{}' in '{}': {}", control.name(), document.fileName(), describe(edited.error()));
        }
        if (released)
            editor.undoStack().seal();
    }

    // A style box override's fields, a row each under its row, through the registered type of its kind. An edit writes a
    // copy of the overrides with 'change'. Whether a field's widget was let go.
    template<class Change>
    static auto drawStyleBoxFields(const ui::Control& control, ui::ControlState state, const std::string& name, const ui::StyleBox& box,
        const assets::AssetDatabase& database, const Change& change) -> bool
    {
        const bool textured = std::holds_alternative<ui::TextureStyleBox>(box);
        const reflect::TypeInfo& type = textured ? textureStyleBoxType() : flatStyleBoxType();
        const void* object = std::visit([](const auto& kind) -> const void* { return &kind; }, box);
        bool released = false;
        for (const auto& field : type.fields)
        {
            ImGui::PushID(field.name.c_str());
            ImGui::TableNextRow();
            ImGui::TableNextColumn();
            ImGui::Indent();
            ImGui::AlignTextToFramePadding();
            ImGui::PushStyleColor(ImGuiCol_Text, theme::textDim);
            const auto row = propertyRow(field);
            ImGui::TextUnformatted(row.label.c_str());
            ImGui::PopStyleColor();
            if (!field.meta.tooltip.empty())
                ImGui::SetItemTooltip("%s", field.meta.tooltip.c_str());
            ImGui::Unindent();

            ImGui::TableNextColumn();
            ImGui::SetNextItemWidth(-FLT_MIN);
            if (const auto edited = drawPropertyValue(type, row, field.getter(object), database, true))
            {
                auto overrides = control.themeOverrides();
                auto& copy = overrides[state].styleBoxes.at(name);
                void* target = std::visit([](auto& kind) -> void* { return &kind; }, copy);
                if (auto written = field.setter(target, *edited); written)
                    change(std::move(overrides));
            }
            released |= ImGui::IsItemDeactivated();
            ImGui::TableNextColumn();
            ImGui::PopID();
        }
        return released;
    }

    // The Add Override button and its menu: what addableThemeOverrides offers for the state, by kind. A property added
    // starts at the value the control gets now.
    template<class Change>
    void drawAddOverride(const ui::Control& control, ui::ControlState state, FrameContext& frame, const Change& change)
    {
        ImGui::Spacing();
        const std::string label = std::format("{} Add Override", theme::icons::create);
        if (ImGui::Button(label.c_str(), ImVec2{ -FLT_MIN, 0.0f }))
            ImGui::OpenPopup("##addOverride");
        ImGui::SetNextWindowSizeConstraints(ImVec2{ ImGui::GetItemRectSize().x, 0.0f }, ImVec2{ FLT_MAX, ImGui::GetTextLineHeightWithSpacing() * 20.0f });
        ImGui::SetNextWindowPos(ImVec2{ ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y }, ImGuiCond_Appearing); // Under the button, as wide as it
        if (!ImGui::BeginPopup("##addOverride"))
            return;

        // The control's nearest theme that is loaded: the edited tree's references have no slots, so they are looked up,
        // and held until the menu opens again, so a theme no canvas holds stays loaded for the next time
        std::vector<assets::AssetRef<ui::Theme>> held;
        const auto ready = [&](const assets::AssetRef<ui::Theme>& theme) -> const ui::Theme* {
            held.push_back(frame.assets.request<ui::Theme>(theme.id()));
            return held.back().get();
        };
        const ui::Theme* nearest = nearestReadyTheme(control, ready);
        if (!nearest && std::ranges::any_of(held, [](const auto& theme) { return theme.get() == nullptr; }))
            ImGui::TextDisabled("Loading the control's theme...");
        m_heldThemes = std::move(held);
        const auto addable = addableThemeOverrides(control, nearest, state);
        std::optional<ThemeOverrideKind> heading;
        for (const auto& property : addable)
        {
            const auto group = property.kind == ThemeOverrideKind::FontSize ? ThemeOverrideKind::Font : property.kind;
            if (heading != group)
            {
                heading = group;
                ImGui::SeparatorText(group == ThemeOverrideKind::Color ? "Colors" : group == ThemeOverrideKind::Constant ? "Constants"
                                                                                : group == ThemeOverrideKind::StyleBox   ? "Style Boxes"
                                                                                                                         : "Font");
            }
            ImGui::PushID(static_cast<int>(property.kind));
            const std::string item = themeOverrideLabel(property);
            if (ImGui::Selectable(item.c_str()))
                change(withThemeOverride(control, nearest, state, property));
            if (!property.name.empty())
                ImGui::SetItemTooltip("%s", property.name.c_str());
            ImGui::PopID();
        }
        ImGui::EndPopup();
    }

    // A dimmed, wrapped note under the state picker.
    static void drawHint(const char* text)
    {
        ImGui::PushStyleColor(ImGuiCol_Text, theme::textMuted);
        ImGui::TextWrapped("%s", text);
        ImGui::PopStyleColor();
    }

    ui::ControlState m_themeState{ ui::ControlState::Normal }; // The state the Theme Overrides section shows
    std::vector<assets::AssetRef<ui::Theme>> m_heldThemes;     // The themes the Add Override menu last looked up

    // The Anchors button and its popup: an anchor preset for the selected roots that no container places
    // (draggedControls). Each keeps the rectangle a canvas of the edit world shows it at; for a document no canvas shows
    // (or a canvas not laid out), the offsets stay.
    static void drawAnchorsButton(const EditedUiDocument& document, const ui::Control& active, EditorContext& editor, FrameContext& frame)
    {
        const auto controls = draggedControls(document.tree(), editor.controlSelection());
        ImGui::BeginDisabled(controls.empty());
        const std::string label = std::format("{} Anchors", theme::icons::anchors);
        if (ImGui::Button(label.c_str()))
            ImGui::OpenPopup("##anchorPresets");
        ImGui::EndDisabled();
        if (controls.empty())
            ImGui::SetItemTooltip("The root and a container's children are not placed by their anchors");
        else
            ImGui::SetItemTooltip("Give the selected controls an anchor preset, keeping them where a canvas shows them (or their offsets, where none does)");
        if (!ImGui::BeginPopup("##anchorPresets"))
            return;
        if (controls.empty())
        {
            ImGui::CloseCurrentPopup(); // The selection changed under it
            ImGui::EndPopup();
            return;
        }
        if (const auto preset = drawAnchorPresets(active.anchors()))
        {
            // A canvas that doesn't show the document's edits yet (published at the end of the frame) keeps the offsets
            const auto shown = document.unpublished() ? FindShownRect{} : shownRectsOnCanvas(editor, document.asset());
            if (auto anchored = anchorControls(editWorld(editor, frame), editor.undoStack(), document.asset(), controls, *preset, shown); !anchored)
                log::warn("Cannot anchor the controls in '{}': {}", document.fileName(), describe(anchored.error()));
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }

    // "N controls" in the read-only name field, and the type whose fields the grid shows.
    static void drawControlsHeader(std::size_t count, const reflect::TypeInfo* type)
    {
        ImGui::AlignTextToFramePadding();
        ImGui::PushStyleColor(ImGuiCol_Text, theme::packed(theme::textMuted));
        ImGui::TextUnformatted(theme::icons::group);
        ImGui::PopStyleColor();
        ImGui::SameLine();
        const std::string typeName = type ? type->name : std::string{};
        ImGui::SetNextItemWidth(-(ImGui::CalcTextSize(typeName.c_str()).x + ImGui::GetStyle().ItemSpacing.x));
        ImGui::BeginDisabled();
        std::string label = std::format("{} controls", count);
        ImGui::InputText("##name", &label, ImGuiInputTextFlags_ReadOnly);
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::TextDisabled("%s", typeName.c_str());
        ImGui::Separator();
    }

    // The control's icon, its name field (a name checkControlName refuses is not taken, and why shows below it) and its
    // type; the control ID shows when the name is hovered.
    void drawControlHeader(EditedUiDocument& document, ui::Control& control, const reflect::TypeInfo* type, EditorContext& editor, FrameContext& frame)
    {
        const bool rename = editor.takeRenameRequest();
        const std::string typeName = type ? type->name : std::string{ "Unregistered" };
        ImGui::AlignTextToFramePadding();
        ImGui::PushStyleColor(ImGuiCol_Text, theme::packed(theme::textDim));
        ImGui::TextUnformatted(controlIcon(typeName));
        ImGui::PopStyleColor();
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-(ImGui::CalcTextSize(typeName.c_str()).x + ImGui::GetStyle().ItemSpacing.x));
        if (rename)
            ImGui::SetKeyboardFocusHere(); // F2: the name field gets the keyboard, with its text selected
        std::string name = control.name();
        if (ImGui::InputText("##name", &name, rename ? ImGuiInputTextFlags_AutoSelectAll : ImGuiInputTextFlags_None))
        {
            // Typing the name is one entry; a name the rules refuse leaves the control's as it was
            auto renamed = renameControl(editWorld(editor, frame), editor.undoStack(), document.asset(), control.id(), std::move(name), ImGui::IsItemActive());
            m_renameError = renamed ? std::string{} : describe(renamed.error());
            m_renameErrorControl = control.id();
        }
        if (ImGui::IsItemDeactivated())
            editor.undoStack().seal();
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip) && ImGui::BeginTooltip())
        {
            {
                const theme::MonospaceScope mono; // Popped before EndTooltip: the font stack is per window
                ImGui::Text("ID %016llx", static_cast<unsigned long long>(control.id().value));
            }
            ImGui::EndTooltip();
        }
        ImGui::SameLine();
        ImGui::TextDisabled("%s", typeName.c_str());
        if (m_renameErrorControl == control.id() && !m_renameError.empty())
            ImGui::TextColored(theme::error, "%s", m_renameError.c_str());
        ImGui::Separator();
    }

    std::string m_renameError;            // Why the last name typed was refused; empty if it was taken
    ui::ControlId m_renameErrorControl{}; // The control it was typed for

    // "N entities" in the read-only name field, and what the scene instances among them allow.
    static void drawSeveralHeader(const SectionTarget& target, EditorContext& editor)
    {
        (void)editor.takeRenameRequest(); // F2 has no one name to edit
        ImGui::AlignTextToFramePadding();
        ImGui::PushStyleColor(ImGuiCol_Text, theme::packed(theme::textMuted));
        ImGui::TextUnformatted(theme::icons::group);
        ImGui::PopStyleColor();
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-FLT_MIN);
        ImGui::BeginDisabled();
        std::string count = std::format("{} entities", target.entities.size());
        ImGui::InputText("##name", &count, ImGuiInputTextFlags_ReadOnly);
        ImGui::EndDisabled();
        if (target.access == EntityAccess::Overridable)
            ImGui::TextWrapped("Some are part of a scene instance: field edits are saved as its overrides, and components cannot be added or removed.");
        else if (target.access == EntityAccess::Locked)
            ImGui::TextWrapped("Some are inside an instance in another instance: their fields are read-only.");
        ImGui::Separator();
    }

    static void drawHeader(world::Registry& registry, world::Entity entity, EntityAccess access, EditorContext& editor, FrameContext& frame)
    {
        const bool readOnly = access != EntityAccess::Plain; // The name is the scene's
        const bool rename = editor.takeRenameRequest();
        const auto id = std::format("{:016x}", registry.get<StableId>(entity).value);
        const float side = ImGui::GetFrameHeight();
        // The entity's icon, as in its hierarchy row, then the name filling the row up to the menu button
        const auto kind = entityKind(registry, entity);
        ImGui::AlignTextToFramePadding();
        ImGui::PushStyleColor(ImGuiCol_Text, readOnly ? theme::packed(theme::textMuted) : entityIconColor(kind));
        ImGui::TextUnformatted(entityIcon(kind));
        ImGui::PopStyleColor();
        ImGui::SameLine();
        ImGui::SetNextItemWidth(-(side + ImGui::GetStyle().ItemSpacing.x));
        if (registry.has<Name>(entity))
        {
            ImGui::BeginDisabled(readOnly);
            if (rename && !readOnly)
                ImGui::SetKeyboardFocusHere(); // F2: the name field gets the keyboard, with its text selected
            auto name = registry.get<Name>(entity).name;
            if (ImGui::InputText("##name", &name, rename ? ImGuiInputTextFlags_AutoSelectAll : ImGuiInputTextFlags_None))
            {
                // Typing the name is one entry
                if (auto renamed = renameEntity(editWorld(editor, frame), editor.undoStack(), entity, std::move(name), ImGui::IsItemActive()); !renamed)
                    log::warn("Cannot rename the entity: {}", describe(renamed.error()));
            }
            if (ImGui::IsItemDeactivated())
                editor.undoStack().seal();
            ImGui::EndDisabled();
        }
        else
        {
            ImGui::BeginDisabled();
            std::string unnamed = "Unnamed";
            ImGui::InputText("##name", &unnamed, ImGuiInputTextFlags_ReadOnly);
            ImGui::EndDisabled();
        }
        // The ID is rarely needed: it shows when the name is hovered, also while the field is disabled
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip | ImGuiHoveredFlags_AllowWhenDisabled) && ImGui::BeginTooltip())
        {
            {
                const theme::MonospaceScope mono; // Popped before EndTooltip: the font stack is per window
                ImGui::Text("ID %s", id.c_str());
            }
            ImGui::EndTooltip();
        }

        ImGui::SameLine();
        if (menuButton("##entityMenu", side))
            ImGui::OpenPopup("##entity");
        if (ImGui::BeginPopup("##entity"))
        {
            if (ImGui::MenuItem("Copy ID"))
                ImGui::SetClipboardText(id.c_str());
            ImGui::EndPopup();
        }

        if (readOnly)
        {
            const auto holder = registry.find(StableId{ registry.get<serialize::InstanceMember>(entity).holder });
            const char* holderName = holder && registry.has<Name>(holder) ? registry.get<Name>(holder).name.c_str() : "?";
            if (access == EntityAccess::Overridable)
                ImGui::TextWrapped("Part of the scene instance '%s': field edits are saved as its overrides.", holderName);
            else
                ImGui::TextWrapped("Part of the instance '%s' inside another instance: read-only. Unpack the outer one to edit it.", holderName);
        }
        ImGui::Separator();
    }

    // The components the target's entities share, in the active entity's order.
    static void drawComponents(world::Registry& registry, const SectionTarget& target, EditorContext& editor, FrameContext& frame)
    {
        const reflect::TypeInfo* removed = nullptr;
        for (const auto* type : sharedComponents(frame.types, registry, target.entities))
        {
            ImGui::PushID(type->name.c_str());
            if (!drawSection(*type, type->attachment<world::ComponentStorage>()->find(registry, target.entity()), target, editor, frame))
                removed = type;
            ImGui::PopID();
        }
        if (removed)
        {
            auto done = target.several() ? removeComponent(editWorld(editor, frame), editor.undoStack(), target.entities, *removed)
                                         : removeComponent(editWorld(editor, frame), editor.undoStack(), target.entity(), *removed);
            if (!done)
                log::warn("Cannot remove {}: {}", removed->name, describe(done.error()));
        }
    }

    static void drawScripts(world::Registry& registry, world::Entity entity, EntityAccess access, EditorContext& editor, FrameContext& frame)
    {
        if (!registry.has<scripting::Scripts>(entity))
            return;
        auto& entries = registry.get<scripting::Scripts>(entity).entries;
        std::optional<std::size_t> detached;
        for (std::size_t i = 0; i < entries.size(); ++i)
        {
            const auto* type = frame.types.find(entries[i].name);
            if (!type || !entries[i].object)
                continue;
            ImGui::PushID(static_cast<int>(i));
            if (!drawSection(*type, entries[i].object, SectionTarget{ .entities = std::span{ &entity, 1 }, .scriptIndex = i, .access = access }, editor, frame))
                detached = i;
            ImGui::PopID();
        }
        if (detached)
        {
            if (auto done = detachScript(editWorld(editor, frame), editor.undoStack(), entity, *detached); !done)
                log::warn("Cannot detach the script: {}", describe(done.error()));
        }
    }

    // One full-width button opening a popup with a search field and every component and script the entity can get; of
    // several entities, the components some of them lacks, added to those, and only while all of them are plain.
    static void drawAddMenu(world::Registry& registry, const SectionTarget& target, EditorContext& editor, FrameContext& frame)
    {
        static std::string s_filter;
        const auto entity = target.entity();

        ImGui::Spacing();
        ImGui::BeginDisabled(target.access != EntityAccess::Plain);
        if (ImGui::Button(std::format("{} Add...", theme::icons::create).c_str(), ImVec2{ -FLT_MIN, 0.0f }))
            ImGui::OpenPopup("##add");
        ImGui::EndDisabled();

        ImGui::SetNextWindowSizeConstraints(ImVec2{ ImGui::GetItemRectSize().x, 0.0f }, ImVec2{ FLT_MAX, ImGui::GetTextLineHeightWithSpacing() * 20.0f });
        ImGui::SetNextWindowPos(ImVec2{ ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y }, ImGuiCond_Appearing); // Under the button, as wide as it
        if (!ImGui::BeginPopup("##add"))
            return;

        if (ImGui::IsWindowAppearing())
        {
            s_filter.clear();
            ImGui::SetKeyboardFocusHere();
        }
        ImGui::SetNextItemWidth(-FLT_MIN);
        const bool confirmed = searchField("##filter", "Search", s_filter, ImGuiInputTextFlags_EnterReturnsTrue);

        const auto components = filterTypes(addableComponents(frame.types, registry, target.entities), s_filter);
        const auto scripts = target.several() ? std::vector<const reflect::TypeInfo*>{} : filterTypes(scriptTypes(frame.types), s_filter);
        if (components.empty() && scripts.empty())
            ImGui::TextDisabled(s_filter.empty() ? "Nothing to add" : "No match");

        // The first match is what Enter adds
        const reflect::TypeInfo* first = !components.empty() ? components.front() : !scripts.empty() ? scripts.front()
                                                                                                     : nullptr;
        const reflect::TypeInfo* picked = confirmed ? first : nullptr;
        if (const auto* type = drawTypeGroups(components, first, true))
            picked = type;
        if (!scripts.empty())
        {
            ImGui::SeparatorText("Scripts");
            if (const auto* type = drawTypeGroups(scripts, first, false))
                picked = type;
        }

        if (picked)
        {
            const bool script = picked->category == reflect::TypeCategory::Script;
            auto added = script ? attachScript(editWorld(editor, frame), editor.undoStack(), entity, *picked) : addComponent(editWorld(editor, frame), editor.undoStack(), target.entities, *picked);
            if (!added)
                log::warn("Cannot {} {}: {}", script ? "attach" : "add", picked->name, describe(added.error()));
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
};
}

auto makeInspectorPanel() -> std::unique_ptr<Panel>
{
    return std::make_unique<InspectorPanel>();
}
}
