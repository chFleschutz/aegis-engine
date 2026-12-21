#include <doctest/doctest.h>

import std;
import aegis.math;
import aegis.reflect;
import aegis.ui;

namespace
{
using namespace aegis;
using namespace aegis::ui;
using aegis::reflect::TypeRegistry;

// A game's own control, registered like a script
class HealthBar : public Control
{
public:
    float fraction{ 1.0f };
};

class NotDefaultConstructible : public Control
{
public:
    explicit NotDefaultConstructible(int) {}
};

struct Plain
{
    int value{ 0 };
};
}

TEST_SUITE("ui::registerControl")
{
    TEST_CASE("creates a registered control by name through the registry")
    {
        TypeRegistry types;
        auto builder = registerControl<HealthBar>(types, "HealthBar");
        REQUIRE(builder.has_value());
        builder->field("fraction", &HealthBar::fraction);
        REQUIRE(builder->status().has_value());

        const reflect::TypeInfo* info = types.find("HealthBar");
        REQUIRE(info != nullptr);
        CHECK(info->category == reflect::TypeCategory::Control);

        auto created = createControl(types, "HealthBar");
        REQUIRE(created.has_value());
        auto* bar = dynamic_cast<HealthBar*>(created->get());
        REQUIRE(bar != nullptr);
        REQUIRE(info->setText(bar, "fraction", "0.25").has_value());
        CHECK(bar->fraction == doctest::Approx(0.25f));
    }

    TEST_CASE("records Control as the base and adds its fields before the type's own")
    {
        TypeRegistry types;
        auto builder = registerControl<HealthBar>(types, "HealthBar");
        REQUIRE(builder.has_value());
        builder->field("fraction", &HealthBar::fraction);

        const reflect::TypeInfo& info = builder->info();
        HealthBar bar;
        CHECK(info.as<Control>(&bar) == static_cast<Control*>(&bar));
        REQUIRE(info.setText(&bar, "anchorRight", "1").has_value());
        REQUIRE(info.setText(&bar, "offsetTop", "-40").has_value());
        REQUIRE(info.setText(&bar, "horizontalAlign", "Center").has_value());
        REQUIRE(info.setText(&bar, "verticalExpand", "true").has_value());
        CHECK(bar.anchors().right == doctest::Approx(1.0f));
        CHECK(bar.offsets().top == doctest::Approx(-40.0f));
        CHECK(bar.horizontalSizeFlags().align == SizeAlign::Center);
        CHECK(bar.verticalSizeFlags().expand);
        CHECK(info.fields.back().name == "fraction");
    }

    TEST_CASE("fails on a name that is taken")
    {
        TypeRegistry types;
        REQUIRE(registerControl<HealthBar>(types, "HealthBar").has_value());
        auto again = registerControl<Row>(types, "HealthBar");
        REQUIRE_FALSE(again.has_value());
        CHECK(again.error().code == reflect::ErrorCode::DuplicateName);
    }
}

TEST_SUITE("ui::createControl")
{
    TEST_CASE("fails on an unknown name, a type of another category and one it cannot create")
    {
        TypeRegistry types;
        REQUIRE(types.component<Plain>("Plain").has_value());
        REQUIRE(registerControl<NotDefaultConstructible>(types, "Odd").has_value());

        auto unknown = createControl(types, "Missing");
        REQUIRE_FALSE(unknown.has_value());
        CHECK(unknown.error().code == ErrorCode::UnknownControl);
        auto component = createControl(types, "Plain");
        REQUIRE_FALSE(component.has_value());
        CHECK(component.error().code == ErrorCode::WrongCategory);
        auto odd = createControl(types, "Odd");
        REQUIRE_FALSE(odd.has_value());
        CHECK(odd.error().code == ErrorCode::NotConstructible);
    }
}

TEST_SUITE("ui::registerControls")
{
    TEST_CASE("registers the built-in controls and their fields")
    {
        TypeRegistry types;
        REQUIRE(registerControls(types).has_value());
        for (const auto* name : { "Control", "Row", "Column", "Grid", "Margin", "Center", "Label", "Box", "TextureRect", "ProgressBar", "Button", "CheckBox", "Slider", "ScrollContainer", "ItemList", "LineEdit", "Popup" })
        {
            CAPTURE(name);
            const reflect::TypeInfo* info = types.find(name);
            REQUIRE(info != nullptr);
            CHECK(info->category == reflect::TypeCategory::Control);
            CHECK(info->findField("visible") != nullptr);
            CHECK(info->findField("disabled") != nullptr);
            CHECK(info->findField("mouseFilter") != nullptr);
            CHECK(info->findField("focusMode") != nullptr);
            CHECK(createControl(types, name).has_value());
        }

        auto grid = createControl(types, "Grid");
        REQUIRE(grid.has_value());
        const reflect::TypeInfo* gridInfo = types.find("Grid");
        REQUIRE(gridInfo->setText(grid->get(), "columns", "3").has_value());
        REQUIRE(gridInfo->setText(grid->get(), "verticalSeparation", "6").has_value());
        auto* typed = dynamic_cast<Grid*>(grid->get());
        REQUIRE(typed != nullptr);
        CHECK(typed->columns() == 3);
        CHECK(typed->verticalSeparation() == doctest::Approx(6.0f));

        auto margin = createControl(types, "Margin");
        REQUIRE(margin.has_value());
        REQUIRE(types.find("Margin")->setText(margin->get(), "marginBottom", "12").has_value());
        CHECK(dynamic_cast<Margin*>(margin->get())->margins().bottom == doctest::Approx(12.0f));

        auto label = createControl(types, "Label");
        REQUIRE(label.has_value());
        const reflect::TypeInfo* labelInfo = types.find("Label");
        REQUIRE(labelInfo->setText(label->get(), "text", "Game over").has_value());
        REQUIRE(labelInfo->setText(label->get(), "horizontalTextAlign", "Center").has_value());
        REQUIRE(labelInfo->setText(label->get(), "ellipsis", "true").has_value());
        const auto* text = dynamic_cast<Label*>(label->get());
        REQUIRE(text != nullptr);
        CHECK(text->text() == "Game over");
        CHECK(text->horizontalTextAlign() == HorizontalAlign::Center);
        CHECK(text->ellipsis());

        auto box = createControl(types, "CheckBox");
        REQUIRE(box.has_value());
        const reflect::TypeInfo* boxInfo = types.find("CheckBox");
        CHECK(dynamic_cast<CheckBox*>(box->get())->mouseFilter() == MouseFilter::Stop);
        REQUIRE(boxInfo->setText(box->get(), "checked", "true").has_value());
        REQUIRE(boxInfo->setText(box->get(), "mouseFilter", "Ignore").has_value());
        CHECK(dynamic_cast<CheckBox*>(box->get())->checked());
        CHECK(box->get()->mouseFilter() == MouseFilter::Ignore);
        CHECK(box->get()->focusMode() == FocusMode::All);
        REQUIRE(boxInfo->setText(box->get(), "focusMode", "Click").has_value());
        CHECK(box->get()->focusMode() == FocusMode::Click);

        auto plain = createControl(types, "Control");
        REQUIRE(plain.has_value());
        CHECK(plain->get()->focusMode() == FocusMode::None);

        auto slider = createControl(types, "Slider");
        REQUIRE(slider.has_value());
        REQUIRE(types.find("Slider")->setText(slider->get(), "step", "0.5").has_value());
        CHECK(dynamic_cast<Slider*>(slider->get())->step() == doctest::Approx(0.5f));
    }

    TEST_CASE("controls created by name build a tree that lays out")
    {
        TypeRegistry types;
        REQUIRE(registerControls(types).has_value());
        ControlTree tree{ ScaleSettings{ .mode = ScaleMode::Dpi } };
        auto row = createControl(types, "Row");
        REQUIRE(row.has_value());
        Control& added = tree.root().addChild(std::move(*row));
        added.setAnchors(AnchorPreset::FullRect);
        tree.layout({ 100.0f, 50.0f });
        CHECK(added.rect().size == math::Float2{ 100.0f, 50.0f });
    }
}
