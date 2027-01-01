module;

#include <cfloat>

#include <imgui.h>
#include <imgui_internal.h> // ImGuiItemFlags_MixedValue, GetActiveID
#include <imgui_stdlib.h>

#include "aegis/editor/theme.h"

module aegis.editor;
import std;
import aegis.assets;
import aegis.core;
import aegis.math;
import aegis.reflect;
import aegis.serialize;
import aegis.world;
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
// value it starts from, also to type over). An editor script calls it by the row's label, with the 'component' of a
// vector after it: "Location/X" (theme::nameItem).
template<class T>
auto dragValue(const PropertyRow& row, T& value, int decimals = 3, bool mixed = false, const char* component = nullptr) -> bool
{
    const std::optional<T> min = row.min ? std::optional<T>{ static_cast<T>(*row.min) } : std::nullopt;
    const std::optional<T> max = row.max ? std::optional<T>{ static_cast<T>(*row.max) } : std::nullopt;
    const T* minPtr = min ? &*min : nullptr;
    const T* maxPtr = max ? &*max : nullptr;
    const bool dash = mixed && ImGui::GetActiveID() != ImGui::GetID("##value");
    const std::string format = dash ? std::string{ mixedNumber } : valueFormat<T>(row.unit, decimals);
    const char* shownFormat = format.empty() ? nullptr : format.c_str();
    bool changed{ false };
    if (row.widget == PropertyWidget::Slider && min && max)
        changed = ImGui::SliderScalar("##value", dataType<T>(), &value, minPtr, maxPtr, shownFormat, ImGuiSliderFlags_AlwaysClamp);
    else
        changed = ImGui::DragScalar("##value", dataType<T>(), &value, static_cast<float>(row.step), minPtr, maxPtr, shownFormat, ImGuiSliderFlags_AlwaysClamp);
    theme::nameItem(row.label.c_str(), component);
    return changed;
}

// The axis strip's width at 100% scale, and the decimals a vector's components show (one-value fields show three:
// a camera's near plane can be 0.001).
constexpr float axisStripWidth{ 4.0f };
constexpr int axisDecimals{ 2 };
// Degrees of a rotation's angles below which they are shown as zero: the quaternion's conversion leaves that much.
constexpr float rotationNoise{ 1e-4f };

// The letter of a vector's component, in the strip's tooltip and in the field's name (dragValue).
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
        if (dragValue(row, values[i], axisDecimals, isMixed(mixed, i), axisLetter(i)))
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
        ImGui::SetItemTooltip("Open the UI document in its editor and edit it in UI mode");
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
}
