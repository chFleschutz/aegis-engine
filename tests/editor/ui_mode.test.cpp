#include <doctest/doctest.h>

import std;
import aegis.editor.core;
import aegis.math;
import aegis.reflect;
import aegis.serialize;
import aegis.ui;
import aegis.world;

namespace
{
using aegis::editor::anchorControls;
using aegis::editor::anchorPresetName;
using aegis::editor::anchorTitle;
using aegis::editor::applyEdits;
using aegis::editor::canDragControl;
using aegis::editor::clickControl;
using aegis::editor::controlDragTitle;
using aegis::editor::ControlEdges;
using aegis::editor::ControlOffsets;
using aegis::editor::ControlSelection;
using aegis::editor::draggedControls;
using aegis::editor::draggedOffsets;
using aegis::editor::dropControl;
using aegis::editor::dropOffsets;
using aegis::editor::EditedUiDocuments;
using aegis::editor::EditSide;
using aegis::editor::EditWorld;
using aegis::editor::ErrorCode;
using aegis::editor::handleAt;
using aegis::editor::handlePosition;
using aegis::editor::pickControl;
using aegis::editor::resizeHandles;
using aegis::editor::setControlOffsets;
using aegis::editor::shownByLayout;
using aegis::editor::ShownRect;
using aegis::editor::snapTo;
using aegis::editor::UndoStack;
using aegis::math::Float2;
using aegis::reflect::TypeRegistry;
using aegis::ui::AnchorPreset;
using aegis::ui::Button;
using aegis::ui::Control;
using aegis::ui::ControlId;
using aegis::ui::ControlTree;
using aegis::ui::Label;
using aegis::ui::Rect;
using aegis::ui::Row;
using aegis::ui::Sides;

// Adds a child of 'type' with the ID 'id' at 'offsets' (UI units, anchored at the parent's top left corner)
template<class T = Control>
auto add(Control& parent, std::uint64_t id, const Sides& offsets) -> T&
{
    auto& child = parent.emplaceChild<T>();
    child.setId(ControlId{ id });
    child.setName(std::format("Control {}", id));
    child.setOffsets(offsets);
    return child;
}

// A tree laid out at the reference resolution (1920x1080), so a UI unit is a pixel:
//   root (1)
//   ├── panel (2)  at 100,100 to 500,400, clips its children
//   │   ├── label (3)  at 110,110 to 210,160 (a Label: mouse filter Ignore)
//   │   └── wide (4)   at 200,200 to 700,300, reaching out of the panel
//   ├── hidden (5) at 0,0 to 300,300, invisible
//   └── button (6) at 450,350 to 550,450, over the panel's corner, disabled
struct Tree
{
    ControlTree tree;

    Tree()
    {
        auto& root = tree.root();
        root.setId(ControlId{ 1 });
        auto& panel = add(root, 2, { 100.0f, 100.0f, 500.0f, 400.0f });
        panel.setClipChildren(true);
        add<Label>(panel, 3, { 10.0f, 10.0f, 110.0f, 60.0f });
        add(panel, 4, { 100.0f, 100.0f, 600.0f, 200.0f });
        add(root, 5, { 0.0f, 0.0f, 300.0f, 300.0f }).setVisible(false);
        add<Button>(root, 6, { 450.0f, 350.0f, 550.0f, 450.0f }).setDisabled(true);
        tree.layout({ 1920.0f, 1080.0f });
        REQUIRE(tree.scale() == doctest::Approx(1.0f));
    }

    auto control(std::uint64_t id) -> Control& { return *tree.find(ControlId{ id }); }
};

// A control that cuts its children to its top half
class TopHalf : public Control
{
public:
    [[nodiscard]] auto childClip() const -> Rect override { return { .position = rect().position, .size = { rect().size.x, rect().size.y * 0.5f } }; }
};

constexpr std::uint64_t hud{ 0x4f1a9c0e7b2d5836 };
constexpr ControlId score{ 3 };
constexpr ControlId best{ 4 };

constexpr std::string_view hudText = R"({
  "type": "UiDocument",
  "id": "4f1a9c0e7b2d5836",
  "version": 1,
  "types": { "Control": 1, "Label": 1, "Row": 1 },
  "root": {
    "id": "0000000000000001",
    "name": "Root",
    "type": "Control",
    "children": [
      {
        "id": "0000000000000002",
        "name": "Hud",
        "type": "Control",
        "children": [
          { "id": "0000000000000003", "name": "Score", "type": "Label", "fields": { "offsetRight": 640, "offsetBottom": 80 } },
          { "id": "0000000000000004", "name": "Best", "type": "Label", "fields": { "offsetTop": 100, "offsetRight": 640, "offsetBottom": 180 } }
        ]
      },
      {
        "id": "0000000000000005",
        "name": "Items",
        "type": "Row",
        "children": [{ "id": "0000000000000006", "name": "Resume", "type": "Label" }]
      }
    ]
  }
})";

// The editor's documents and history around one open hud.ui
struct Fixture
{
    aegis::world::World world;
    TypeRegistry types;
    EditedUiDocuments documents;
    EditWorld edits{ .types = types, .registry = world.registry(), .uiDocuments = &documents };
    UndoStack history;

    Fixture()
    {
        REQUIRE(aegis::ui::registerControls(types).has_value());
        auto document = aegis::serialize::parseUiDocument(hudText, types);
        REQUIRE(document.has_value());
        REQUIRE(documents.open(hud, "ui/hud.ui", *document, types).has_value());
    }

    auto offsets(ControlId id) -> Sides { return documents.find(hud)->tree().find(id)->offsets(); }
    void undo() { REQUIRE(applyEdits(edits, history.undo(), EditSide::Old).empty()); }
    void redo() { REQUIRE(applyEdits(edits, history.redo(), EditSide::New).empty()); }
};
}

TEST_SUITE("editor::clickControl")
{
    TEST_CASE("a click selects the control alone, Ctrl toggles it and Shift adds it")
    {
        ControlSelection selection;
        clickControl(selection, 7, ControlId{ 2 }, false, false);
        clickControl(selection, 7, ControlId{ 3 }, false, true);
        CHECK(std::ranges::equal(selection.controls(), std::array{ ControlId{ 2 }, ControlId{ 3 } }));
        clickControl(selection, 7, ControlId{ 2 }, false, true); // Already selected: the active one now
        CHECK(std::ranges::equal(selection.controls(), std::array{ ControlId{ 3 }, ControlId{ 2 } }));
        clickControl(selection, 7, ControlId{ 3 }, true, false);
        CHECK(std::ranges::equal(selection.controls(), std::array{ ControlId{ 2 } }));
        clickControl(selection, 7, ControlId{ 3 }, true, false);
        clickControl(selection, 7, ControlId{ 3 }, false, false); // One of several: it alone
        CHECK(std::ranges::equal(selection.controls(), std::array{ ControlId{ 3 } }));
    }

    TEST_CASE("a click on no control clears the selection, but not with Ctrl or Shift")
    {
        ControlSelection selection;
        selection.select(7, ControlId{ 2 });
        clickControl(selection, 7, std::nullopt, true, false);
        clickControl(selection, 7, std::nullopt, false, true);
        CHECK(selection.contains(7, ControlId{ 2 }));
        clickControl(selection, 7, std::nullopt, false, false);
        CHECK(selection.empty());
    }

    TEST_CASE("a click in another document starts a selection there")
    {
        ControlSelection selection;
        selection.select(7, ControlId{ 2 });
        clickControl(selection, 8, ControlId{ 2 }, false, true);
        CHECK(selection.document() == 8);
        CHECK(selection.controls().size() == 1);
    }
}

TEST_SUITE("editor::pickControl")
{
    TEST_CASE("picks the topmost control under the point")
    {
        Tree t;
        CHECK(pickControl(t.tree, Float2{ 150.0f, 130.0f }) == ControlId{ 3 }); // The label, over the panel
        CHECK(pickControl(t.tree, Float2{ 300.0f, 250.0f }) == ControlId{ 4 }); // The wide control inside the panel
        CHECK(pickControl(t.tree, Float2{ 480.0f, 380.0f }) == ControlId{ 6 }); // The button drawn after the panel
        CHECK(pickControl(t.tree, Float2{ 120.0f, 350.0f }) == ControlId{ 2 });
        CHECK(pickControl(t.tree, Float2{ 1000.0f, 800.0f }) == ControlId{ 1 }); // The root
    }

    TEST_CASE("skips an invisible control and its subtree")
    {
        Tree t;
        CHECK(pickControl(t.tree, Float2{ 50.0f, 50.0f }) == ControlId{ 1 });
        t.control(2).setVisible(false);
        CHECK(pickControl(t.tree, Float2{ 150.0f, 130.0f }) == ControlId{ 1 });
    }

    TEST_CASE("leaves out the part of a control its ancestors clip away")
    {
        Tree t;
        CHECK(pickControl(t.tree, Float2{ 600.0f, 250.0f }) == ControlId{ 1 }); // Outside the panel that clips it
        t.control(2).setClipChildren(false);
        CHECK(pickControl(t.tree, Float2{ 600.0f, 250.0f }) == ControlId{ 4 });
    }

    TEST_CASE("leaves out the part of a child outside its parent's child clip")
    {
        ControlTree tree;
        tree.root().setId(ControlId{ 1 });
        auto& half = add<TopHalf>(tree.root(), 2, { 100.0f, 100.0f, 300.0f, 300.0f });
        half.setClipChildren(true);
        add(half, 3, { 0.0f, 0.0f, 200.0f, 200.0f });
        tree.layout({ 1920.0f, 1080.0f });

        CHECK(pickControl(tree, Float2{ 150.0f, 150.0f }) == ControlId{ 3 });
        // In the parent's rectangle and the child's, below the clip: the parent itself
        CHECK(pickControl(tree, Float2{ 150.0f, 250.0f }) == ControlId{ 2 });
        half.setClipChildren(false);
        CHECK(pickControl(tree, Float2{ 150.0f, 250.0f }) == ControlId{ 3 });
    }

    TEST_CASE("ignores mouse filters and the disabled state")
    {
        Tree t;
        CHECK(t.control(3).mouseFilter() == aegis::ui::MouseFilter::Ignore);
        CHECK(pickControl(t.tree, Float2{ 150.0f, 130.0f }) == ControlId{ 3 });
        CHECK(t.control(6).disabled());
        CHECK(pickControl(t.tree, Float2{ 540.0f, 440.0f }) == ControlId{ 6 });
    }

    TEST_CASE("picks nothing outside the root")
    {
        Tree t;
        CHECK_FALSE(pickControl(t.tree, Float2{ -1.0f, 10.0f }).has_value());
        CHECK_FALSE(pickControl(t.tree, Float2{ 1920.0f, 10.0f }).has_value()); // The right edge is outside
        t.tree.root().setVisible(false);
        CHECK_FALSE(pickControl(t.tree, Float2{ 10.0f, 10.0f }).has_value());
    }
}

TEST_SUITE("editor::UI mode controls")
{
    TEST_CASE("a control is shown by layout while it and its ancestors are visible")
    {
        Tree t;
        CHECK(shownByLayout(t.control(3)));
        t.control(2).setVisible(false);
        CHECK_FALSE(shownByLayout(t.control(3)));
        CHECK_FALSE(shownByLayout(t.control(5)));
    }

    TEST_CASE("the root and a container's children can't be dragged")
    {
        ControlTree tree;
        auto& row = tree.root().emplaceChild<Row>();
        auto& inRow = row.emplaceChild<Control>();
        CHECK_FALSE(canDragControl(tree.root()));
        CHECK(canDragControl(row));
        CHECK_FALSE(canDragControl(inRow));
    }

    TEST_CASE("a drag moves the selected roots that no container places")
    {
        Fixture f;
        const auto& tree = f.documents.find(hud)->tree();
        ControlSelection selection;
        const std::array selected{ ControlId{ 1 }, ControlId{ 2 }, score, ControlId{ 6 } };
        selection.assign(hud, selected);
        // The root stays; Score goes with the selected Hud; Resume is placed by its Row
        CHECK(draggedControls(tree, selection) == std::vector{ ControlId{ 2 } });
        const std::array scores{ score, best };
        selection.assign(hud, scores);
        CHECK(draggedControls(tree, selection) == std::vector{ score, best });
    }
}

TEST_SUITE("editor::resize handles")
{
    const Rect rect{ .position = { 100.0f, 200.0f }, .size = { 40.0f, 20.0f } };

    TEST_CASE("sit on the corners and the edges' middles")
    {
        CHECK(handlePosition(rect, ControlEdges::Left | ControlEdges::Top) == Float2{ 100.0f, 200.0f });
        CHECK(handlePosition(rect, ControlEdges::Top) == Float2{ 120.0f, 200.0f });
        CHECK(handlePosition(rect, ControlEdges::Right | ControlEdges::Bottom) == Float2{ 140.0f, 220.0f });
        CHECK(handlePosition(rect, ControlEdges::Left) == Float2{ 100.0f, 210.0f });
        CHECK(resizeHandles.size() == 8);
    }

    TEST_CASE("the handle under a point is the nearest within the radius")
    {
        CHECK(handleAt(rect, Float2{ 141.0f, 219.0f }, 4.0f) == (ControlEdges::Right | ControlEdges::Bottom));
        CHECK(handleAt(rect, Float2{ 121.0f, 197.0f }, 4.0f) == ControlEdges::Top);
        CHECK(handleAt(rect, Float2{ 120.0f, 210.0f }, 4.0f) == ControlEdges::None); // The middle
        // A small rectangle: its handles overlap, and the nearest wins
        const Rect small{ .position = { 0.0f, 0.0f }, .size = { 4.0f, 4.0f } };
        CHECK(handleAt(small, Float2{ 4.0f, 2.5f }, 4.0f) == ControlEdges::Right);
    }
}

TEST_SUITE("editor::draggedOffsets")
{
    const Sides start{ 10.0f, 20.0f, 110.0f, 70.0f };

    TEST_CASE("a move shifts all four edges by the travel in UI units")
    {
        CHECK(draggedOffsets(start, ControlEdges::All, Float2{ 12.0f, -6.0f }, 1.0f, std::nullopt) == Sides{ 22.0f, 14.0f, 122.0f, 64.0f });
        // Two pixels a unit: half the travel
        CHECK(draggedOffsets(start, ControlEdges::All, Float2{ 12.0f, -6.0f }, 2.0f, std::nullopt) == Sides{ 16.0f, 17.0f, 116.0f, 67.0f });
        // A scale at or below zero counts as 1
        CHECK(draggedOffsets(start, ControlEdges::All, Float2{ 12.0f, 0.0f }, 0.0f, std::nullopt) == Sides{ 22.0f, 20.0f, 122.0f, 70.0f });
    }

    TEST_CASE("a snapped move snaps the left and top edges and keeps the size")
    {
        // 10 + 5 = 15 snaps to 16, 20 + 13 = 33 to 32; the right and bottom edges follow
        CHECK(draggedOffsets(start, ControlEdges::All, Float2{ 5.0f, 13.0f }, 1.0f, 8.0f) == Sides{ 16.0f, 32.0f, 116.0f, 82.0f });
    }

    TEST_CASE("a handle moves its edges, each snapped")
    {
        CHECK(draggedOffsets(start, ControlEdges::Right, Float2{ 7.0f, 30.0f }, 1.0f, std::nullopt) == Sides{ 10.0f, 20.0f, 117.0f, 70.0f });
        CHECK(draggedOffsets(start, ControlEdges::Left | ControlEdges::Bottom, Float2{ 7.0f, 3.0f }, 1.0f, 8.0f) == Sides{ 16.0f, 20.0f, 110.0f, 72.0f });
        CHECK(draggedOffsets(start, ControlEdges::Top, Float2{ 0.0f, -9.0f }, 0.5f, 8.0f) == Sides{ 10.0f, 0.0f, 110.0f, 70.0f });
    }

    TEST_CASE("snaps to the nearest multiple of the step")
    {
        CHECK(snapTo(11.0f, 8.0f) == 8.0f);
        CHECK(snapTo(12.5f, 8.0f) == 16.0f);
        CHECK(snapTo(-13.0f, 8.0f) == -16.0f);
        CHECK(snapTo(13.0f, 0.0f) == 13.0f);
    }
}

TEST_SUITE("editor::setControlOffsets")
{
    TEST_CASE("names the drag")
    {
        CHECK(controlDragTitle(false, 1, "Score") == "Move 'Score'");
        CHECK(controlDragTitle(false, 3, "Score") == "Move 3 controls");
        CHECK(controlDragTitle(true, 1, "Score") == "Resize 'Score'");
    }

    TEST_CASE("a drag over several frames is one undo entry")
    {
        Fixture f;
        for (const float x : { 8.0f, 16.0f, 24.0f })
        {
            const std::array offsets{
                ControlOffsets{ .control = score, .offsets = { x, 0.0f, 640.0f + x, 80.0f } },
                ControlOffsets{ .control = best, .offsets = { x, 100.0f, 640.0f + x, 180.0f } },
            };
            REQUIRE(setControlOffsets(f.edits, f.history, hud, offsets, "Move 2 controls", true).has_value());
        }
        f.history.seal();
        CHECK(f.offsets(score) == Sides{ 24.0f, 0.0f, 664.0f, 80.0f });
        CHECK(f.offsets(best) == Sides{ 24.0f, 100.0f, 664.0f, 180.0f });
        CHECK(f.history.nextUndoTitle() == "Move 2 controls");
        CHECK(f.history.nextUndo().size() == 4); // The left and right offsets of each

        f.undo();
        CHECK(f.offsets(score) == Sides{ 0.0f, 0.0f, 640.0f, 80.0f });
        CHECK(f.offsets(best) == Sides{ 0.0f, 100.0f, 640.0f, 180.0f });
        CHECK_FALSE(f.history.canUndo());
        f.redo();
        CHECK(f.offsets(score) == Sides{ 24.0f, 0.0f, 664.0f, 80.0f });
    }

    TEST_CASE("two drags are two entries")
    {
        Fixture f;
        const std::array first{ ControlOffsets{ .control = score, .offsets = { 8.0f, 0.0f, 640.0f, 80.0f } } };
        REQUIRE(setControlOffsets(f.edits, f.history, hud, first, "Resize 'Score'", true).has_value());
        f.history.seal();
        const std::array second{ ControlOffsets{ .control = score, .offsets = { 8.0f, 0.0f, 648.0f, 80.0f } } };
        REQUIRE(setControlOffsets(f.edits, f.history, hud, second, "Resize 'Score'", true).has_value());
        f.history.seal();
        f.undo();
        CHECK(f.offsets(score) == Sides{ 8.0f, 0.0f, 640.0f, 80.0f });
        f.undo();
        CHECK(f.offsets(score) == Sides{ 0.0f, 0.0f, 640.0f, 80.0f });
    }

    TEST_CASE("offsets a control has already record nothing")
    {
        Fixture f;
        const std::array same{ ControlOffsets{ .control = score, .offsets = { 0.0f, 0.0f, 640.0f, 80.0f } } };
        REQUIRE(setControlOffsets(f.edits, f.history, hud, same, "Move 'Score'", true).has_value());
        CHECK_FALSE(f.history.canUndo());
        CHECK_FALSE(f.documents.find(hud)->unpublished());
    }

    TEST_CASE("refuses a document that is not open and a missing control")
    {
        Fixture f;
        const std::array offsets{ ControlOffsets{ .control = ControlId{ 77 }, .offsets = {} } };
        CHECK(setControlOffsets(f.edits, f.history, 0x1234, offsets, "Move", false).error().code == ErrorCode::MissingDocument);
        CHECK(setControlOffsets(f.edits, f.history, hud, offsets, "Move", false).error().code == ErrorCode::MissingControl);
    }
}

TEST_SUITE("editor::dropOffsets")
{
    TEST_CASE("a point inside a parent lays the control out with its top left corner there")
    {
        for (const float scale : { 1.0f, 2.0f })
        {
            CAPTURE(scale);
            ControlTree tree;
            auto& parent = add(tree.root(), 2, { 100.0f, 100.0f, 500.0f, 400.0f });
            tree.layout({ 1920.0f * scale, 1080.0f * scale });
            REQUIRE(tree.scale() == doctest::Approx(scale));
            const Float2 point{ parent.rect().left() + 37.0f * scale, parent.rect().top() + 51.0f * scale };

            auto& dropped = add(parent, 3, dropOffsets(parent.rect(), point, tree.scale()));
            dropped.setCustomMinimumSize({ 50.0f, 20.0f });
            tree.layout({ 1920.0f * scale, 1080.0f * scale });
            CHECK(dropped.rect().position.x == doctest::Approx(point.x));
            CHECK(dropped.rect().position.y == doctest::Approx(point.y));
            // Its minimum size gives its extent
            CHECK(dropped.rect().size.x == doctest::Approx(50.0f * scale));
            CHECK(dropped.rect().size.y == doctest::Approx(20.0f * scale));
        }
    }

    TEST_CASE("snaps the corner, keeping a zero size")
    {
        const Rect parent{ .position = { 100.0f, 100.0f }, .size = { 400.0f, 300.0f } };
        CHECK(dropOffsets(parent, { 113.0f, 130.0f }, 1.0f, 8.0f) == Sides{ 16.0f, 32.0f, 16.0f, 32.0f });
        CHECK(dropOffsets(parent, { 113.0f, 130.0f }, 1.0f) == Sides{ 13.0f, 30.0f, 13.0f, 30.0f });
    }
}

TEST_SUITE("editor::dropControl")
{
    TEST_CASE("adds the control at the offsets as one undo entry")
    {
        Fixture f;
        constexpr ControlId hudControl{ 2 };
        const auto added = dropControl(f.edits, f.history, hud, "Button", hudControl, Sides{ 30.0f, 40.0f, 30.0f, 40.0f });
        REQUIRE(added.has_value());
        const auto& tree = f.documents.find(hud)->tree();
        const auto* button = tree.find(*added);
        REQUIRE(button);
        CHECK(dynamic_cast<const Button*>(button));
        CHECK(button->parent() == tree.find(hudControl));
        CHECK(button->parent()->children().back().get() == button);
        CHECK(button->anchors() == aegis::ui::presetAnchors(AnchorPreset::TopLeft));
        CHECK(f.offsets(*added) == Sides{ 30.0f, 40.0f, 30.0f, 40.0f });
        CHECK(f.history.nextUndoTitle() == "Add Button 'Button'");

        f.undo();
        CHECK_FALSE(tree.find(*added));
        CHECK_FALSE(f.history.canUndo());
        f.redo();
        REQUIRE(tree.find(*added));
        CHECK(f.offsets(*added) == Sides{ 30.0f, 40.0f, 30.0f, 40.0f });
    }

    TEST_CASE("under a container appends the control without offsets")
    {
        Fixture f;
        constexpr ControlId items{ 5 };
        const auto added = dropControl(f.edits, f.history, hud, "Label", items, std::nullopt);
        REQUIRE(added.has_value());
        const auto& tree = f.documents.find(hud)->tree();
        CHECK(tree.find(items)->children().back()->id() == *added);
        CHECK(f.offsets(*added) == Sides{});
        CHECK(f.history.nextUndoTitle() == "Add Label 'Label'");
    }

    TEST_CASE("refuses a missing document, parent or type, recording nothing")
    {
        Fixture f;
        CHECK(dropControl(f.edits, f.history, hud, "Button", ControlId{ 77 }, Sides{}).error().code == ErrorCode::MissingControl);
        CHECK(dropControl(f.edits, f.history, 0x1234, "Button", ControlId{ 2 }, Sides{}).error().code == ErrorCode::MissingDocument);
        CHECK_FALSE(dropControl(f.edits, f.history, hud, "NoSuchControl", ControlId{ 2 }, Sides{}).has_value());
        CHECK_FALSE(f.history.canUndo());
    }
}

TEST_SUITE("editor::anchorControls")
{
    TEST_CASE("names the presets and the entry")
    {
        CHECK(anchorPresetName(AnchorPreset::BottomRight) == "Bottom Right");
        CHECK(anchorPresetName(AnchorPreset::FullRect) == "Full Rect");
        CHECK(anchorTitle(AnchorPreset::BottomRight, 1, "Score") == "Anchor 'Score' Bottom Right");
        CHECK(anchorTitle(AnchorPreset::Center, 3, "Score") == "Anchor 3 controls Center");
    }

    TEST_CASE("a preset keeps the rectangle a canvas shows at scales 1 and 2")
    {
        for (const float scale : { 1.0f, 2.0f })
        {
            CAPTURE(scale);
            Fixture f;
            constexpr ControlId hudControl{ 2 };
            // The edited tree stands in for the canvas's: laid out, Hud at 100,100 to 500,400 UI units
            auto& tree = f.documents.find(hud)->tree();
            tree.find(hudControl)->setOffsets({ 100.0f, 100.0f, 500.0f, 400.0f });
            const Float2 size{ 1920.0f * scale, 1080.0f * scale };
            tree.layout(size);
            const Rect before = tree.find(hudControl)->rect();
            const auto shown = [&tree](ControlId id) -> std::optional<ShownRect> {
                const auto* control = tree.find(id);
                return ShownRect{ .rect = control->rect(), .parentRect = control->parent()->rect(), .scale = tree.scale() };
            };

            const std::array controls{ hudControl };
            REQUIRE(anchorControls(f.edits, f.history, hud, controls, AnchorPreset::BottomRight, shown).has_value());
            CHECK(tree.find(hudControl)->anchors() == Sides{ 1.0f, 1.0f, 1.0f, 1.0f });
            CHECK(f.offsets(hudControl) == Sides{ -1820.0f, -980.0f, -1420.0f, -680.0f });
            tree.layout(size);
            CHECK(tree.find(hudControl)->rect().position.x == doctest::Approx(before.position.x));
            CHECK(tree.find(hudControl)->rect().position.y == doctest::Approx(before.position.y));
            CHECK(tree.find(hudControl)->rect().size.x == doctest::Approx(before.size.x));
            CHECK(tree.find(hudControl)->rect().size.y == doctest::Approx(before.size.y));
            CHECK(f.history.nextUndoTitle() == "Anchor 'Hud' Bottom Right");

            f.undo();
            CHECK(tree.find(hudControl)->anchors() == Sides{});
            CHECK(f.offsets(hudControl) == Sides{ 100.0f, 100.0f, 500.0f, 400.0f });
            CHECK_FALSE(f.history.canUndo());
        }
    }

    TEST_CASE("without a canvas a preset keeps the offsets")
    {
        Fixture f;
        const std::array controls{ score, best };
        REQUIRE(anchorControls(f.edits, f.history, hud, controls, AnchorPreset::TopRight).has_value());
        const auto& tree = f.documents.find(hud)->tree();
        CHECK(tree.find(score)->anchors() == Sides{ 1.0f, 0.0f, 1.0f, 0.0f });
        CHECK(tree.find(best)->anchors() == Sides{ 1.0f, 0.0f, 1.0f, 0.0f });
        CHECK(f.offsets(score) == Sides{ 0.0f, 0.0f, 640.0f, 80.0f });
        CHECK(f.history.nextUndoTitle() == "Anchor 2 controls Top Right");
    }

    TEST_CASE("skips the root and the controls a container places")
    {
        Fixture f;
        const std::array controls{ ControlId{ 1 }, ControlId{ 6 } };
        REQUIRE(anchorControls(f.edits, f.history, hud, controls, AnchorPreset::Center).has_value());
        CHECK_FALSE(f.history.canUndo());
    }

    TEST_CASE("refuses a document that is not open and a missing control")
    {
        Fixture f;
        const std::array controls{ ControlId{ 77 } };
        CHECK(anchorControls(f.edits, f.history, 0x1234, controls, AnchorPreset::Center).error().code == ErrorCode::MissingDocument);
        CHECK(anchorControls(f.edits, f.history, hud, controls, AnchorPreset::Center).error().code == ErrorCode::MissingControl);
        CHECK_FALSE(f.history.canUndo());
    }
}
