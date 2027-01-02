module;

#include <cfloat>

#include <imgui.h>
#include <imgui_stdlib.h>

#include "aegis/editor/theme.h"

module aegis.editor;
import std;
import aegis.asset_library;
import aegis.assets;
import aegis.core;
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
        auto edits = editor.edits();
        if (row.widget != PropertyWidget::AssetSlot)
            edits.prepare = {};
        auto written = editField(edits, editor.undoStack(), target.entities, type, target.scriptIndex, row.field->name, value, elements, active);
        if (!written)
            log::warn("Cannot set {}.{}: {}", type.name, row.field->name, describe(written.error()));
    };
    // An entity slot's button selects the entity it names and frames it, as Focus does
    const auto select = [&editor](world::Entity entity) {
        editor.select(entity);
        editor.requestFocus();
    };
    // A canvas's document opens in its asset editor and, on that canvas, in UI mode
    const auto openDocument = [&editor](std::uint64_t document) { editor.requestUiMode(document); };
    drawPropertyGrid(type, object, readOnly, projectDatabase(frame.assets), edit, [&] { editor.undoStack().seal(); }, overridden, mixed, inactive, &editor.world()->registry(), select, openDocument);
}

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
        if (!type->meta.tooltip.empty())
            ImGui::SetItemTooltip("%s", type->meta.tooltip.c_str());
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
    EditorContext& editor) -> SectionAction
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
        auto reset = resetFields(editor.edits(), editor.undoStack(), target.entities, type, scriptIndex);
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
        auto pasted = pasteFields(editor.edits(), editor.undoStack(), target.entities, type, scriptIndex, clipboard);
        if (!pasted)
            log::warn("Cannot paste {}: {}", type.name, describe(pasted.error()));
    }
    if (access == EntityAccess::Overridable && !scriptIndex && !target.several() && ImGui::MenuItem("Revert Overrides", nullptr, false, !overridden.empty()))
    {
        if (auto reverted = revertOverrides(editor.edits(), editor.undoStack(), entity, type); !reverted)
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

// The label column's share of the theme overrides table's width: the most the property grid gives its labels.
constexpr float overridesLabelShare{ 0.4f };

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
    if (!type.meta.tooltip.empty())
        ImGui::SetItemTooltip("%s", type.meta.tooltip.c_str());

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
    const auto action = drawSectionMenu(type, object, target, overridden, editor);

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
            drawHeader(registry, entity, target.access, editor);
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
            drawCenteredHint("Select a control in a UI document's editor or, in UI mode, the viewport");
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
            drawControlHeader(*document, *activeControl, own, editor);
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
            if (auto written = editControlFields(editor.edits(), editor.undoStack(), document->asset(), ids, row.field->name, value, elements, widgetActive); !written)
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
            ImGui::TableSetupColumn("Label", ImGuiTableColumnFlags_WidthFixed, overridesLabelShare * ImGui::GetContentRegionAvail().x);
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
            if (auto edited = editControlTheme(editor.edits(), editor.undoStack(), document.asset(), control.id(), std::move(*changed), continuous); !edited)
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
    // (draggedControls). Each keeps the rectangle a canvas of the edit world, else the document's window, shows it at
    // (shownRectsOnCanvas); where neither does, the offsets stay.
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
            if (auto anchored = anchorControls(editor.edits(), editor.undoStack(), document.asset(), controls, *preset, shown); !anchored)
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
    void drawControlHeader(EditedUiDocument& document, ui::Control& control, const reflect::TypeInfo* type, EditorContext& editor)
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
            auto renamed = renameControl(editor.edits(), editor.undoStack(), document.asset(), control.id(), std::move(name), ImGui::IsItemActive());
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

    static void drawHeader(world::Registry& registry, world::Entity entity, EntityAccess access, EditorContext& editor)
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
                if (auto renamed = renameEntity(editor.edits(), editor.undoStack(), entity, std::move(name), ImGui::IsItemActive()); !renamed)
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
            auto done = removeComponent(editor.edits(), editor.undoStack(), target.entities, *removed);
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
            if (auto done = detachScript(editor.edits(), editor.undoStack(), entity, *detached); !done)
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
            auto added = script ? attachScript(editor.edits(), editor.undoStack(), entity, *picked) : addComponent(editor.edits(), editor.undoStack(), target.entities, *picked);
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
