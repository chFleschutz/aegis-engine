export module aegis.ui:registration;
import std;
import aegis.assets.data;
import aegis.math;
import aegis.reflect;
import :control;
import :control_tree;
import :display;
import :geometry;
import :error;
import :input;
import :interactive;
import :item_list;
import :scroll_container;
import :text_layout;
import :theme;

export template<>
struct aegis::reflect::EnumNames<aegis::ui::ScrollMode>
{
    static constexpr auto values = std::to_array<std::pair<std::string_view, aegis::ui::ScrollMode>>({
        { "Disabled", aegis::ui::ScrollMode::Disabled },
        { "Auto", aegis::ui::ScrollMode::Auto },
        { "ShowAlways", aegis::ui::ScrollMode::ShowAlways },
        { "ShowNever", aegis::ui::ScrollMode::ShowNever },
    });
};

export template<>
struct aegis::reflect::EnumNames<aegis::ui::ActionMode>
{
    static constexpr auto values = std::to_array<std::pair<std::string_view, aegis::ui::ActionMode>>({
        { "Press", aegis::ui::ActionMode::Press },
        { "Release", aegis::ui::ActionMode::Release },
    });
};

export template<>
struct aegis::reflect::EnumNames<aegis::ui::SizeAlign>
{
    static constexpr auto values = std::to_array<std::pair<std::string_view, aegis::ui::SizeAlign>>({
        { "Fill", aegis::ui::SizeAlign::Fill },
        { "Start", aegis::ui::SizeAlign::Start },
        { "Center", aegis::ui::SizeAlign::Center },
        { "End", aegis::ui::SizeAlign::End },
    });
};

export template<>
struct aegis::reflect::EnumNames<aegis::ui::HorizontalAlign>
{
    static constexpr auto values = std::to_array<std::pair<std::string_view, aegis::ui::HorizontalAlign>>({
        { "Start", aegis::ui::HorizontalAlign::Start },
        { "Center", aegis::ui::HorizontalAlign::Center },
        { "End", aegis::ui::HorizontalAlign::End },
    });
};

export template<>
struct aegis::reflect::EnumNames<aegis::ui::VerticalAlign>
{
    static constexpr auto values = std::to_array<std::pair<std::string_view, aegis::ui::VerticalAlign>>({
        { "Top", aegis::ui::VerticalAlign::Top },
        { "Center", aegis::ui::VerticalAlign::Center },
        { "Bottom", aegis::ui::VerticalAlign::Bottom },
    });
};

export template<>
struct aegis::reflect::EnumNames<aegis::ui::TextureStretch>
{
    static constexpr auto values = std::to_array<std::pair<std::string_view, aegis::ui::TextureStretch>>({
        { "Stretch", aegis::ui::TextureStretch::Stretch },
        { "KeepAspect", aegis::ui::TextureStretch::KeepAspect },
        { "Center", aegis::ui::TextureStretch::Center },
    });
};

export template<>
struct aegis::reflect::EnumNames<aegis::ui::ScaleMode>
{
    static constexpr auto values = std::to_array<std::pair<std::string_view, aegis::ui::ScaleMode>>({
        { "ReferenceResolution", aegis::ui::ScaleMode::ReferenceResolution },
        { "Dpi", aegis::ui::ScaleMode::Dpi },
    });
};

export template<>
struct aegis::reflect::EnumNames<aegis::ui::MouseFilter>
{
    static constexpr auto values = std::to_array<std::pair<std::string_view, aegis::ui::MouseFilter>>({
        { "Stop", aegis::ui::MouseFilter::Stop },
        { "Ignore", aegis::ui::MouseFilter::Ignore },
    });
};

export template<>
struct aegis::reflect::EnumNames<aegis::ui::FocusMode>
{
    static constexpr auto values = std::to_array<std::pair<std::string_view, aegis::ui::FocusMode>>({
        { "None", aegis::ui::FocusMode::None },
        { "Click", aegis::ui::FocusMode::Click },
        { "All", aegis::ui::FocusMode::All },
    });
};

export namespace aegis::ui
{
// Creates a control of a registered type; registerControl attaches it to the type's TypeInfo. (TypeInfo::construct
// makes a shared_ptr, and a control tree owns its controls through unique_ptr.)
struct ControlFactory
{
    std::function<std::unique_ptr<Control>()> create;
};

namespace detail
{
// Registers the four edges of a Sides that `get(const T&)` returns and `set(T&, Sides)` stores, as the float fields
// `<prefix>Left`, `<prefix>Top`, `<prefix>Right` and `<prefix>Bottom`.
template<class T, class Get, class Set>
void addSideFields(reflect::TypeBuilder<T>& builder, std::string_view prefix, Get get, Set set, const reflect::FieldMeta& meta)
{
    constexpr std::array sides{
        std::pair{ "Left", &Sides::left },
        std::pair{ "Top", &Sides::top },
        std::pair{ "Right", &Sides::right },
        std::pair{ "Bottom", &Sides::bottom },
    };
    for (const auto& [edge, member] : sides)
    {
        builder.property(
            std::format("{}{}", prefix, edge),
            [get, member](const T& object) -> float { return get(object).*member; },
            [get, set, member](T& object, float value) {
                Sides edges = get(object);
                edges.*member = value;
                set(object, edges);
            },
            meta);
    }
}

// Registers Control's own fields on a control type's builder: its visibility, whether it is disabled, its mouse filter,
// focus mode, anchors, offsets, custom minimum size, size flags, stretch ratio, clipping and theme. The name and the control ID are the control's identity, not fields.
template<std::derived_from<Control> T>
void addControlFields(reflect::TypeBuilder<T>& builder)
{
    builder.property(
        "visible",
        [](const T& control) { return control.visible(); },
        [](T& control, bool visible) { control.setVisible(visible); });
    builder.property(
        "disabled",
        [](const T& control) { return control.disabled(); },
        [](T& control, bool disabled) { control.setDisabled(disabled); },
        { .tooltip = "Takes no input, and draws in its theme's disabled state", .group = "Input" });
    builder.property(
        "mouseFilter",
        [](const T& control) { return control.mouseFilter(); },
        [](T& control, MouseFilter filter) { control.setMouseFilter(filter); },
        { .tooltip = "Stop takes the pointer over its rectangle; Ignore lets it pass to the controls below and the game", .group = "Input" });
    builder.property(
        "focusMode",
        [](const T& control) { return control.focusMode(); },
        [](T& control, FocusMode mode) { control.setFocusMode(mode); },
        { .tooltip = "What gives it the focus: All a click and Tab, Click a click only, None nothing", .group = "Input" });
    addSideFields(
        builder, "anchor",
        [](const T& control) { return control.anchors(); },
        [](T& control, const Sides& anchors) { control.setAnchors(anchors); },
        { .step = 0.01, .tooltip = "Where the edge sits as a fraction of the parent's rectangle", .group = "Layout" });
    addSideFields(
        builder, "offset",
        [](const T& control) { return control.offsets(); },
        [](T& control, const Sides& offsets) { control.setOffsets(offsets); },
        { .step = 1.0, .tooltip = "What is added to the anchored edge, in UI units", .group = "Layout" });
    builder.property(
        "customMinimumSize",
        [](const T& control) { return control.customMinimumSize(); },
        [](T& control, math::Float2 size) { control.setCustomMinimumSize(size); },
        { .min = 0.0, .step = 1.0, .group = "Layout" });
    builder.property(
        "horizontalAlign",
        [](const T& control) { return control.horizontalSizeFlags().align; },
        [](T& control, SizeAlign align) { control.setHorizontalSizeFlags({ .align = align, .expand = control.horizontalSizeFlags().expand }); },
        { .tooltip = "How a container places it horizontally", .group = "Container sizing" });
    builder.property(
        "horizontalExpand",
        [](const T& control) { return control.horizontalSizeFlags().expand; },
        [](T& control, bool expand) { control.setHorizontalSizeFlags({ .align = control.horizontalSizeFlags().align, .expand = expand }); },
        { .tooltip = "Takes a share of the width a container has left", .group = "Container sizing" });
    builder.property(
        "verticalAlign",
        [](const T& control) { return control.verticalSizeFlags().align; },
        [](T& control, SizeAlign align) { control.setVerticalSizeFlags({ .align = align, .expand = control.verticalSizeFlags().expand }); },
        { .tooltip = "How a container places it vertically", .group = "Container sizing" });
    builder.property(
        "verticalExpand",
        [](const T& control) { return control.verticalSizeFlags().expand; },
        [](T& control, bool expand) { control.setVerticalSizeFlags({ .align = control.verticalSizeFlags().align, .expand = expand }); },
        { .tooltip = "Takes a share of the height a container has left", .group = "Container sizing" });
    builder.property(
        "stretchRatio",
        [](const T& control) { return control.stretchRatio(); },
        [](T& control, float ratio) { control.setStretchRatio(ratio); },
        { .min = 0.0, .step = 0.1, .tooltip = "Its share of the space left against its siblings that expand too", .group = "Container sizing" });
    builder.property(
        "clipChildren",
        [](const T& control) { return control.clipChildren(); },
        [](T& control, bool clip) { control.setClipChildren(clip); },
        { .tooltip = "Cuts its drawing and its children's to its rectangle" });
    builder.property(
        "theme",
        [](const T& control) -> const assets::AssetRef<Theme>& { return control.theme(); },
        [](T& control, assets::AssetRef<Theme> theme) { control.setTheme(std::move(theme)); },
        { .tooltip = "The theme it and its children look their style up in before the default theme", .group = "Theme" });
    builder.property(
        "themeVariation",
        [](const T& control) -> const std::string& { return control.themeVariation(); },
        [](T& control, std::string variation) { control.setThemeVariation(std::move(variation)); },
        { .tooltip = "The theme variation it is styled as, before its control type", .group = "Theme" });
}
}

// Registers `T` as a control named `name`: in reflect::TypeCategory::Control, with Control recorded as its base
// (TypeInfo::as<Control>), a ControlFactory attached when T is default constructible, and Control's own fields.
// Chain T's own fields on the builder it returns, as with scripting::registerScript, and they come after Control's; the
// ones T declares with AEGIS_FIELD come before.
template<std::derived_from<Control> T>
[[nodiscard]] auto registerControl(reflect::TypeRegistry& types, std::string_view name) -> std::expected<reflect::TypeBuilder<T>, reflect::Error>
{
    auto builder = types.control<T>(name);
    if (!builder)
        return builder;
    builder->template base<Control>();
    if constexpr (std::default_initializable<T>)
        builder->attach(ControlFactory{ .create = [] { return std::unique_ptr<Control>{ std::make_unique<T>() }; } });
    detail::addControlFields(*builder);
    return builder;
}

// Registers the built-in controls and their fields: Control itself, Row, Column, Grid, Margin, Center, Label, Box,
// TextureRect, ProgressBar, Button, CheckBox, Slider, ScrollContainer, ItemList, LineEdit, Popup and OptionButton.
auto registerControls(reflect::TypeRegistry& types) -> std::expected<void, reflect::Error>;

// Creates a control by its registered name. Fails with UnknownControl when no type has that name, WrongCategory when
// it is not a control and NotConstructible when it has no ControlFactory.
[[nodiscard]] auto createControl(const reflect::TypeRegistry& types, std::string_view name) -> std::expected<std::unique_ptr<Control>, Error>;
}
