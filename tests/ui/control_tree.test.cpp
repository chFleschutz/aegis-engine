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

    TEST_CASE("the samples' HUD lays out at 2560x1440 at twice its rectangles at 1280x720")
    {
        // A copy of the samples' ui/hud.ui (the gameplay scene's HUD), its controls and their layout fields
        ControlTree tree{ ScaleSettings{} };
        tree.root().setName("Root");
        tree.root().setAnchors(AnchorPreset::FullRect);
        auto& hud = tree.root().emplaceChild<Control>();
        hud.setName("Hud");
        hud.setAnchors(AnchorPreset::FullRect);
        hud.setOffsets({ .left = 48.0f, .top = 40.0f, .right = -48.0f, .bottom = -40.0f });
        auto& score = hud.emplaceChild<Label>();
        score.setName("Score");
        score.setOffsets({ .left = 0.0f, .top = 0.0f, .right = 640.0f, .bottom = 80.0f });
        score.setText("Score: 0");
        score.setFontSize(64.0f);
        auto& icon = hud.emplaceChild<TextureRect>();
        icon.setName("Icon");
        icon.setAnchors({ .left = 1.0f, .top = 0.0f, .right = 1.0f, .bottom = 0.0f });
        icon.setOffsets({ .left = -96.0f, .top = 0.0f, .right = 0.0f, .bottom = 96.0f });
        icon.setStretch(TextureStretch::KeepAspect);
        auto& progress = hud.emplaceChild<ProgressBar>();
        progress.setName("Progress");
        progress.setAnchors({ .left = 0.0f, .top = 1.0f, .right = 0.0f, .bottom = 1.0f });
        progress.setOffsets({ .left = 0.0f, .top = -32.0f, .right = 560.0f, .bottom = 0.0f });
        auto& hint = hud.emplaceChild<Label>();
        hint.setName("Hint");
        hint.setAnchors(AnchorPreset::BottomRight);
        hint.setOffsets({ .left = -860.0f, .top = -56.0f, .right = 0.0f, .bottom = 0.0f });
        hint.setText("WASD to walk, E for a crate, Esc to pause");
        hint.setHorizontalTextAlign(HorizontalAlign::End);
        hint.setVerticalTextAlign(VerticalAlign::Bottom);

        // Every control's rectangle, in tree order
        const auto rects = [&tree] {
            std::vector<std::pair<std::string, Rect>> found;
            const auto visit = [&found](this const auto& self, const Control& control) -> void {
                found.emplace_back(control.name(), control.rect());
                for (const auto& child : control.children())
                    self(*child);
            };
            visit(tree.root());
            return found;
        };
        tree.layout({ 1280.0f, 720.0f });
        const auto small = rects();
        tree.layout({ 2560.0f, 1440.0f });
        const auto large = rects();

        REQUIRE(small.size() == 6);
        REQUIRE(large.size() == small.size());
        for (std::size_t i = 0; i < small.size(); ++i)
        {
            CAPTURE(small[i].first);
            const auto& [position, size] = small[i].second;
            CHECK(size.x > 0.0f);
            CHECK(size.y > 0.0f);
            CHECK(large[i].second.position.x == doctest::Approx(2.0f * position.x));
            CHECK(large[i].second.position.y == doctest::Approx(2.0f * position.y));
            CHECK(large[i].second.size.x == doctest::Approx(2.0f * size.x));
            CHECK(large[i].second.size.y == doctest::Approx(2.0f * size.y));
        }
    }
}

TEST_SUITE("ui::Control::insertChild")
{
    // A parent with the children "a", "b" and "c", in that order.
    struct Siblings
    {
        Control parent;

        Siblings()
        {
            for (const char* name : { "a", "b", "c" })
                parent.emplaceChild<Control>().setName(name);
        }

        [[nodiscard]] auto order() const -> std::string
        {
            std::string names;
            for (const auto& child : parent.children())
                names += child->name();
            return names;
        }
    };

    auto named(std::string name) -> std::unique_ptr<Label>
    {
        auto label = std::make_unique<Label>();
        label->setName(std::move(name));
        return label;
    }

    TEST_CASE("inserts at the front, in the middle and past the end")
    {
        Siblings front;
        Label& first = front.parent.insertChild(0, named("x"));
        CHECK(front.order() == "xabc");
        CHECK(first.parent() == &front.parent);
        CHECK(front.parent.children()[0].get() == &first);

        Siblings middle;
        Label& between = middle.parent.insertChild(2, named("x"));
        CHECK(middle.order() == "abxc");
        CHECK(between.parent() == &middle.parent);

        Siblings past;
        Label& last = past.parent.insertChild(99, named("x"));
        CHECK(past.order() == "abcx");
        CHECK(last.parent() == &past.parent);
        CHECK(past.parent.children()[3].get() == &last);
    }

    TEST_CASE("inserts a subtree with its children")
    {
        Siblings siblings;
        auto subtree = named("x");
        Control& grandchild = subtree->emplaceChild<Control>();
        Label& inserted = siblings.parent.insertChild(1, std::move(subtree));
        CHECK(siblings.order() == "axbc");
        CHECK(grandchild.parent() == &inserted);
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

TEST_SUITE("ui::ControlTree lookup")
{
    // Root > Hud (a Row) > Score, Lives; Root > Menu; Root > (no name) > Score
    struct Hud
    {
        ControlTree tree;
        Control* hud{ nullptr };
        Control* score{ nullptr };
        Control* lives{ nullptr };
        Control* menu{ nullptr };
    };

    auto makeHud() -> Hud
    {
        Hud result;
        result.tree.root().setName("Root");
        auto& hud = result.tree.root().emplaceChild<Row>();
        hud.setName("Hud");
        auto& score = hud.emplaceChild<Control>();
        score.setName("Score");
        score.setId(ControlId{ 3 });
        auto& lives = hud.emplaceChild<Control>();
        lives.setName("Lives");
        lives.setId(ControlId{ 4 });
        auto& menu = result.tree.root().emplaceChild<Control>();
        menu.setName("Menu");
        // Made in code without a name: an empty name in a path must not reach it
        result.tree.root().emplaceChild<Control>().emplaceChild<Control>().setName("Score");
        result.hud = &hud;
        result.score = &score;
        result.lives = &lives;
        result.menu = &menu;
        return result;
    }

    TEST_CASE("finds a control by its path below the root")
    {
        const Hud hud = makeHud();
        CHECK(hud.tree.find("Hud") == hud.hud);
        CHECK(hud.tree.find("Hud/Score") == hud.score);
        CHECK(hud.tree.find("Hud/Lives") == hud.lives);
        CHECK(hud.tree.find("Menu") == hud.menu);
        CHECK(hud.tree.find("") == &hud.tree.root());
    }

    TEST_CASE("finds nothing for a missing name, the root's name or an empty name in the path")
    {
        const Hud hud = makeHud();
        CHECK(hud.tree.find("Hud/Ammo") == nullptr);
        CHECK(hud.tree.find("Score") == nullptr);
        CHECK(hud.tree.find("Root/Hud") == nullptr);
        CHECK(hud.tree.find("Hud//Score") == nullptr);
        CHECK(hud.tree.find("/Hud") == nullptr);
        CHECK(hud.tree.find("/Score") == nullptr);
        CHECK(hud.tree.find("Hud/") == nullptr);
    }

    TEST_CASE("finds a control by its control ID")
    {
        Hud hud = makeHud();
        hud.tree.root().setId(ControlId{ 1 });
        CHECK(hud.tree.find(ControlId{ 1 }) == &hud.tree.root());
        CHECK(hud.tree.find(ControlId{ 3 }) == hud.score);
        CHECK(hud.tree.find(ControlId{ 4 }) == hud.lives);
        CHECK(hud.tree.find(ControlId{ 99 }) == nullptr);
        CHECK(hud.tree.find(ControlId{}) == nullptr); // The Hud and the Menu have none
    }

    TEST_CASE("finds a control of a type and nothing of another")
    {
        const Hud hud = makeHud();
        CHECK(hud.tree.find<Row>("Hud") == hud.hud);
        CHECK(hud.tree.find<Control>("Hud") == hud.hud);
        CHECK(hud.tree.find<Column>("Hud") == nullptr);
        CHECK(hud.tree.find<Row>("Hud/Score") == nullptr);
        CHECK(hud.tree.find<Row>("Ammo") == nullptr);
    }

    TEST_CASE("finds a CheckBox as a BaseButton but not as a Button")
    {
        ControlTree tree = unscaledTree();
        auto& play = tree.root().emplaceChild<Button>("Play");
        play.setName("Play");
        auto& music = tree.root().emplaceChild<CheckBox>("Music");
        music.setName("Music");
        CHECK(tree.find<Button>("Play") == &play);
        CHECK(tree.find<BaseButton>("Play") == &play);
        CHECK(tree.find<CheckBox>("Music") == &music);
        CHECK(tree.find<BaseButton>("Music") == &music);
        CHECK(tree.find<Button>("Music") == nullptr);
    }

    TEST_CASE("takes a root of another type")
    {
        auto margin = std::make_unique<Margin>();
        margin->setMargins({ 10.0f, 10.0f, 10.0f, 10.0f });
        ControlTree tree{ std::move(margin), ScaleSettings{ .mode = ScaleMode::Dpi } };
        auto& child = tree.root().emplaceChild<Control>();
        tree.layout({ 200.0f, 100.0f });
        CHECK(tree.find<Margin>("") == &tree.root());
        checkRect(child, 10.0f, 10.0f, 180.0f, 80.0f);
    }
}
