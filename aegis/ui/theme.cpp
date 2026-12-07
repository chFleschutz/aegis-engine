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
// the property in a ThemeProperties, or null.
template<class Get>
class PropertyLookup
{
public:
    using Result = std::invoke_result_t<const Get&, const ThemeProperties&>;

    PropertyLookup(const Control& control, ControlState state, Get get) :
        m_control{ control },
        m_state{ state },
        m_get{ std::move(get) }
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

    // The control's theme variation, the bases it falls back to, then its control type
    [[nodiscard]] auto inTheme(const Theme& theme) const -> Result
    {
        const std::string_view type = m_control.themeType();
        std::string_view name = m_control.themeVariation().empty() ? type : std::string_view{ m_control.themeVariation() };
        for (int step = 0; step < maxBaseChain; ++step)
        {
            const ThemeEntry* entry = theme.find(name);
            if (entry)
            {
                if (Result found = inStates(entry->properties))
                    return found;
            }
            if (name == type)
                return Result{};
            name = entry && !entry->base.empty() ? std::string_view{ entry->base } : type;
        }
        const ThemeEntry* entry = theme.find(type);
        return entry ? inStates(entry->properties) : Result{};
    }

    const Control& m_control;
    ControlState m_state;
    Get m_get;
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

    const auto font = assets::AssetRef<Font>::ready(assets::AssetId{}, ControlTree::defaultFont());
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
    return theme;
}

auto Control::themeColor(std::string_view name, ControlState state) const -> std::optional<math::Float4>
{
    const math::Float4* found = PropertyLookup{ *this, state, [name](const ThemeProperties& p) { return byName(p.colors, name); } }.find();
    return found ? std::optional{ *found } : std::nullopt;
}

auto Control::themeConstant(std::string_view name, ControlState state) const -> std::optional<float>
{
    const float* found = PropertyLookup{ *this, state, [name](const ThemeProperties& p) { return byName(p.constants, name); } }.find();
    return found ? std::optional{ *found } : std::nullopt;
}

auto Control::themeStyleBox(std::string_view name, ControlState state) const -> const StyleBox*
{
    return PropertyLookup{ *this, state, [name](const ThemeProperties& p) { return byName(p.styleBoxes, name); } }.find();
}

auto Control::themeFont(ControlState state) const -> assets::AssetRef<Font>
{
    const PropertyLookup lookup{ *this, state, [](const ThemeProperties& p) { return p.font ? &*p.font : nullptr; } };
    if (const auto* found = lookup.find(); found && found->get())
        return *found;
    if (const auto* fallback = lookup.inDefaultTheme())
        return *fallback;
    return {};
}

auto Control::themeFontSize(ControlState state) const -> float
{
    const float* found = PropertyLookup{ *this, state, [](const ThemeProperties& p) { return p.fontSize ? &*p.fontSize : nullptr; } }.find();
    return found ? *found : 16.0f;
}
}
