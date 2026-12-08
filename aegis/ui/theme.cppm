export module aegis.ui:theme;
import std;
import aegis.assets.data;
import aegis.math;
import :font;
import :geometry;

export namespace aegis::ui
{
// What a control is doing, which picks the properties a theme gives it. A state missing a property takes the normal
// state's.
enum class ControlState : std::uint8_t
{
    Normal,
    Hover,    // The pointer is over it
    Pressed,  // It is held down
    Disabled, // It takes no input
    Focused,  // It has the keyboard focus
};

inline constexpr std::size_t controlStateCount = 5;

// One value per corner, clockwise from the top left: a flat style box's corner radii.
struct Corners
{
    float topLeft{ 0.0f };
    float topRight{ 0.0f };
    float bottomRight{ 0.0f };
    float bottomLeft{ 0.0f };
    friend constexpr auto operator==(const Corners&, const Corners&) -> bool = default;
};

// A style box drawn from parameters: a rounded rectangle with a fill, a border and a shadow. Colors are linear;
// lengths are in UI units.
struct FlatStyleBox
{
    math::Float4 fillColor{ 0.0f, 0.0f, 0.0f, 1.0f };
    Corners cornerRadius;
    // Drawn inside the rectangle, over the fill
    float borderWidth{ 0.0f };
    math::Float4 borderColor{ 0.0f, 0.0f, 0.0f, 1.0f };
    // A blurred copy of the rounded rectangle behind it, `shadowSize` wide, moved by `shadowOffset`
    math::Float4 shadowColor{ 0.0f, 0.0f, 0.0f, 0.0f };
    float shadowSize{ 0.0f };
    math::Float2 shadowOffset;
    // The space a control keeps free inside the box for its content
    Sides contentMargins;
    friend auto operator==(const FlatStyleBox&, const FlatStyleBox&) -> bool = default;
};

// A style box drawn from a texture cut into nine slices: the corners keep their size, the edges stretch along them
// and the middle stretches both ways.
struct TextureStyleBox
{
    assets::AssetRef<assets::Texture> texture;
    // Where the slices are cut, in the texture's pixels from each edge
    Sides sliceMargins;
    // Multiplies the texture's color (linear)
    math::Float4 tint{ 1.0f, 1.0f, 1.0f, 1.0f };
    // The space a control keeps free inside the box for its content, in UI units
    Sides contentMargins;
    friend auto operator==(const TextureStyleBox&, const TextureStyleBox&) -> bool = default;
};

// How a theme draws a control's background (the glossary's Style box): flat or a nine-slice texture.
using StyleBox = std::variant<FlatStyleBox, TextureStyleBox>;

// The space a control keeps free inside `box` for its content, in UI units.
[[nodiscard]] auto contentMargins(const StyleBox& box) -> const Sides&;

// The properties a theme gives one state of a control type, each by name. Anything left out falls back (see
// Control::themeColor).
struct ThemeProperties
{
    // Linear colors ("fontColor")
    std::map<std::string, math::Float4, std::less<>> colors;
    // Numbers: margins, separations, sizes, in UI units ("outlineSize")
    std::map<std::string, float, std::less<>> constants;
    std::optional<assets::AssetRef<Font>> font;
    // The em size, in UI units
    std::optional<float> fontSize;
    std::map<std::string, StyleBox, std::less<>> styleBoxes;

    [[nodiscard]] auto empty() const -> bool
    {
        return colors.empty() && constants.empty() && !font && !fontSize && styleBoxes.empty();
    }
    friend auto operator==(const ThemeProperties&, const ThemeProperties&) -> bool = default;
};

// The properties of each state, indexed by ControlState.
struct ThemeStates
{
    std::array<ThemeProperties, controlStateCount> states;

    [[nodiscard]] auto operator[](ControlState state) -> ThemeProperties& { return states[std::to_underlying(state)]; }
    [[nodiscard]] auto operator[](ControlState state) const -> const ThemeProperties& { return states[std::to_underlying(state)]; }
    [[nodiscard]] auto empty() const -> bool
    {
        return std::ranges::all_of(states, &ThemeProperties::empty);
    }
    friend auto operator==(const ThemeStates&, const ThemeStates&) -> bool = default;
};

// What a theme holds for one control type ("Label") or one theme variation ("TitleLabel").
struct ThemeEntry
{
    // For a theme variation: the name it falls back to, another variation or a control type. Empty for a control type,
    // and for a variation that falls back to the type of the control that picks it.
    std::string base;
    ThemeStates properties;
    friend auto operator==(const ThemeEntry&, const ThemeEntry&) -> bool = default;
};

// A theme asset (the glossary's Theme): style properties per control type and theme variation, by name. A control
// looks a property up in its own overrides, then in the nearest theme of itself or an ancestor, then in the tree's
// default theme (Control::themeColor).
struct Theme
{
    static constexpr std::string_view assetType{ "Theme" }; // For the editor (reflect::FieldInfo::assetType)

    std::map<std::string, ThemeEntry, std::less<>> entries;

    // The entry for the control type or theme variation `name`; null for none.
    [[nodiscard]] auto find(std::string_view name) const -> const ThemeEntry*
    {
        const auto found = entries.find(name);
        return found == entries.end() ? nullptr : &found->second;
    }
    friend auto operator==(const Theme&, const Theme&) -> bool = default;
};

// The theme a control tree falls back to, built in code: Inter as its font, light text with a dark outline and dark
// translucent panels, readable over dark and light scenes alike. Its font is ControlTree::defaultFontAsset().
[[nodiscard]] auto makeDefaultTheme() -> Theme;
}
