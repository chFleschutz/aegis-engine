module aegis.ui;
import std;
import aegis.assets.data;
import aegis.math;

namespace aegis::ui
{
namespace
{
// The most entries a theme variation's chain of bases is followed through: a theme made in code may loop (a file that
// does fails to parse), and this ends it.
constexpr int maxBaseChain = 32;

// Looks a property up in one control's themes, in the order Control::themeColor gives. `get` returns a pointer to
// the property in a ThemeProperties, or null. With a `type`, each theme is asked for that theme type's entry alone,
// instead of the control's theme variation and control type.
template<class Get>
class PropertyLookup
{
public:
    using Result = std::invoke_result_t<const Get&, const ThemeProperties&>;

    PropertyLookup(const Control& control, ControlState state, Get get, std::string_view type = {}) :
        m_control{ control },
        m_state{ state },
        m_get{ std::move(get) },
        m_type{ type }
    {
    }

    // Everywhere: the overrides, the nearest ready theme, the default theme
    [[nodiscard]] auto find() const -> Result
    {
        if (Result found = inStates(m_control.themeOverrides()))
            return found;
        for (const Control* current = &m_control; current; current = current->parent())
        {
            const Theme* theme = current->theme().get();
            if (!theme)
                continue;
            if (Result found = inTheme(*theme))
                return found;
            break;
        }
        return inDefaultTheme();
    }

    [[nodiscard]] auto inDefaultTheme() const -> Result { return inTheme(ControlTree::defaultTheme()); }

private:
    // The state asked for, then the normal one
    [[nodiscard]] auto inStates(const ThemeStates& states) const -> Result
    {
        if (Result found = m_get(states[m_state]))
            return found;
        return m_state == ControlState::Normal ? Result{} : m_get(states[ControlState::Normal]);
    }

    // The control's theme variation and the bases it falls back to, then each type of its theme type chain; the named
    // theme type's entry alone when there is one
    [[nodiscard]] auto inTheme(const Theme& theme) const -> Result
    {
        if (!m_type.empty())
        {
            const ThemeEntry* named = theme.find(m_type);
            return named ? inStates(named->properties) : Result{};
        }
        const std::span<const std::string_view> types = m_control.themeTypes();
        // The variation's chain ends at a type of the control's chain, which the loop below then searches in its order,
        // or at an entry with no base or a missing one
        std::string_view name = m_control.themeVariation();
        for (int step = 0; step < maxBaseChain && !name.empty() && std::ranges::find(types, name) == types.end(); ++step)
        {
            const ThemeEntry* entry = theme.find(name);
            if (!entry)
                break;
            if (Result found = inStates(entry->properties))
                return found;
            name = entry->base;
        }
        for (const std::string_view type : types)
        {
            if (const ThemeEntry* entry = theme.find(type))
            {
                if (Result found = inStates(entry->properties))
                    return found;
            }
        }
        return Result{};
    }

    const Control& m_control;
    ControlState m_state;
    Get m_get;
    std::string_view m_type;
};

// The member `name` of a by-name property map, or null
template<class Map>
auto byName(const Map& map, std::string_view name) -> const typename Map::mapped_type*
{
    const auto found = map.find(name);
    return found == map.end() ? nullptr : &found->second;
}

auto flat(math::Float4 fill, float radius, math::Float4 border, float margin) -> StyleBox
{
    return FlatStyleBox{
        .fillColor = fill,
        .cornerRadius = { radius, radius, radius, radius },
        .borderWidth = 1.0f,
        .borderColor = border,
        .contentMargins = { margin, margin, margin, margin },
    };
}
}

auto Control::themeTypes() const -> std::span<const std::string_view>
{
    m_ownThemeType = themeType();
    return { &m_ownThemeType, 1 };
}

auto contentMargins(const StyleBox& box) -> const Sides&
{
    return std::visit([](const auto& kind) -> const Sides& { return kind.contentMargins; }, box);
}

auto makeDefaultTheme() -> Theme
{
    // Colors are linear: the light text is about #EDEDED, the panels about #16181C at 85 %
    constexpr math::Float4 text{ 0.85f, 0.85f, 0.85f, 1.0f };
    constexpr math::Float4 disabledText{ 0.35f, 0.35f, 0.35f, 1.0f };
    constexpr math::Float4 outline{ 0.0f, 0.0f, 0.0f, 0.75f };
    constexpr math::Float4 panel{ 0.008f, 0.009f, 0.012f, 0.85f };
    constexpr math::Float4 edge{ 1.0f, 1.0f, 1.0f, 0.12f };
    constexpr math::Float4 accent{ 0.05f, 0.30f, 0.80f, 1.0f };

    const auto font = ControlTree::defaultFontAsset();
    auto textEntry = [&] {
        ThemeEntry entry;
        ThemeProperties& normal = entry.properties[ControlState::Normal];
        normal.font = font;
        normal.fontSize = 16.0f;
        normal.colors["fontColor"] = text;
        normal.colors["fontOutlineColor"] = outline;
        normal.constants["outlineSize"] = 1.0f;
        entry.properties[ControlState::Disabled].colors["fontColor"] = disabledText;
        return entry;
    };

    Theme theme;
    theme.entries["Label"] = textEntry();

    ThemeEntry& box = theme.entries["Box"];
    box.properties[ControlState::Normal].styleBoxes["panel"] = flat(panel, 6.0f, edge, 8.0f);

    ThemeEntry& bar = theme.entries["ProgressBar"] = textEntry();
    bar.properties[ControlState::Normal].styleBoxes["background"] = flat(panel, 4.0f, edge, 0.0f);
    bar.properties[ControlState::Normal].styleBoxes["fill"] = flat(accent, 4.0f, math::Float4{}, 0.0f);

    // An accent ring drawn over a control that has the focus
    const StyleBox focus = FlatStyleBox{
        .fillColor = math::Float4{},
        .cornerRadius = { 4.0f, 4.0f, 4.0f, 4.0f },
        .borderWidth = 2.0f,
        .borderColor = accent,
    };

    ThemeEntry& button = theme.entries["Button"] = textEntry();
    auto buttonBox = [&](math::Float4 fill) {
        StyleBox box = flat(fill, 4.0f, edge, 0.0f);
        std::get<FlatStyleBox>(box).contentMargins = { 12.0f, 6.0f, 12.0f, 6.0f };
        return box;
    };
    auto& buttonBoxes = button.properties[ControlState::Normal].styleBoxes;
    buttonBoxes["normal"] = buttonBox(panel);
    buttonBoxes["hover"] = buttonBox(math::Float4{ 0.03f, 0.035f, 0.045f, 0.9f });
    buttonBoxes["pressed"] = buttonBox(math::Float4{ 0.02f, 0.12f, 0.36f, 1.0f });
    buttonBoxes["disabled"] = buttonBox(math::Float4{ 0.008f, 0.009f, 0.012f, 0.5f });
    buttonBoxes["focus"] = focus;

    // A text field's boxes are built as Button's, with less space at the sides
    ThemeEntry& lineEdit = theme.entries["LineEdit"] = textEntry();
    auto lineEditBox = [&](math::Float4 fill) {
        StyleBox box = flat(fill, 4.0f, edge, 0.0f);
        std::get<FlatStyleBox>(box).contentMargins = { 8.0f, 6.0f, 8.0f, 6.0f };
        return box;
    };
    ThemeProperties& field = lineEdit.properties[ControlState::Normal];
    field.styleBoxes["normal"] = lineEditBox(panel);
    field.styleBoxes["readOnly"] = lineEditBox(math::Float4{ 0.008f, 0.009f, 0.012f, 0.5f });
    field.styleBoxes["disabled"] = field.styleBoxes["readOnly"];
    field.styleBoxes["focus"] = focus;
    field.colors["placeholderColor"] = math::Float4{ 0.85f, 0.85f, 0.85f, 0.4f };
    field.colors["caretColor"] = text;
    field.colors["selectionColor"] = math::Float4{ accent.x, accent.y, accent.z, 0.5f };
    field.constants["caretWidth"] = 1.0f;

    ThemeEntry& checkBox = theme.entries["CheckBox"] = textEntry();
    ThemeProperties& check = checkBox.properties[ControlState::Normal];
    check.styleBoxes["unchecked"] = flat(panel, 3.0f, math::Float4{ 1.0f, 1.0f, 1.0f, 0.35f }, 0.0f);
    check.styleBoxes["checked"] = flat(accent, 3.0f, accent, 0.0f);
    check.styleBoxes["focus"] = focus;
    // A faint highlight behind the whole control while the pointer is over it or holds it down; none when normal
    check.styleBoxes["hover"] = flat(math::Float4{ 1.0f, 1.0f, 1.0f, 0.04f }, 3.0f, math::Float4{}, 0.0f);
    check.styleBoxes["pressed"] = flat(math::Float4{ 1.0f, 1.0f, 1.0f, 0.08f }, 3.0f, math::Float4{}, 0.0f);
    check.constants["checkSize"] = 16.0f;
    check.constants["separation"] = 8.0f;

    ThemeEntry& slider = theme.entries["Slider"];
    ThemeProperties& sliderNormal = slider.properties[ControlState::Normal];
    sliderNormal.styleBoxes["slider"] = flat(panel, 2.0f, edge, 0.0f);
    sliderNormal.styleBoxes["grabberArea"] = flat(accent, 2.0f, math::Float4{}, 0.0f);
    sliderNormal.styleBoxes["grabber"] = flat(text, 8.0f, outline, 0.0f);
    sliderNormal.styleBoxes["focus"] = focus;
    sliderNormal.constants["trackHeight"] = 4.0f;
    sliderNormal.constants["grabberSize"] = 16.0f;
    slider.properties[ControlState::Hover].styleBoxes["grabber"] = flat(math::Float4{ 1.0f, 1.0f, 1.0f, 1.0f }, 8.0f, outline, 0.0f);
    slider.properties[ControlState::Disabled].styleBoxes["grabber"] = flat(disabledText, 8.0f, outline, 0.0f);

    // Its bar's properties are the ScrollBar entry's
    ThemeEntry& itemList = theme.entries["ItemList"] = textEntry();
    ThemeProperties& list = itemList.properties[ControlState::Normal];
    list.styleBoxes["panel"] = flat(panel, 4.0f, edge, 4.0f);
    list.styleBoxes["hovered"] = flat(math::Float4{ 1.0f, 1.0f, 1.0f, 0.06f }, 3.0f, math::Float4{}, 0.0f);
    list.styleBoxes["selected"] = flat(accent, 3.0f, math::Float4{}, 0.0f);
    list.styleBoxes["focus"] = focus;
    list.colors["fontSelectedColor"] = math::Float4{ 1.0f, 1.0f, 1.0f, 1.0f };
    list.constants["itemMargin"] = 4.0f;

    // Every scroll bar, whichever control it is on (ScrollBar::themeType)
    ThemeProperties& scrollBar = theme.entries["ScrollBar"].properties[ControlState::Normal];
    scrollBar.styleBoxes["scroll"] = flat(panel, 4.0f, math::Float4{}, 0.0f);
    scrollBar.styleBoxes["grabber"] = flat(math::Float4{ 1.0f, 1.0f, 1.0f, 0.25f }, 4.0f, math::Float4{}, 0.0f);
    scrollBar.styleBoxes["grabberHighlight"] = flat(math::Float4{ 1.0f, 1.0f, 1.0f, 0.4f }, 4.0f, math::Float4{}, 0.0f);
    scrollBar.styleBoxes["grabberPressed"] = flat(accent, 4.0f, math::Float4{}, 0.0f);
    scrollBar.constants["scrollBarWidth"] = 8.0f;
    scrollBar.constants["scrollStep"] = 48.0f;

    // Its boxes and text come from Button through its theme type chain, its popup and list from Popup and ItemList
    theme.entries["OptionButton"].properties[ControlState::Normal].constants["maxVisibleItems"] = 10.0f;

    // Nearly opaque, as it shows over the controls below it
    theme.entries["Popup"].properties[ControlState::Normal].styleBoxes["panel"] = flat(math::Float4{ 0.02f, 0.022f, 0.03f, 0.97f }, 6.0f, edge, 4.0f);
    return theme;
}

auto Control::themeColor(std::string_view name, ControlState state, std::string_view type) const -> std::optional<math::Float4>
{
    const math::Float4* found = PropertyLookup{ *this, state, [name](const ThemeProperties& p) { return byName(p.colors, name); }, type }.find();
    return found ? std::optional{ *found } : std::nullopt;
}

auto Control::themeConstant(std::string_view name, ControlState state, std::string_view type) const -> std::optional<float>
{
    const float* found = PropertyLookup{ *this, state, [name](const ThemeProperties& p) { return byName(p.constants, name); }, type }.find();
    return found ? std::optional{ *found } : std::nullopt;
}

auto Control::themeStyleBox(std::string_view name, ControlState state, std::string_view type) const -> const StyleBox*
{
    return PropertyLookup{ *this, state, [name](const ThemeProperties& p) { return byName(p.styleBoxes, name); }, type }.find();
}

auto Control::themeFont(ControlState state, std::string_view type) const -> assets::AssetRef<Font>
{
    const PropertyLookup lookup{ *this, state, [](const ThemeProperties& p) { return p.font ? &*p.font : nullptr; }, type };
    if (const auto* found = lookup.find(); found && found->get())
        return *found;
    if (const auto* fallback = lookup.inDefaultTheme())
        return *fallback;
    return {};
}

auto Control::themeFontSize(ControlState state, std::string_view type) const -> float
{
    const float* found = PropertyLookup{ *this, state, [](const ThemeProperties& p) { return p.fontSize ? &*p.fontSize : nullptr; }, type }.find();
    return found ? *found : 16.0f;
}
}
