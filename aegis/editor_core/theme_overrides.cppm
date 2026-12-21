export module aegis.editor.core:theme_overrides;
import std;
import aegis.assets.data;
import aegis.reflect;
import aegis.ui;

// The inspector's Theme Overrides section as data: which properties a control's own theme overrides set, which ones its
// Add menu offers, the value a new one starts at, and the fields of the values and style boxes as registered types, so
// the panel draws them with the property grid's widgets.
export namespace aegis::editor
{
/// @brief The kind of a theme property (ui::ThemeProperties): by name for colors, constants and style boxes.
enum class ThemeOverrideKind : std::uint8_t
{
    Color,
    Constant,
    Font,
    FontSize,
    StyleBox,
};

/// @brief One property of a state of a control's theme overrides.
struct ThemeOverride
{
    ThemeOverrideKind kind{ ThemeOverrideKind::Color };
    std::string name; ///< The color's, constant's or style box's ("fontColor"); empty for the font and the font size
    friend auto operator==(const ThemeOverride&, const ThemeOverride&) -> bool = default;
};

/// @brief Every control state, in ControlState's order: the section's state picker.
inline constexpr std::array<ui::ControlState, ui::controlStateCount> controlStates{ ui::ControlState::Normal, ui::ControlState::Hover,
    ui::ControlState::Pressed, ui::ControlState::Disabled, ui::ControlState::Focused };

/// @brief The state's name as the picker shows it ("Normal").
[[nodiscard]] auto controlStateName(ui::ControlState state) -> std::string_view;

/// @brief What the section's row and the Add menu call 'property': its name as words ("fontColor" -> "Font Color"),
///        "Font" or "Font Size".
[[nodiscard]] auto themeOverrideLabel(const ThemeOverride& property) -> std::string;

/// @brief The theme a reference names, if it is loaded (the asset library's); null otherwise. The edited documents' trees
///        are never resolved, so the panel looks their themes up.
using ReadyTheme = std::function<const ui::Theme*(const assets::AssetRef<ui::Theme>& theme)>;

/// @brief The theme of 'control' or of its nearest ancestor that 'ready' gives, as Control::themeColor looks one up; null
///        for none.
[[nodiscard]] auto nearestReadyTheme(const ui::Control& control, const ReadyTheme& ready) -> const ui::Theme*;

/// @brief The properties 'properties' sets, as the section's rows: colors, constants, the font, the font size, then the
///        style boxes, each kind by name.
[[nodiscard]] auto setThemeOverrides(const ui::ThemeProperties& properties) -> std::vector<ThemeOverride>;

/// @brief What the Add menu offers for 'state' of 'control': the color, constant and style box names that the entries of
///        its theme type chain (themeTypes()) have, in any state, in the default theme (ui::ControlTree::defaultTheme) or
///        in 'theme' (its nearest ready theme; null for none), then the font and the font size, leaving out what the
///        state's overrides set already. Each kind is sorted by name.
[[nodiscard]] auto addableThemeOverrides(const ui::Control& control, const ui::Theme* theme, ui::ControlState state) -> std::vector<ThemeOverride>;

/// @brief The theme overrides of 'control' with 'property' added to 'state'. It starts at the value the control's own
///        overrides give, else the entries of its theme type chain in 'theme' (the control's nearest ready theme; null
///        for none), else in the default theme, each for the state, else the normal state: what the control shows now,
///        unless a theme variation changes it. A property no theme has starts at white, zero, the default font, 16 or an
///        empty flat style box.
[[nodiscard]] auto withThemeOverride(const ui::Control& control, const ui::Theme* theme, ui::ControlState state, const ThemeOverride& property)
    -> ui::ThemeStates;

/// @brief 'overrides' without 'property' in 'state'.
[[nodiscard]] auto withoutThemeOverride(ui::ThemeStates overrides, ui::ControlState state, const ThemeOverride& property) -> ui::ThemeStates;

/// @brief A registered type with one field per value kind, for the panel's widgets: "color" (linear, the Color widget),
///        "constant", "font" (an asset slot of asset type "Font") and "fontSize".
[[nodiscard]] auto themeValueType() -> const reflect::TypeInfo&;

/// @brief The field of themeValueType() that shows a property of 'kind'; null for a style box.
[[nodiscard]] auto themeValueField(ThemeOverrideKind kind) -> const reflect::FieldInfo*;

/// @brief The value of 'property' in 'properties', as themeValueField's field carries it; none if it is not set or is a
///        style box.
[[nodiscard]] auto themeOverrideValue(const ui::ThemeProperties& properties, const ThemeOverride& property) -> std::optional<reflect::Value>;

/// @brief Writes 'value' to 'property' of 'properties' (a font by its ID, unresolved).
/// @return Whether 'value' is of the kind's value type; nothing is written otherwise
auto setThemeOverrideValue(ui::ThemeProperties& properties, const ThemeOverride& property, const reflect::Value& value) -> bool;

/// @brief The fields of a flat style box (ui::FlatStyleBox) and of a texture style box (ui::TextureStyleBox) as
///        registered types, a corner or a side one field each: the section shows a style box override's fields with
///        their getters, and an edit writes a copy of it with their setters.
[[nodiscard]] auto flatStyleBoxType() -> const reflect::TypeInfo&;
[[nodiscard]] auto textureStyleBoxType() -> const reflect::TypeInfo&;

/// @brief 'box' as the other kind of style box (Flat or Texture), keeping its content margins; 'box' itself if it is of
///        that kind already.
[[nodiscard]] auto withStyleBoxKind(const ui::StyleBox& box, bool textured) -> ui::StyleBox;
}
