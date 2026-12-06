#include <doctest/doctest.h>

import std;
import aegis.math;
import aegis.ui;

namespace
{
using namespace aegis;
using namespace aegis::ui;

// A tree whose UI units are pixels: the DPI scale mode at a content scale of 1.
auto unscaledTree() -> ControlTree
{
    return ControlTree{ ScaleSettings{ .mode = ScaleMode::Dpi } };
}

void checkRect(const Control& control, float x, float y, float width, float height)
{
    const Rect& rect = control.rect();
    CHECK(rect.position.x == doctest::Approx(x));
    CHECK(rect.position.y == doctest::Approx(y));
    CHECK(rect.size.x == doctest::Approx(width));
    CHECK(rect.size.y == doctest::Approx(height));
}

// A control whose content needs a fixed size, as a label's text will.
class Fixed : public Control
{
public:
    explicit Fixed(math::Float2 size) :
        m_size(size)
    {
    }

protected:
    [[nodiscard]] auto contentMinimumSize() const -> math::Float2 override { return m_size; }

private:
    math::Float2 m_size;
};
}

TEST_SUITE("ui::ControlTree")
{
    TEST_CASE("the root takes the whole target")
    {
        ControlTree tree = unscaledTree();
        tree.layout({ 800.0f, 600.0f });
        checkRect(tree.root(), 0.0f, 0.0f, 800.0f, 600.0f);
    }

    TEST_CASE("a full rect preset fills the parent")
    {
        ControlTree tree = unscaledTree();
        auto& panel = tree.root().emplaceChild<Control>();
        panel.setAnchors(AnchorPreset::FullRect);
        tree.layout({ 800.0f, 600.0f });
        checkRect(panel, 0.0f, 0.0f, 800.0f, 600.0f);
    }

    TEST_CASE("a top right preset with offsets stays in the corner as the window grows")
    {
        ControlTree tree = unscaledTree();
        auto& minimap = tree.root().emplaceChild<Control>();
        minimap.setAnchors(AnchorPreset::TopRight);
        minimap.setOffsets({ .left = -210.0f, .top = 10.0f, .right = -10.0f, .bottom = 160.0f });

        tree.layout({ 800.0f, 600.0f });
        checkRect(minimap, 590.0f, 10.0f, 200.0f, 150.0f);
        tree.layout({ 1000.0f, 600.0f });
        checkRect(minimap, 790.0f, 10.0f, 200.0f, 150.0f);
    }

    TEST_CASE("a bottom wide preset stretches a bar across the bottom")
    {
        ControlTree tree = unscaledTree();
        auto& bar = tree.root().emplaceChild<Control>();
        bar.setAnchors(AnchorPreset::BottomWide);
        bar.setOffsets({ .left = 0.0f, .top = -40.0f, .right = 0.0f, .bottom = 0.0f });
        tree.layout({ 800.0f, 600.0f });
        checkRect(bar, 0.0f, 560.0f, 800.0f, 40.0f);
    }

    TEST_CASE("anchors place a child within its parent's rectangle")
    {
        ControlTree tree = unscaledTree();
        auto& panel = tree.root().emplaceChild<Control>();
        panel.setAnchors({ .left = 0.5f, .top = 0.5f, .right = 1.0f, .bottom = 1.0f });
        auto& inner = panel.emplaceChild<Control>();
        inner.setAnchors({ .left = 0.25f, .top = 0.0f, .right = 0.75f, .bottom = 0.5f });
        tree.layout({ 800.0f, 600.0f });
        checkRect(panel, 400.0f, 300.0f, 400.0f, 300.0f);
        checkRect(inner, 500.0f, 300.0f, 200.0f, 150.0f);
    }

    TEST_CASE("an anchored control grows to its minimum size towards the right and the bottom")
    {
        ControlTree tree = unscaledTree();
        auto& icon = tree.root().emplaceChild<Control>();
        icon.setOffsets({ .left = 20.0f, .top = 30.0f, .right = 20.0f, .bottom = 30.0f });
        icon.setCustomMinimumSize({ 64.0f, 32.0f });
        tree.layout({ 800.0f, 600.0f });
        checkRect(icon, 20.0f, 30.0f, 64.0f, 32.0f);
    }

    TEST_CASE("nested minimum sizes bubble up through containers")
    {
        ControlTree tree = unscaledTree();
        auto& margin = tree.root().emplaceChild<Margin>();
        margin.setMargins({ .left = 5.0f, .top = 10.0f, .right = 5.0f, .bottom = 10.0f });
        auto& column = margin.emplaceChild<Column>();
        column.setSeparation(4.0f);
        auto& row = column.emplaceChild<Row>();
        row.setSeparation(2.0f);
        row.emplaceChild<Fixed>(math::Float2{ 30.0f, 20.0f });
        row.emplaceChild<Fixed>(math::Float2{ 40.0f, 10.0f });
        column.emplaceChild<Fixed>(math::Float2{ 100.0f, 15.0f });
        tree.layout({ 800.0f, 600.0f });

        CHECK(row.minimumSize() == math::Float2{ 72.0f, 20.0f });
        CHECK(column.minimumSize() == math::Float2{ 100.0f, 39.0f });
        CHECK(margin.minimumSize() == math::Float2{ 110.0f, 59.0f });
        checkRect(margin, 0.0f, 0.0f, 110.0f, 59.0f);
    }

    TEST_CASE("a custom minimum size wins over a smaller content")
    {
        ControlTree tree = unscaledTree();
        auto& center = tree.root().emplaceChild<Center>();
        center.emplaceChild<Fixed>(math::Float2{ 30.0f, 20.0f });
        center.setCustomMinimumSize({ 50.0f, 10.0f });
        tree.layout({ 800.0f, 600.0f });
        CHECK(center.minimumSize() == math::Float2{ 50.0f, 20.0f });
    }

    TEST_CASE("an invisible control is skipped and keeps its last rectangle")
    {
        ControlTree tree = unscaledTree();
        auto& panel = tree.root().emplaceChild<Control>();
        panel.setAnchors(AnchorPreset::FullRect);
        tree.layout({ 800.0f, 600.0f });
        panel.setVisible(false);
        tree.layout({ 400.0f, 300.0f });
        checkRect(panel, 0.0f, 0.0f, 800.0f, 600.0f);
    }

    TEST_CASE("a target with a zero side keeps the last rectangles")
    {
        ControlTree tree = unscaledTree();
        auto& panel = tree.root().emplaceChild<Control>();
        panel.setAnchors(AnchorPreset::FullRect);
        tree.layout({ 800.0f, 600.0f });
        tree.layout({ 800.0f, 0.0f });
        checkRect(tree.root(), 0.0f, 0.0f, 800.0f, 600.0f);
        checkRect(panel, 0.0f, 0.0f, 800.0f, 600.0f);
    }

    TEST_CASE("offsets and minimum sizes scale with the tree's scale factor")
    {
        ControlTree tree{ ScaleSettings{ .mode = ScaleMode::Dpi } };
        auto& icon = tree.root().emplaceChild<Control>();
        icon.setOffsets({ .left = 10.0f, .top = 10.0f, .right = 10.0f, .bottom = 10.0f });
        icon.setCustomMinimumSize({ 20.0f, 20.0f });
        tree.layout({ 800.0f, 600.0f }, 1.5f);
        CHECK(tree.scale() == doctest::Approx(1.5f));
        checkRect(icon, 15.0f, 15.0f, 30.0f, 30.0f);
    }
}

TEST_SUITE("ui::scaleFactor")
{
    TEST_CASE("a 1920x1080 reference at 1280x720 gives two thirds")
    {
        const ScaleSettings settings{ .mode = ScaleMode::ReferenceResolution, .referenceSize = { 1920.0f, 1080.0f }, .match = 0.5f };
        CHECK(scaleFactor(settings, { 1280.0f, 720.0f }, 1.0f) == doctest::Approx(2.0f / 3.0f));
    }

    TEST_CASE("the match value picks the width, the height or a logarithmic blend")
    {
        ScaleSettings settings{ .mode = ScaleMode::ReferenceResolution, .referenceSize = { 1000.0f, 1000.0f } };
        // Twice as wide and half as tall as the reference
        const math::Float2 target{ 2000.0f, 500.0f };
        settings.match = 0.0f;
        CHECK(scaleFactor(settings, target, 1.0f) == doctest::Approx(2.0f));
        settings.match = 1.0f;
        CHECK(scaleFactor(settings, target, 1.0f) == doctest::Approx(0.5f));
        settings.match = 0.5f;
        CHECK(scaleFactor(settings, target, 1.0f) == doctest::Approx(1.0f));
    }

    TEST_CASE("the DPI mode uses the display's content scale")
    {
        const ScaleSettings settings{ .mode = ScaleMode::Dpi };
        CHECK(scaleFactor(settings, { 1280.0f, 720.0f }, 1.5f) == doctest::Approx(1.5f));
        CHECK(scaleFactor(settings, { 1280.0f, 720.0f }, 0.0f) == doctest::Approx(1.0f));
    }

    TEST_CASE("a reference with a zero side gives a factor of 1")
    {
        const ScaleSettings settings{ .mode = ScaleMode::ReferenceResolution, .referenceSize = { 0.0f, 1080.0f } };
        CHECK(scaleFactor(settings, { 1280.0f, 720.0f }, 1.0f) == doctest::Approx(1.0f));
    }

    TEST_CASE("a reference resolution tree lays out at its factor")
    {
        ControlTree tree{ ScaleSettings{ .mode = ScaleMode::ReferenceResolution, .referenceSize = { 1920.0f, 1080.0f } } };
        auto& bar = tree.root().emplaceChild<Control>();
        bar.setAnchors(AnchorPreset::BottomWide);
        bar.setOffsets({ .left = 0.0f, .top = -90.0f, .right = 0.0f, .bottom = 0.0f });
        tree.layout({ 1280.0f, 720.0f });
        CHECK(tree.scale() == doctest::Approx(2.0f / 3.0f));
        checkRect(bar, 0.0f, 660.0f, 1280.0f, 60.0f);
    }
}

TEST_SUITE("ui::ControlTree::moveControl")
{
    TEST_CASE("moves a control with its subtree to another parent at an index")
    {
        ControlTree tree;
        auto& left = tree.root().emplaceChild<Control>();
        auto& right = tree.root().emplaceChild<Control>();
        auto& first = right.emplaceChild<Control>();
        auto& moved = left.emplaceChild<Control>();
        auto& grandchild = moved.emplaceChild<Control>();

        REQUIRE(tree.moveControl(moved, right, 0).has_value());
        CHECK(left.children().empty());
        REQUIRE(right.children().size() == 2);
        CHECK(right.children()[0].get() == &moved);
        CHECK(right.children()[1].get() == &first);
        CHECK(moved.parent() == &right);
        CHECK(grandchild.parent() == &moved);
    }

    TEST_CASE("appends without an index")
    {
        ControlTree tree;
        auto& a = tree.root().emplaceChild<Control>();
        auto& b = tree.root().emplaceChild<Control>();
        REQUIRE(tree.moveControl(a, tree.root()).has_value());
        CHECK(tree.root().children()[0].get() == &b);
        CHECK(tree.root().children()[1].get() == &a);
    }

    TEST_CASE("refuses the root, a move into the control's own subtree and a control of another tree")
    {
        ControlTree tree;
        auto& parent = tree.root().emplaceChild<Control>();
        auto& child = parent.emplaceChild<Control>();
        ControlTree other;

        auto root = tree.moveControl(tree.root(), parent);
        REQUIRE_FALSE(root.has_value());
        CHECK(root.error().code == ErrorCode::InvalidMove);
        auto intoChild = tree.moveControl(parent, child);
        REQUIRE_FALSE(intoChild.has_value());
        CHECK(intoChild.error().code == ErrorCode::InvalidMove);
        auto intoItself = tree.moveControl(parent, parent);
        REQUIRE_FALSE(intoItself.has_value());
        CHECK(intoItself.error().code == ErrorCode::InvalidMove);
        auto foreign = tree.moveControl(parent, other.root());
        REQUIRE_FALSE(foreign.has_value());
        CHECK(foreign.error().code == ErrorCode::NotInTree);
        CHECK(child.parent() == &parent);
        CHECK(parent.parent() == &tree.root());
    }
}
