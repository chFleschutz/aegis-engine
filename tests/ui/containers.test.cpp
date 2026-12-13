#include <doctest/doctest.h>

import std;
import aegis.math;
import aegis.ui;

namespace
{
using namespace aegis;
using namespace aegis::ui;

void checkRect(const Control& control, float x, float y, float width, float height)
{
    const Rect& rect = control.rect();
    CHECK(rect.position.x == doctest::Approx(x));
    CHECK(rect.position.y == doctest::Approx(y));
    CHECK(rect.size.x == doctest::Approx(width));
    CHECK(rect.size.y == doctest::Approx(height));
}

// A tree in pixels whose root holds `T` over the whole target.
template<class T>
struct Fixture
{
    ControlTree tree{ ScaleSettings{ .mode = ScaleMode::Dpi } };
    T& container = tree.root().emplaceChild<T>();

    Fixture() { container.setAnchors(AnchorPreset::FullRect); }

    auto child(math::Float2 minimum) -> Control&
    {
        auto& added = container.template emplaceChild<Control>();
        added.setCustomMinimumSize(minimum);
        return added;
    }

    void layout(float width, float height) { tree.layout({ width, height }); }
};
}

TEST_SUITE("ui::Row")
{
    TEST_CASE("places children at their minimum widths with the separation between them")
    {
        Fixture<Row> row;
        row.container.setSeparation(10.0f);
        auto& a = row.child({ 50.0f, 20.0f });
        auto& b = row.child({ 30.0f, 40.0f });
        row.layout(400.0f, 100.0f);
        checkRect(a, 0.0f, 0.0f, 50.0f, 100.0f);
        checkRect(b, 60.0f, 0.0f, 30.0f, 100.0f);
        CHECK(row.container.minimumSize() == math::Float2{ 90.0f, 40.0f });
    }

    TEST_CASE("shares the width left among the children that expand, by stretch ratio")
    {
        Fixture<Row> row;
        row.container.setSeparation(10.0f);
        auto& a = row.child({ 50.0f, 0.0f });
        auto& b = row.child({ 30.0f, 0.0f });
        auto& c = row.child({ 20.0f, 0.0f });
        b.setHorizontalSizeFlags({ .expand = true });
        c.setHorizontalSizeFlags({ .expand = true });
        c.setStretchRatio(3.0f);
        // 400 - (50 + 30 + 20) - 2 * 10 = 280 left: b gets 70, c 210
        row.layout(400.0f, 100.0f);
        checkRect(a, 0.0f, 0.0f, 50.0f, 100.0f);
        checkRect(b, 60.0f, 0.0f, 100.0f, 100.0f);
        checkRect(c, 170.0f, 0.0f, 230.0f, 100.0f);
    }

    TEST_CASE("places children across by their vertical size flags")
    {
        Fixture<Row> row;
        auto& top = row.child({ 10.0f, 20.0f });
        auto& middle = row.child({ 10.0f, 20.0f });
        auto& bottom = row.child({ 10.0f, 20.0f });
        top.setVerticalSizeFlags({ .align = SizeAlign::Start });
        middle.setVerticalSizeFlags({ .align = SizeAlign::Center });
        bottom.setVerticalSizeFlags({ .align = SizeAlign::End });
        row.layout(400.0f, 100.0f);
        checkRect(top, 0.0f, 0.0f, 10.0f, 20.0f);
        checkRect(middle, 10.0f, 40.0f, 10.0f, 20.0f);
        checkRect(bottom, 20.0f, 80.0f, 10.0f, 20.0f);
    }

    TEST_CASE("an expanding child that shrinks keeps its minimum width in its share")
    {
        Fixture<Row> row;
        auto& a = row.child({ 20.0f, 0.0f });
        a.setHorizontalSizeFlags({ .align = SizeAlign::Center, .expand = true });
        row.layout(100.0f, 50.0f);
        checkRect(a, 40.0f, 0.0f, 20.0f, 50.0f);
    }

    TEST_CASE("an invisible child takes no space")
    {
        Fixture<Row> row;
        row.container.setSeparation(10.0f);
        auto& a = row.child({ 50.0f, 0.0f });
        auto& hidden = row.child({ 30.0f, 0.0f });
        auto& c = row.child({ 20.0f, 0.0f });
        hidden.setVisible(false);
        row.layout(400.0f, 100.0f);
        checkRect(a, 0.0f, 0.0f, 50.0f, 100.0f);
        checkRect(c, 60.0f, 0.0f, 20.0f, 100.0f);
        CHECK(row.container.minimumSize() == math::Float2{ 80.0f, 0.0f });
    }

    TEST_CASE("ignores its children's anchors and offsets")
    {
        Fixture<Row> row;
        auto& a = row.child({ 50.0f, 0.0f });
        a.setAnchors(AnchorPreset::BottomRight);
        a.setOffsets({ .left = 5.0f, .top = 5.0f, .right = 5.0f, .bottom = 5.0f });
        row.layout(400.0f, 100.0f);
        checkRect(a, 0.0f, 0.0f, 50.0f, 100.0f);
    }
}

TEST_SUITE("ui::Column")
{
    TEST_CASE("stacks children with the separation and shares the height left by stretch ratio")
    {
        Fixture<Column> column;
        column.container.setSeparation(5.0f);
        auto& header = column.child({ 0.0f, 40.0f });
        auto& body = column.child({ 0.0f, 10.0f });
        auto& footer = column.child({ 120.0f, 20.0f });
        body.setVerticalSizeFlags({ .expand = true });
        body.setStretchRatio(2.0f);
        footer.setHorizontalSizeFlags({ .align = SizeAlign::End });
        // 300 - 70 - 2 * 5 = 220 left, all of it to the body
        column.layout(200.0f, 300.0f);
        checkRect(header, 0.0f, 0.0f, 200.0f, 40.0f);
        checkRect(body, 0.0f, 45.0f, 200.0f, 230.0f);
        checkRect(footer, 80.0f, 280.0f, 120.0f, 20.0f);
        CHECK(column.container.minimumSize() == math::Float2{ 120.0f, 80.0f });
    }
}

TEST_SUITE("ui::Grid")
{
    TEST_CASE("sizes columns and rows by their largest child and places cells with the separations")
    {
        Fixture<Grid> grid;
        grid.container.setColumns(2);
        grid.container.setHorizontalSeparation(10.0f);
        grid.container.setVerticalSeparation(4.0f);
        auto& a = grid.child({ 30.0f, 20.0f });
        auto& b = grid.child({ 50.0f, 10.0f });
        auto& c = grid.child({ 40.0f, 15.0f });
        grid.layout(400.0f, 300.0f);
        // Columns 40 and 50 wide, rows 20 and 15 tall
        checkRect(a, 0.0f, 0.0f, 40.0f, 20.0f);
        checkRect(b, 50.0f, 0.0f, 50.0f, 20.0f);
        checkRect(c, 0.0f, 24.0f, 40.0f, 15.0f);
        CHECK(grid.container.minimumSize() == math::Float2{ 100.0f, 39.0f });
    }

    TEST_CASE("shares the space left among the columns and rows that expand")
    {
        Fixture<Grid> grid;
        grid.container.setColumns(2);
        auto& a = grid.child({ 30.0f, 20.0f });
        auto& b = grid.child({ 50.0f, 10.0f });
        auto& c = grid.child({ 40.0f, 15.0f });
        b.setHorizontalSizeFlags({ .expand = true });
        c.setVerticalSizeFlags({ .expand = true });
        grid.layout(200.0f, 100.0f);
        // The second column takes the 110 left over its 50; the second row the 65 left over its 15
        checkRect(a, 0.0f, 0.0f, 40.0f, 20.0f);
        checkRect(b, 40.0f, 0.0f, 160.0f, 20.0f);
        checkRect(c, 0.0f, 20.0f, 40.0f, 80.0f);
    }
}

TEST_SUITE("ui::Margin")
{
    TEST_CASE("insets its children by the margins")
    {
        Fixture<Margin> margin;
        margin.container.setMargins({ .left = 10.0f, .top = 20.0f, .right = 30.0f, .bottom = 40.0f });
        auto& filled = margin.child({ 10.0f, 10.0f });
        auto& centered = margin.child({ 10.0f, 10.0f });
        centered.setHorizontalSizeFlags({ .align = SizeAlign::Center });
        centered.setVerticalSizeFlags({ .align = SizeAlign::End });
        margin.layout(200.0f, 100.0f);
        checkRect(filled, 10.0f, 20.0f, 160.0f, 40.0f);
        checkRect(centered, 85.0f, 50.0f, 10.0f, 10.0f);
        CHECK(margin.container.minimumSize() == math::Float2{ 50.0f, 70.0f });
    }
}

TEST_SUITE("ui::Center")
{
    TEST_CASE("centers each child at its minimum size")
    {
        Fixture<Center> center;
        auto& a = center.child({ 40.0f, 20.0f });
        a.setHorizontalSizeFlags({ .align = SizeAlign::Fill, .expand = true });
        center.layout(200.0f, 100.0f);
        checkRect(a, 80.0f, 40.0f, 40.0f, 20.0f);
    }
}

TEST_SUITE("ui::Control::placesChildren")
{
    TEST_CASE("is true for the containers and false for the other built-in controls")
    {
        CHECK(Row{}.placesChildren());
        CHECK(Column{}.placesChildren());
        CHECK(Grid{}.placesChildren());
        CHECK(Margin{}.placesChildren());
        CHECK(Center{}.placesChildren());

        CHECK_FALSE(Control{}.placesChildren());
        CHECK_FALSE(Label{}.placesChildren());
        CHECK_FALSE(Button{}.placesChildren());
        CHECK_FALSE(CheckBox{}.placesChildren());
        CHECK_FALSE(Slider{}.placesChildren());
        CHECK_FALSE(Box{}.placesChildren());
        CHECK_FALSE(TextureRect{}.placesChildren());
        CHECK_FALSE(ProgressBar{}.placesChildren());
    }
}
