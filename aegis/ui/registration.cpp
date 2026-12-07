module aegis.ui;
import std;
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
        label->property("text", [](const Label& l) -> const std::string& { return l.text(); }, [](Label& l, std::string value) { l.setText(std::move(value)); }, { .tooltip = "The text it shows; a line break starts a new line" });
        label->property("fontSize", [](const Label& l) { return l.fontSize(); }, [](Label& l, float value) { l.setFontSize(value); }, { .min = 1.0, .step = 1.0, .tooltip = "The em size, in UI units" });
        label->property("horizontalTextAlign", [](const Label& l) { return l.horizontalTextAlign(); }, [](Label& l, HorizontalAlign value) { l.setHorizontalTextAlign(value); }, { .tooltip = "Where each line sits across the label", .group = "Text" });
        label->property("verticalTextAlign", [](const Label& l) { return l.verticalTextAlign(); }, [](Label& l, VerticalAlign value) { l.setVerticalTextAlign(value); }, { .tooltip = "Where the lines sit down the label", .group = "Text" });
        label->property("wrap", [](const Label& l) { return l.wrap(); }, [](Label& l, bool value) { l.setWrap(value); }, { .tooltip = "Breaks lines at spaces to the label's width", .group = "Text" });
        label->property("ellipsis", [](const Label& l) { return l.ellipsis(); }, [](Label& l, bool value) { l.setEllipsis(value); }, { .tooltip = "Ends text that overflows the label with an ellipsis", .group = "Text" });
    }
    return finished(label);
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
