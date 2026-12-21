module aegis.ui;
import std;
import aegis.assets.data;
import aegis.math;
import aegis.reflect;

namespace aegis::ui
{
namespace
{
// The builder's status after a registration, or its error.
template<class T>
auto finished(const std::expected<reflect::TypeBuilder<T>, reflect::Error>& builder) -> std::expected<void, reflect::Error>
{
    if (!builder)
        return std::unexpected{ builder.error() };
    return builder->status();
}

// Registers a button's `actionMode` field
template<std::derived_from<BaseButton> T>
void addActionMode(reflect::TypeBuilder<T>& builder)
{
    builder.property(
        "actionMode",
        [](const T& button) { return button.actionMode(); },
        [](T& button, ActionMode mode) { button.setActionMode(mode); },
        { .tooltip = "When the pointer activates it: Press when the button goes down on it, Release when it goes up over it", .group = "Input" });
}
}

auto registerControls(reflect::TypeRegistry& types) -> std::expected<void, reflect::Error>
{
    const reflect::FieldMeta separation{ .min = 0.0, .step = 1.0, .tooltip = "The space between two children, in UI units" };

    if (auto control = registerControl<Control>(types, "Control"); !finished(control))
        return finished(control);

    auto row = registerControl<Row>(types, "Row");
    if (row)
        row->property("separation", [](const Row& box) { return box.separation(); }, [](Row& box, float value) { box.setSeparation(value); }, separation);
    if (auto done = finished(row); !done)
        return done;

    auto column = registerControl<Column>(types, "Column");
    if (column)
        column->property("separation", [](const Column& box) { return box.separation(); }, [](Column& box, float value) { box.setSeparation(value); }, separation);
    if (auto done = finished(column); !done)
        return done;

    auto grid = registerControl<Grid>(types, "Grid");
    if (grid)
    {
        grid->property("columns", [](const Grid& g) { return g.columns(); }, [](Grid& g, std::int32_t value) { g.setColumns(value); }, { .min = 1.0, .step = 1.0, .tooltip = "The number of cells per row" });
        grid->property("horizontalSeparation", [](const Grid& g) { return g.horizontalSeparation(); }, [](Grid& g, float value) { g.setHorizontalSeparation(value); }, { .min = 0.0, .step = 1.0, .tooltip = "The space between two columns, in UI units" });
        grid->property("verticalSeparation", [](const Grid& g) { return g.verticalSeparation(); }, [](Grid& g, float value) { g.setVerticalSeparation(value); }, { .min = 0.0, .step = 1.0, .tooltip = "The space between two rows, in UI units" });
    }
    if (auto done = finished(grid); !done)
        return done;

    auto margin = registerControl<Margin>(types, "Margin");
    if (margin)
    {
        detail::addSideFields(
            *margin, "margin",
            [](const Margin& m) { return m.margins(); },
            [](Margin& m, const Sides& margins) { m.setMargins(margins); },
            { .min = 0.0, .step = 1.0, .tooltip = "The space kept free inside the edge, in UI units" });
    }
    if (auto done = finished(margin); !done)
        return done;

    if (auto done = finished(registerControl<Center>(types, "Center")); !done)
        return done;

    auto label = registerControl<Label>(types, "Label");
    if (label)
    {
        label->property("text", [](const Label& l) -> const std::string& { return l.text(); }, [](Label& l, std::string value) { l.setText(std::move(value)); }, { .widget = reflect::FieldWidget::MultilineText, .tooltip = "The text it shows; a line break starts a new line" });
        label->property("fontSize", [](const Label& l) { return l.fontSize(); }, [](Label& l, float value) { l.setFontSize(value); }, { .min = 0.0, .step = 1.0, .tooltip = "The em size, in UI units; 0 takes the theme's" });
        label->property("horizontalTextAlign", [](const Label& l) { return l.horizontalTextAlign(); }, [](Label& l, HorizontalAlign value) { l.setHorizontalTextAlign(value); }, { .tooltip = "Where each line sits across the label", .group = "Text" });
        label->property("verticalTextAlign", [](const Label& l) { return l.verticalTextAlign(); }, [](Label& l, VerticalAlign value) { l.setVerticalTextAlign(value); }, { .tooltip = "Where the lines sit down the label", .group = "Text" });
        label->property("wrap", [](const Label& l) { return l.wrap(); }, [](Label& l, bool value) { l.setWrap(value); }, { .tooltip = "Breaks lines at spaces to the label's width", .group = "Text" });
        label->property("ellipsis", [](const Label& l) { return l.ellipsis(); }, [](Label& l, bool value) { l.setEllipsis(value); }, { .tooltip = "Ends text that overflows the label with an ellipsis", .group = "Text" });
    }
    if (auto done = finished(label); !done)
        return done;

    if (auto done = finished(registerControl<Box>(types, "Box")); !done)
        return done;

    auto textureRect = registerControl<TextureRect>(types, "TextureRect");
    if (textureRect)
    {
        textureRect->property("texture", [](const TextureRect& t) -> const assets::AssetRef<assets::Texture>& { return t.texture(); }, [](TextureRect& t, assets::AssetRef<assets::Texture> value) { t.setTexture(std::move(value)); }, { .tooltip = "The texture it shows" });
        textureRect->property("stretch", [](const TextureRect& t) { return t.stretch(); }, [](TextureRect& t, TextureStretch value) { t.setStretch(value); }, { .tooltip = "How the texture fits the rectangle" });
        textureRect->property("tint", [](const TextureRect& t) -> const math::Float4& { return t.tint(); }, [](TextureRect& t, math::Float4 value) { t.setTint(value); }, { .widget = reflect::FieldWidget::Color, .tooltip = "Multiplies the texture's color" });
    }
    if (auto done = finished(textureRect); !done)
        return done;

    auto bar = registerControl<ProgressBar>(types, "ProgressBar");
    if (bar)
    {
        bar->property("minimum", [](const ProgressBar& b) { return b.minimum(); }, [](ProgressBar& b, float value) { b.setMinimum(value); }, { .tooltip = "The value of an empty bar" });
        bar->property("maximum", [](const ProgressBar& b) { return b.maximum(); }, [](ProgressBar& b, float value) { b.setMaximum(value); }, { .tooltip = "The value of a full bar" });
        bar->property("value", [](const ProgressBar& b) { return b.value(); }, [](ProgressBar& b, float value) { b.setValue(value); }, { .tooltip = "How far the bar is filled, between the minimum and the maximum" });
        bar->property("showPercentage", [](const ProgressBar& b) { return b.showPercentage(); }, [](ProgressBar& b, bool value) { b.setShowPercentage(value); }, { .tooltip = "Shows the filled part as a percentage in the middle" });
    }
    if (auto done = finished(bar); !done)
        return done;

    auto button = registerControl<Button>(types, "Button");
    if (button)
    {
        button->property("text", [](const Button& b) -> const std::string& { return b.text(); }, [](Button& b, std::string value) { b.setText(std::move(value)); }, { .tooltip = "The text it shows" });
        addActionMode(*button);
    }
    if (auto done = finished(button); !done)
        return done;

    auto checkBox = registerControl<CheckBox>(types, "CheckBox");
    if (checkBox)
    {
        checkBox->property("text", [](const CheckBox& c) -> const std::string& { return c.text(); }, [](CheckBox& c, std::string value) { c.setText(std::move(value)); }, { .tooltip = "The text it shows after the check box" });
        checkBox->property("checked", [](const CheckBox& c) { return c.checked(); }, [](CheckBox& c, bool value) { c.setChecked(value); }, { .tooltip = "Whether it is checked" });
        addActionMode(*checkBox);
    }
    if (auto done = finished(checkBox); !done)
        return done;

    auto slider = registerControl<Slider>(types, "Slider");
    if (slider)
    {
        slider->property("minimum", [](const Slider& s) { return s.minimum(); }, [](Slider& s, float value) { s.setMinimum(value); }, { .tooltip = "The value at the left end" });
        slider->property("maximum", [](const Slider& s) { return s.maximum(); }, [](Slider& s, float value) { s.setMaximum(value); }, { .tooltip = "The value at the right end" });
        slider->property("step", [](const Slider& s) { return s.step(); }, [](Slider& s, float value) { s.setStep(value); }, { .min = 0.0, .tooltip = "The steps the value snaps to from the minimum, and what the arrow keys move it by; 0 for none" });
        slider->property("value", [](const Slider& s) { return s.value(); }, [](Slider& s, float value) { s.setValue(value); }, { .tooltip = "The value, between the minimum and the maximum" });
    }
    if (auto done = finished(slider); !done)
        return done;

    auto scroll = registerControl<ScrollContainer>(types, "ScrollContainer");
    if (scroll)
    {
        const char* modeTooltip = "Disabled lays the children out to its size; Auto shows a bar while the content overflows; ShowAlways always shows one; ShowNever scrolls with no bar";
        scroll->property("horizontalScrollMode", [](const ScrollContainer& s) { return s.horizontalScrollMode(); }, [](ScrollContainer& s, ScrollMode value) { s.setHorizontalScrollMode(value); }, { .tooltip = modeTooltip });
        scroll->property("verticalScrollMode", [](const ScrollContainer& s) { return s.verticalScrollMode(); }, [](ScrollContainer& s, ScrollMode value) { s.setVerticalScrollMode(value); }, { .tooltip = modeTooltip });
        scroll->property("followFocus", [](const ScrollContainer& s) { return s.followFocus(); }, [](ScrollContainer& s, bool value) { s.setFollowFocus(value); }, { .tooltip = "Scrolls to a control below it that takes the focus" });
    }
    if (auto done = finished(scroll); !done)
        return done;

    auto itemList = registerControl<ItemList>(types, "ItemList");
    if (itemList)
    {
        itemList->property("items", [](const ItemList& l) { return l.itemsText(); }, [](ItemList& l, std::string value) { l.setItemsText(value); }, { .widget = reflect::FieldWidget::MultilineText, .tooltip = "The items it lists, one per line" });
        itemList->property("selected", [](const ItemList& l) { return l.selected(); }, [](ItemList& l, std::int32_t value) { l.setSelected(value); }, { .min = -1.0, .step = 1.0, .tooltip = "The selected item's index, -1 for none" });
    }
    if (auto done = finished(itemList); !done)
        return done;

    // Its caret, selection and scroll offset are run-time state: no fields
    auto lineEdit = registerControl<LineEdit>(types, "LineEdit");
    if (lineEdit)
    {
        lineEdit->property("text", [](const LineEdit& l) -> const std::string& { return l.text(); }, [](LineEdit& l, std::string value) { l.setText(std::move(value)); }, { .tooltip = "The text it holds, one line" });
        lineEdit->property("placeholder", [](const LineEdit& l) -> const std::string& { return l.placeholder(); }, [](LineEdit& l, std::string value) { l.setPlaceholder(std::move(value)); }, { .tooltip = "Shown dimmed while the text is empty" });
        lineEdit->property("maxLength", [](const LineEdit& l) { return l.maxLength(); }, [](LineEdit& l, std::int32_t value) { l.setMaxLength(value); }, { .min = 0.0, .step = 1.0, .tooltip = "The most codepoints typing and pasting leave in the text, 0 for no limit" });
        lineEdit->property("editable", [](const LineEdit& l) { return l.editable(); }, [](LineEdit& l, bool value) { l.setEditable(value); }, { .tooltip = "Whether typing and pasting edit the text; a field that isn't still selects and copies" });
    }
    if (auto done = finished(lineEdit); !done)
        return done;

    // Whether it is open is run-time state: no field
    if (auto done = finished(registerControl<Popup>(types, "Popup")); !done)
        return done;

    // Its text is its selected item's, and its popup and list are internal children: no fields of their own
    auto optionButton = registerControl<OptionButton>(types, "OptionButton");
    if (optionButton)
    {
        optionButton->property("items", [](const OptionButton& o) { return o.itemsText(); }, [](OptionButton& o, std::string value) { o.setItemsText(value); }, { .widget = reflect::FieldWidget::MultilineText, .tooltip = "The options it offers, one per line" });
        optionButton->property("selected", [](const OptionButton& o) { return o.selected(); }, [](OptionButton& o, std::int32_t value) { o.setSelected(value); }, { .min = -1.0, .step = 1.0, .tooltip = "The selected option's index, -1 for none" });
        addActionMode(*optionButton);
    }
    return finished(optionButton);
}

auto createControl(const reflect::TypeRegistry& types, std::string_view name) -> std::expected<std::unique_ptr<Control>, Error>
{
    const reflect::TypeInfo* type = types.find(name);
    if (!type)
        return makeError(ErrorCode::UnknownControl, std::format("no control type is registered as '{}'", name));
    if (type->category != reflect::TypeCategory::Control)
        return makeError(ErrorCode::WrongCategory, std::format("'{}' is registered, but not as a control", name));
    const auto* factory = type->attachment<ControlFactory>();
    if (!factory)
        return makeError(ErrorCode::NotConstructible, std::format("control type '{}' cannot be created by name", name));
    return factory->create();
}
}
