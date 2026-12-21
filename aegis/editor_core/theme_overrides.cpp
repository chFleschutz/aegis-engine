module;

#include <cassert>

module aegis.editor.core;
import std;
import aegis.assets.data;
import aegis.math;
import aegis.reflect;
import aegis.ui;

namespace aegis::editor
{
namespace
{
// One value of each kind, for the fields of themeValueType
struct ThemeValues
{
    math::Float4 color{ 1.0f, 1.0f, 1.0f, 1.0f };
    float constant{ 0.0f };
    assets::AssetRef<ui::Font> font;
    float fontSize{ 16.0f };
};

constexpr float defaultFontSize{ 16.0f };

// The types the section's widgets show, registered once
auto sectionTypes() -> const reflect::TypeRegistry&
{
    static const reflect::TypeRegistry types = [] {
        reflect::TypeRegistry registry;
        constexpr auto color = reflect::FieldWidget::Color;
        const reflect::FieldMeta length{ .min = 0.0, .step = 0.5 };
        const reflect::FieldMeta margin{ .step = 1.0, .tooltip = "The space a control keeps free inside the box for its content, in UI units" };

        auto values = registry.settings<ThemeValues>("ThemeValues");
        if (values)
        {
            values->field("color", &ThemeValues::color, { .widget = color, .tooltip = "Stored linear" })
                .field("constant", &ThemeValues::constant, { .step = 0.5, .tooltip = "In UI units" })
                .field("font", &ThemeValues::font)
                .field("fontSize", &ThemeValues::fontSize, { .min = 1.0, .step = 0.5, .tooltip = "The em size, in UI units" });
        }
        assert(values && values->status());

        auto flat = registry.settings<ui::FlatStyleBox>("FlatStyleBox");
        if (flat)
        {
            using Box = ui::FlatStyleBox;
            flat->field("fillColor", &Box::fillColor, { .widget = color })
                .property("cornerTopLeft", [](const Box& box) { return box.cornerRadius.topLeft; }, [](Box& box, float value) { box.cornerRadius.topLeft = value; }, length)
                .property("cornerTopRight", [](const Box& box) { return box.cornerRadius.topRight; }, [](Box& box, float value) { box.cornerRadius.topRight = value; }, length)
                .property("cornerBottomRight", [](const Box& box) { return box.cornerRadius.bottomRight; }, [](Box& box, float value) { box.cornerRadius.bottomRight = value; }, length)
                .property("cornerBottomLeft", [](const Box& box) { return box.cornerRadius.bottomLeft; }, [](Box& box, float value) { box.cornerRadius.bottomLeft = value; }, length)
                .field("borderWidth", &Box::borderWidth, { .min = 0.0, .step = 0.5, .tooltip = "Drawn inside the rectangle, over the fill" })
                .field("borderColor", &Box::borderColor, { .widget = color })
                .field("shadowColor", &Box::shadowColor, { .widget = color })
                .field("shadowSize", &Box::shadowSize, { .min = 0.0, .step = 0.5, .tooltip = "How wide the blurred copy behind the box is" })
                .field("shadowOffset", &Box::shadowOffset, { .step = 0.5 })
                .property("contentMarginLeft", [](const Box& box) { return box.contentMargins.left; }, [](Box& box, float value) { box.contentMargins.left = value; }, margin)
                .property("contentMarginTop", [](const Box& box) { return box.contentMargins.top; }, [](Box& box, float value) { box.contentMargins.top = value; }, margin)
                .property("contentMarginRight", [](const Box& box) { return box.contentMargins.right; }, [](Box& box, float value) { box.contentMargins.right = value; }, margin)
                .property("contentMarginBottom", [](const Box& box) { return box.contentMargins.bottom; }, [](Box& box, float value) { box.contentMargins.bottom = value; }, margin);
        }
        assert(flat && flat->status());

        auto textured = registry.settings<ui::TextureStyleBox>("TextureStyleBox");
        if (textured)
        {
            using Box = ui::TextureStyleBox;
            const reflect::FieldMeta slice{ .min = 0.0, .step = 1.0, .tooltip = "Where the slices are cut, in the texture's pixels from the edge" };
            textured->field("texture", &Box::texture)
                .property("sliceMarginLeft", [](const Box& box) { return box.sliceMargins.left; }, [](Box& box, float value) { box.sliceMargins.left = value; }, slice)
                .property("sliceMarginTop", [](const Box& box) { return box.sliceMargins.top; }, [](Box& box, float value) { box.sliceMargins.top = value; }, slice)
                .property("sliceMarginRight", [](const Box& box) { return box.sliceMargins.right; }, [](Box& box, float value) { box.sliceMargins.right = value; }, slice)
                .property("sliceMarginBottom", [](const Box& box) { return box.sliceMargins.bottom; }, [](Box& box, float value) { box.sliceMargins.bottom = value; }, slice)
                .field("tint", &Box::tint, { .widget = color, .tooltip = "Multiplies the texture's color" })
                .property("contentMarginLeft", [](const Box& box) { return box.contentMargins.left; }, [](Box& box, float value) { box.contentMargins.left = value; }, margin)
                .property("contentMarginTop", [](const Box& box) { return box.contentMargins.top; }, [](Box& box, float value) { box.contentMargins.top = value; }, margin)
                .property("contentMarginRight", [](const Box& box) { return box.contentMargins.right; }, [](Box& box, float value) { box.contentMargins.right = value; }, margin)
                .property("contentMarginBottom", [](const Box& box) { return box.contentMargins.bottom; }, [](Box& box, float value) { box.contentMargins.bottom = value; }, margin);
        }
        assert(textured && textured->status());
        return registry;
    }();
    return types;
}

template<class T>
auto sectionType() -> const reflect::TypeInfo&
{
    const auto* type = sectionTypes().find<T>();
    assert(type);
    return *type;
}

// The member `name` of a by-name property map, or null
template<class Map>
auto byName(const Map& map, std::string_view name) -> const typename Map::mapped_type*
{
    const auto found = map.find(name);
    return found == map.end() ? nullptr : &found->second;
}

// The first property 'get' finds for 'state' (then the normal state) in the control's overrides, then in the entries
// of its theme type chain in 'theme', then in the default theme's
template<class Get>
auto lookUp(const ui::Control& control, const ui::Theme* theme, ui::ControlState state, Get get) -> std::invoke_result_t<const Get&, const ui::ThemeProperties&>
{
    const auto inStates = [&](const ui::ThemeStates& states) {
        auto found = get(states[state]);
        return found ? found : get(states[ui::ControlState::Normal]);
    };
    if (auto found = inStates(control.themeOverrides()))
        return found;
    for (const ui::Theme* each : { theme, &ui::ControlTree::defaultTheme() })
    {
        for (const std::string_view type : control.themeTypes())
        {
            const ui::ThemeEntry* entry = each ? each->find(type) : nullptr;
            if (!entry)
                continue;
            if (auto found = inStates(entry->properties))
                return found;
        }
    }
    return nullptr;
}
}

auto controlStateName(ui::ControlState state) -> std::string_view
{
    switch (state)
    {
    case ui::ControlState::Normal: return "Normal";
    case ui::ControlState::Hover: return "Hover";
    case ui::ControlState::Pressed: return "Pressed";
    case ui::ControlState::Disabled: return "Disabled";
    case ui::ControlState::Focused: return "Focused";
    }
    return "Unknown";
}

auto themeOverrideLabel(const ThemeOverride& property) -> std::string
{
    switch (property.kind)
    {
    case ThemeOverrideKind::Font: return "Font";
    case ThemeOverrideKind::FontSize: return "Font Size";
    default: return fieldLabel(property.name);
    }
}

auto nearestReadyTheme(const ui::Control& control, const ReadyTheme& ready) -> const ui::Theme*
{
    if (!ready)
        return nullptr;
    for (const ui::Control* current = &control; current; current = current->parent())
    {
        if (!current->theme().id().valid())
            continue;
        if (const ui::Theme* theme = ready(current->theme()))
            return theme;
    }
    return nullptr;
}

auto setThemeOverrides(const ui::ThemeProperties& properties) -> std::vector<ThemeOverride>
{
    std::vector<ThemeOverride> set;
    for (const auto& name : properties.colors | std::views::keys)
        set.push_back({ .kind = ThemeOverrideKind::Color, .name = name });
    for (const auto& name : properties.constants | std::views::keys)
        set.push_back({ .kind = ThemeOverrideKind::Constant, .name = name });
    if (properties.font)
        set.push_back({ .kind = ThemeOverrideKind::Font });
    if (properties.fontSize)
        set.push_back({ .kind = ThemeOverrideKind::FontSize });
    for (const auto& name : properties.styleBoxes | std::views::keys)
        set.push_back({ .kind = ThemeOverrideKind::StyleBox, .name = name });
    return set;
}

auto addableThemeOverrides(const ui::Control& control, const ui::Theme* theme, ui::ControlState state) -> std::vector<ThemeOverride>
{
    std::set<std::string, std::less<>> colors;
    std::set<std::string, std::less<>> constants;
    std::set<std::string, std::less<>> styleBoxes;
    std::vector<const ui::ThemeEntry*> entries;
    for (const ui::Theme* each : { &ui::ControlTree::defaultTheme(), theme })
    {
        for (const std::string_view type : control.themeTypes())
        {
            if (const ui::ThemeEntry* entry = each ? each->find(type) : nullptr)
                entries.push_back(entry);
        }
    }
    for (const ui::ThemeEntry* entry : entries)
    {
        for (const auto& properties : entry->properties.states)
        {
            for (const auto& name : properties.colors | std::views::keys)
                colors.insert(name);
            for (const auto& name : properties.constants | std::views::keys)
                constants.insert(name);
            for (const auto& name : properties.styleBoxes | std::views::keys)
                styleBoxes.insert(name);
        }
    }

    const ui::ThemeProperties& set = control.themeOverrides()[state];
    std::vector<ThemeOverride> addable;
    for (const auto& name : colors)
    {
        if (!set.colors.contains(name))
            addable.push_back({ .kind = ThemeOverrideKind::Color, .name = name });
    }
    for (const auto& name : constants)
    {
        if (!set.constants.contains(name))
            addable.push_back({ .kind = ThemeOverrideKind::Constant, .name = name });
    }
    for (const auto& name : styleBoxes)
    {
        if (!set.styleBoxes.contains(name))
            addable.push_back({ .kind = ThemeOverrideKind::StyleBox, .name = name });
    }
    if (!set.font)
        addable.push_back({ .kind = ThemeOverrideKind::Font });
    if (!set.fontSize)
        addable.push_back({ .kind = ThemeOverrideKind::FontSize });
    return addable;
}

auto withThemeOverride(const ui::Control& control, const ui::Theme* theme, ui::ControlState state, const ThemeOverride& property) -> ui::ThemeStates
{
    ui::ThemeStates overrides = control.themeOverrides();
    ui::ThemeProperties& properties = overrides[state];
    switch (property.kind)
    {
    case ThemeOverrideKind::Color:
    {
        const auto* found = lookUp(control, theme, state, [&](const ui::ThemeProperties& p) { return byName(p.colors, property.name); });
        properties.colors[property.name] = found ? *found : ThemeValues{}.color;
        break;
    }
    case ThemeOverrideKind::Constant:
    {
        const auto* found = lookUp(control, theme, state, [&](const ui::ThemeProperties& p) { return byName(p.constants, property.name); });
        properties.constants[property.name] = found ? *found : 0.0f;
        break;
    }
    case ThemeOverrideKind::Font:
    {
        const auto* found = lookUp(control, theme, state, [](const ui::ThemeProperties& p) { return p.font ? &*p.font : nullptr; });
        // By its ID, as a document reads it: the canvas requests it
        properties.font = assets::AssetRef<ui::Font>{ found ? found->id() : ui::ControlTree::defaultFontAsset().id() };
        break;
    }
    case ThemeOverrideKind::FontSize:
    {
        const auto* found = lookUp(control, theme, state, [](const ui::ThemeProperties& p) { return p.fontSize ? &*p.fontSize : nullptr; });
        properties.fontSize = found ? *found : defaultFontSize;
        break;
    }
    case ThemeOverrideKind::StyleBox:
    {
        const auto* found = lookUp(control, theme, state, [&](const ui::ThemeProperties& p) { return byName(p.styleBoxes, property.name); });
        ui::StyleBox box = found ? *found : ui::StyleBox{ ui::FlatStyleBox{} };
        // A texture by its ID, as a document reads it
        if (auto* textured = std::get_if<ui::TextureStyleBox>(&box))
            textured->texture = assets::AssetRef<assets::Texture>{ textured->texture.id() };
        properties.styleBoxes[property.name] = std::move(box);
        break;
    }
    }
    return overrides;
}

auto withoutThemeOverride(ui::ThemeStates overrides, ui::ControlState state, const ThemeOverride& property) -> ui::ThemeStates
{
    ui::ThemeProperties& properties = overrides[state];
    switch (property.kind)
    {
    case ThemeOverrideKind::Color: properties.colors.erase(property.name); break;
    case ThemeOverrideKind::Constant: properties.constants.erase(property.name); break;
    case ThemeOverrideKind::Font: properties.font.reset(); break;
    case ThemeOverrideKind::FontSize: properties.fontSize.reset(); break;
    case ThemeOverrideKind::StyleBox: properties.styleBoxes.erase(property.name); break;
    }
    return overrides;
}

auto themeValueType() -> const reflect::TypeInfo&
{
    return sectionType<ThemeValues>();
}

auto themeValueField(ThemeOverrideKind kind) -> const reflect::FieldInfo*
{
    const auto& type = themeValueType();
    switch (kind)
    {
    case ThemeOverrideKind::Color: return type.findField("color");
    case ThemeOverrideKind::Constant: return type.findField("constant");
    case ThemeOverrideKind::Font: return type.findField("font");
    case ThemeOverrideKind::FontSize: return type.findField("fontSize");
    case ThemeOverrideKind::StyleBox: return nullptr;
    }
    return nullptr;
}

auto themeOverrideValue(const ui::ThemeProperties& properties, const ThemeOverride& property) -> std::optional<reflect::Value>
{
    switch (property.kind)
    {
    case ThemeOverrideKind::Color:
    {
        const auto* found = byName(properties.colors, property.name);
        return found ? std::optional{ reflect::Value{ *found } } : std::nullopt;
    }
    case ThemeOverrideKind::Constant:
    {
        const auto* found = byName(properties.constants, property.name);
        return found ? std::optional{ reflect::Value{ *found } } : std::nullopt;
    }
    case ThemeOverrideKind::Font: return properties.font ? std::optional{ reflect::Value{ properties.font->id().value } } : std::nullopt;
    case ThemeOverrideKind::FontSize: return properties.fontSize ? std::optional{ reflect::Value{ *properties.fontSize } } : std::nullopt;
    case ThemeOverrideKind::StyleBox: return std::nullopt;
    }
    return std::nullopt;
}

auto setThemeOverrideValue(ui::ThemeProperties& properties, const ThemeOverride& property, const reflect::Value& value) -> bool
{
    switch (property.kind)
    {
    case ThemeOverrideKind::Color:
    {
        const auto* color = std::get_if<math::Float4>(&value);
        if (color)
            properties.colors[property.name] = *color;
        return color != nullptr;
    }
    case ThemeOverrideKind::Constant:
    {
        const auto* number = std::get_if<float>(&value);
        if (number)
            properties.constants[property.name] = *number;
        return number != nullptr;
    }
    case ThemeOverrideKind::Font:
    {
        const auto* id = std::get_if<std::uint64_t>(&value);
        if (id)
            properties.font = assets::AssetRef<ui::Font>{ assets::AssetId{ *id } };
        return id != nullptr;
    }
    case ThemeOverrideKind::FontSize:
    {
        const auto* size = std::get_if<float>(&value);
        if (size)
            properties.fontSize = *size;
        return size != nullptr;
    }
    case ThemeOverrideKind::StyleBox: return false;
    }
    return false;
}

auto flatStyleBoxType() -> const reflect::TypeInfo&
{
    return sectionType<ui::FlatStyleBox>();
}

auto textureStyleBoxType() -> const reflect::TypeInfo&
{
    return sectionType<ui::TextureStyleBox>();
}

auto withStyleBoxKind(const ui::StyleBox& box, bool textured) -> ui::StyleBox
{
    if (std::holds_alternative<ui::TextureStyleBox>(box) == textured)
        return box;
    if (textured)
        return ui::TextureStyleBox{ .contentMargins = ui::contentMargins(box) };
    return ui::FlatStyleBox{ .contentMargins = ui::contentMargins(box) };
}
}
