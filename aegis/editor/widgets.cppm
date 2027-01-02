module aegis.editor:widgets;
import std;
import aegis.assets;
import aegis.editor.core;
import aegis.engine;
import aegis.reflect;
import aegis.ui;
import aegis.world;
import :actions;

// The widgets the panels and the bars share: the bars' buttons and tabular digits, hints, search fields, the icons of entities, components and assets, the property grid
// (property_grid.cpp), the Create menu, the entity menu, the anchor presets and the asset and entity drop targets.
namespace aegis::editor
{
/// @brief Draws 'text' dimmed in the window's free space, centered line by line and wrapped inside a margin, for an empty panel. The
///        cursor stays where it was, so what follows (a drop target over the free space) still covers it.
void drawCenteredHint(std::string_view text);

/// @brief The lock icon and 'reason', dimmed and wrapped: why an asset editor's contents can't be edited.
void drawReadOnlyNote(const std::string& reason);

/// @brief The note, dimmed and wrapped, of an asset editor whose file is no longer in the project, and while it has
///        'unsaved' edits a button that discards them.
/// @return Whether the button was clicked.
[[nodiscard]] auto drawGoneFileNote(bool unsaved) -> bool;

/// @brief Draws 'first' and 'second' into the window's free space, each in a child window, side by side or, unless
///        'beside', one above the other, with a line between them that a drag moves. 'share' is the first one's share of
///        the space, which the drag changes; 'secondFlags' are the second child's ImGuiWindowFlags.
void drawSplit(bool beside, float& share, const std::function<void()>& first, const std::function<void()>& second, int secondFlags = 0);

/// @brief A text field with the search icon inside its left end and 'hint' while empty; returns what
///        ImGui::InputTextWithHint returns. 'flags' are ImGuiInputTextFlags.
auto searchField(const char* id, const char* hint, std::string& text, int flags = 0) -> bool;

/// @brief The icon of an entity of 'kind' (the hierarchy's rows, the inspector's header), and its color as an ImU32:
///        the viewport's for the cameras, the lights and the sky, the mesh's and the instance's own, the dimmed
///        text's for the rest.
[[nodiscard]] auto entityIcon(EntityKind kind) -> const char*;
[[nodiscard]] auto entityIconColor(EntityKind kind) -> std::uint32_t;

/// @brief The icon of the component or script 'type' (the inspector's sections, the Add menu).
[[nodiscard]] auto componentIcon(const reflect::TypeInfo& type) -> const char*;

/// @brief The icon of a control of the registered control type 'type' (the UI document editor's rows, the inspector's
///        header): aegis.ui's types by name, a game's control type the generic one.
[[nodiscard]] auto controlIcon(std::string_view type) -> const char*;

/// @brief The registered fields of 'object' (an instance of 'type') as a two-column property grid, one row per field
///        (propertyRows): the inspector's sections and the renderer panel's pass settings. 'edit' gets each field edited
///        this frame, its new value, the elements of it the edit wrote (those of a vector the user dragged or reset, All for
///        the whole value) and whether its widget is still active (being dragged or typed in); 'released', if
///        set, is called when a widget is let go. 'readOnly' disables every row; 'database' names the assets of asset slots.
///        The rows of the fields 'overridden' names (a scene instance's overrides) are marked with an accent bar, and the
///        values of the fields 'mixed' names (which differ between several edited objects, 'object' the reference) as mixed.
///        The rows of fields inactive on 'object' (reflect::TypeInfo::isActive) are not drawn, nor those 'inactive' names
///        (inactive on another of the edited objects, editor::inactiveFields).
///        A group's rows are drawn together under its sub-header (drawOrder). Advanced rows are hidden behind the
///        "Advanced" toggle at the end, one per type for the session, except those whose value differs from the type's
///        default on 'object' or is mixed.
///        Entity slots name, pick and take dropped hierarchy rows of the entities of 'registry' (the edited world), and
///        their button calls 'select' with the entity named; without a registry they show the ID, read-only.
///        An asset slot of a UI document has an Edit button while it names one, which calls 'openDocument' with it
///        (EditorContext::requestUiMode); none without it.
///        'groupHeader', if set, is called with each group's name below its sub-header, before its rows: what a caller
///        draws there (the Layout group's Anchors button) goes above them.
void drawPropertyGrid(const reflect::TypeInfo& type, const void* object, bool readOnly, const assets::AssetDatabase& database,
    const std::function<void(const PropertyRow& row, const reflect::Value& value, VectorElements elements, bool active)>& edit,
    const std::function<void()>& released = {}, std::span<const std::string> overridden = {}, std::span<const MixedField> mixed = {},
    std::span<const std::string> inactive = {}, const world::Registry* registry = nullptr, const std::function<void(world::Entity)>& select = {},
    const std::function<void(std::uint64_t document)>& openDocument = {}, const std::function<void(const std::string& group)>& groupHeader = {});

/// @brief The widget of the property grid's row 'row' (of a field of 'type') showing 'value': for a grid of the panel's own
///        (the material editor's). The new value when it was edited this frame; ImGui's last item is the widget.
[[nodiscard]] auto drawPropertyValue(const reflect::TypeInfo& type, const PropertyRow& row, const reflect::Value& value,
    const assets::AssetDatabase& database, bool editable) -> std::optional<reflect::Value>;

/// @brief The icon of an asset of 'kind' (the asset list, the inspector's asset slots), and its color as an ImU32.
[[nodiscard]] auto assetIcon(AssetKind kind) -> const char*;
[[nodiscard]] auto assetIconColor(AssetKind kind) -> std::uint32_t;

/// @brief The Create menu's items, for a menu or a popup: an empty entity, then an entity of each registered component
///        type that can be created, by category, each a click away. Each creates one entity under 'parent' (a root entity
///        for a null one) as one undo entry, selects it and asks for its name to be typed (EditorContext::requestRename).
void drawCreateMenu(EditorContext& editor, FrameContext& frame, world::Entity parent = {});

/// @brief The menu of 'entity' for a popup, the same wherever it opens (its hierarchy row, a right click on it in the
///        viewport): the edit actions of 'actions', which act on the selection, so the caller selects the entity first,
///        then the Create menu's items, which create a child of it (none for a scene instance's member, which takes no children).
void drawEntityMenu(ActionRegistry& actions, EditorContext& editor, FrameContext& frame, world::Entity entity);

/// @brief The asset dragged onto the item of the open drag and drop target, once dropped, if 'accepts' takes it; one it
///        refuses shows a tooltip saying so while it hovers. Call between BeginDragDropTarget and EndDragDropTarget.
[[nodiscard]] auto acceptAssetPayload(const std::function<bool(const AssetPayload& payload)>& accepts) -> std::optional<AssetPayload>;

/// @brief The StableId of the hierarchy row dragged onto the item of the open drag and drop target (entityPayloadType),
///        once dropped. Call between BeginDragDropTarget and EndDragDropTarget.
[[nodiscard]] auto acceptEntityPayload() -> std::optional<StableId>;

/// @brief The drag and drop payload type of a control type dragged from a UI document editor's Add list onto the
///        viewport in UI mode (setControlTypePayload).
inline constexpr const char* controlTypePayloadType = "AEGIS_CONTROL_TYPE";

/// @brief A control type dragged from the Add list of the window of the UI document 'document' (an asset ID).
struct ControlTypePayload
{
    std::uint64_t document;
    std::string type; ///< The registered type's name
};

/// @brief Sets the payload of the open drag and drop source.
void setControlTypePayload(const ControlTypePayload& payload);
/// @brief The control type being dragged; none while nothing or something else is.
[[nodiscard]] auto draggedControlType() -> std::optional<ControlTypePayload>;

/// @brief The anchor presets (anchorPresets) as a grid of buttons, five to a row, each a small diagram of where it
///        anchors a control in its parent, for a popup; the one clicked, if any. The preset 'current' equals (the active
///        control's anchors), if any, is lit.
[[nodiscard]] auto drawAnchorPresets(const std::optional<ui::Sides>& current) -> std::optional<ui::AnchorPreset>;

/// @brief A button in the menu bar, the status bar or a top bar: shorter than a frame by an inset above and below, its
///        label padded within. It aligns to the bar's text, which a bar puts its padding down (AlignTextToFramePadding),
///        so it sits centered in the bar.
auto barButton(const char* label) -> bool;

/// @brief A part of a bar button's label: text (or an icon) in its own color (an ImU32), 'gap' after the part before it.
struct LabelPart
{
    std::string text;
    std::uint32_t color;
    float gap;
};

/// @brief A bar button (barButton's metrics) whose label is 'parts', each in its color; 'lit' fills it with the accent,
///        as a drawer button while its panel shows. 'id' is unique among the window's items.
auto labelButton(const char* id, std::span<const LabelPart> parts, bool lit) -> bool;

/// @brief Text whose digits all take the widest digit's width, each centered in it: the UI font's figures are
///        proportional, so a number that changes every frame would change the text's width and move what is laid out
///        around it.
class TabularText
{
public:
    TabularText();

    [[nodiscard]] auto width(std::string_view text) const -> float;
    /// @brief Draws 'text' in 'color' (an ImU32) into the window's draw list, from the screen position 'x', 'y'.
    void draw(float x, float y, std::uint32_t color, std::string_view text) const;
    /// @brief Lays out 'text' as an item at the cursor in the text color, like ImGui::TextUnformatted; with 'alignRight',
    ///        at the right end of the space left on the line (a number in a table cell). The item is the text's width at
    ///        the cursor either way, so a table column that fits its contents fits the text: with 'alignRight' its
    ///        rectangle (hover, tooltips) is not where the text is.
    void item(std::string_view text, bool alignRight = false) const;

private:
    float m_digit{ 0.0f };
};
}
