#include <doctest/doctest.h>

import std;
import aegis.assets.data;
import aegis.math;
import aegis.reflect;
import aegis.serialize;
import aegis.ui;

namespace
{
using aegis::reflect::Node;
using aegis::reflect::TypeRegistry;
using aegis::serialize::ErrorCode;
using aegis::serialize::UiDocument;
using aegis::ui::AnchorPreset;
using aegis::ui::Center;
using aegis::ui::Column;
using aegis::ui::Control;
using aegis::ui::ControlId;
using aegis::ui::ControlState;
using aegis::ui::ControlTree;
using aegis::ui::FlatStyleBox;
using aegis::ui::FocusMode;
using aegis::ui::Margin;
using aegis::ui::registerControl;
using aegis::ui::registerControls;
using aegis::ui::Row;
using aegis::ui::Sides;
using aegis::ui::SizeAlign;
using aegis::ui::SizeFlags;
using aegis::ui::TextureStyleBox;
using aegis::ui::ThemeProperties;
using aegis::ui::ThemeStates;

// A game's own control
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

// A control type that is never registered
class Unregistered : public Control
{
};

// A type registered as something other than a control
struct Plain
{
    int value{ 0 };
};

void registerTypes(TypeRegistry& types)
{
    REQUIRE(registerControls(types).has_value());
    auto bar = registerControl<HealthBar>(types, "HealthBar");
    REQUIRE(bar.has_value());
    REQUIRE(bar->field("fraction", &HealthBar::fraction).status().has_value());
    REQUIRE(registerControl<NotDefaultConstructible>(types, "NotDefaultConstructible").has_value());
    auto plain = types.component<Plain>("Plain");
    REQUIRE(plain.has_value());
    REQUIRE(plain->field("value", &Plain::value).status().has_value());
}

auto readFile(const std::filesystem::path& path) -> std::string
{
    std::ifstream file{ path, std::ios::binary };
    REQUIRE(file.good());
    return std::string{ std::istreambuf_iterator<char>{ file }, {} };
}

// The golden file `name` without carriage returns, which a Windows checkout may add
auto golden(std::string_view name = "hud.ui") -> std::string
{
    std::string text = readFile(std::filesystem::path{ AEGIS_TEST_GOLDEN_DIR } / name);
    std::erase(text, '\r');
    return text;
}

// The theme overrides of "Bar/Title" in themed.ui: every kind of property, in two states
auto titleOverrides() -> ThemeStates
{
    ThemeStates states;
    ThemeProperties& normal = states[ControlState::Normal];
    normal.colors["fontColor"] = aegis::math::Float4{ 1.0f, 0.5f, 0.0f, 1.0f };
    normal.constants["outlineSize"] = 2.0f;
    normal.font = aegis::assets::AssetRef<aegis::ui::Font>{ aegis::assets::AssetId{ 0x5b0e17d2c94af3a1 } };
    normal.fontSize = 24.0f;
    normal.styleBoxes["panel"] = FlatStyleBox{ .fillColor = { 0.0f, 0.0f, 0.0f, 0.5f }, .cornerRadius = { 4.0f, 4.0f, 4.0f, 4.0f }, .contentMargins = { 8.0f, 4.0f, 8.0f, 4.0f } };
    normal.styleBoxes["frame"] = TextureStyleBox{
        .texture = aegis::assets::AssetRef<aegis::assets::Texture>{ aegis::assets::AssetId{ 0x08e3f5b6a1c47d29 } },
        .sliceMargins = { 6.0f, 6.0f, 6.0f, 6.0f },
    };
    states[ControlState::Hover].colors["fontColor"] = aegis::math::Float4{ 1.0f, 1.0f, 1.0f, 1.0f };
    return states;
}

// The tree of themed.ui: Root, its Row "Bar" and the Bar's "Title", which has theme overrides
auto themedTree() -> ControlTree
{
    ControlTree tree;
    tree.root().setName("Root");
    tree.root().setId(ControlId{ 1 });
    auto& bar = tree.root().emplaceChild<Row>();
    bar.setName("Bar");
    bar.setId(ControlId{ 2 });
    auto& title = bar.emplaceChild<Control>();
    title.setName("Title");
    title.setId(ControlId{ 3 });
    title.themeOverrides() = titleOverrides();
    return tree;
}

// A UI document whose root (line 7) has `children` (their text, from line 9 on); `types` is the header's table (line
// 5) and `rootFields` the root's "fields" text.
auto documentText(std::string_view children, std::string_view types = R"("Control": 1, "HealthBar": 1, "Row": 1)", std::string_view rootFields = "{}")
    -> std::string
{
    return std::format(R"({{
  "type": "UiDocument",
  "id": "00000000000000aa",
  "version": 1,
  "types": {{ {} }},
  "root": {{
    "id": "0000000000000001", "name": "Root", "type": "Control", "fields": {},
    "children": [
{}
    ]
  }}
}}
)",
        types, rootFields, children);
}

// A control on one line, for documentText
auto controlText(std::string_view id, std::string_view name, std::string_view type = "Control", std::string_view extra = "") -> std::string
{
    return std::format(R"(      {{ "id": "{}", "name": "{}", "type": "{}"{} }})", id, name, type, extra);
}

auto parse(std::string_view text, const TypeRegistry& types) -> std::expected<UiDocument, aegis::serialize::Error>
{
    auto document = aegis::serialize::parseUiDocument(text, types);
    if (!document)
        MESSAGE(aegis::serialize::describe(document.error()));
    return document;
}
}

TEST_SUITE("serialize::ui_document")
{
    TEST_CASE("round-trips a document with nested containers to identical bytes")
    {
        TypeRegistry types;
        registerTypes(types);
        const std::string text = golden();
        auto document = parse(text, types);
        REQUIRE(document.has_value());
        CHECK(aegis::serialize::writeUiDocument(*document).value() == text);
    }

    TEST_CASE("instantiates a document into a control tree")
    {
        TypeRegistry types;
        registerTypes(types);
        auto document = parse(golden(), types);
        REQUIRE(document.has_value());
        auto tree = aegis::serialize::instantiate(*document, types);
        REQUIRE(tree.has_value());

        CHECK(tree->root().name() == "Root");
        CHECK(tree->root().id() == ControlId{ 0x0a3e5c7b9d1f2468 });
        auto* hud = tree->find<Margin>("Hud");
        REQUIRE(hud != nullptr);
        CHECK(hud->margins() == Sides{ 16.0f, 16.0f, 16.0f, 16.0f });
        CHECK(hud->anchors() == Sides{ 0.0f, 0.0f, 1.0f, 0.0f });
        auto* bar = tree->find<Row>("Hud/Bar");
        REQUIRE(bar != nullptr);
        CHECK(bar->separation() == 8.0f);
        auto* score = tree->find<HealthBar>("Hud/Bar/Score");
        REQUIRE(score != nullptr);
        CHECK(score->fraction == 0.5f);
        CHECK(score->horizontalSizeFlags() == SizeFlags{ .align = SizeAlign::Fill, .expand = true });
        auto* lives = tree->find("Hud/Bar/Lives");
        REQUIRE(lives != nullptr);
        CHECK(lives->customMinimumSize() == aegis::math::Float2{ 32.0f, 32.0f });
        CHECK(lives->horizontalSizeFlags().align == SizeAlign::End);
        auto* menu = tree->find<Center>("Menu");
        REQUIRE(menu != nullptr);
        CHECK_FALSE(menu->visible());
        CHECK(tree->find<Column>("Menu/Panel") != nullptr);
        CHECK(tree->find(ControlId{ 0x5e7a9c1b3d5f7092 }) == score);

        // The order of the children is the file's
        REQUIRE(bar->children().size() == 2);
        CHECK(bar->children()[0].get() == score);
        CHECK(bar->children()[1].get() == lives);
    }

    TEST_CASE("saves an instantiated tree as the same file")
    {
        TypeRegistry types;
        registerTypes(types);
        const std::string text = golden();
        auto document = parse(text, types);
        REQUIRE(document.has_value());
        auto tree = aegis::serialize::instantiate(*document, types);
        REQUIRE(tree.has_value());
        auto saved = aegis::serialize::saveUiDocument(*tree, types, document->id);
        REQUIRE(saved.has_value());
        CHECK(aegis::serialize::writeUiDocument(*saved).value() == text);
    }

    TEST_CASE("saves a tree built in code and reads it back")
    {
        TypeRegistry types;
        registerTypes(types);
        ControlTree tree{ std::make_unique<Row>() };
        tree.root().setName("Root");
        tree.root().setId(ControlId{ 1 });
        auto& bar = tree.root().emplaceChild<HealthBar>();
        bar.setName("Bar");
        bar.setId(ControlId{ 2 });
        bar.fraction = 0.75f;
        auto& play = tree.root().emplaceChild<aegis::ui::Button>("Play");
        play.setName("Play");
        play.setId(ControlId{ 3 });
        play.setFocusMode(FocusMode::Click);

        auto saved = aegis::serialize::saveUiDocument(tree, types, 0xaa);
        REQUIRE(saved.has_value());
        const std::string text = aegis::serialize::writeUiDocument(*saved).value();
        CHECK(text.contains(R"("types": {
    "Button": 1,
    "HealthBar": 1,
    "Row": 1
  })"));
        CHECK(text.contains(R"("focusMode": "Click")"));
        auto document = parse(text, types);
        REQUIRE(document.has_value());
        auto loaded = aegis::serialize::instantiate(*document, types);
        REQUIRE(loaded.has_value());
        CHECK(dynamic_cast<Row*>(&loaded->root()) != nullptr);
        auto* loadedBar = loaded->find<HealthBar>("Bar");
        REQUIRE(loadedBar != nullptr);
        CHECK(loadedBar->fraction == 0.75f);
        CHECK(loadedBar->id() == ControlId{ 2 });
        auto* loadedPlay = loaded->find<aegis::ui::Button>("Play");
        REQUIRE(loadedPlay != nullptr);
        CHECK(loadedPlay->focusMode() == FocusMode::Click);
        CHECK(loadedBar->focusMode() == FocusMode::None);
    }

    TEST_CASE("round-trips a document holding a ScrollContainer")
    {
        TypeRegistry types;
        registerTypes(types);
        ControlTree tree;
        tree.root().setName("Root");
        tree.root().setId(ControlId{ 1 });
        auto& scroll = tree.root().emplaceChild<aegis::ui::ScrollContainer>();
        scroll.setName("List");
        scroll.setId(ControlId{ 2 });
        scroll.setHorizontalScrollMode(aegis::ui::ScrollMode::Disabled);
        scroll.setVerticalScrollMode(aegis::ui::ScrollMode::ShowAlways);
        scroll.setFollowFocus(false);
        auto& items = scroll.emplaceChild<Column>();
        items.setName("Items");
        items.setId(ControlId{ 3 });
        scroll.setScrollOffset({ 0.0f, 40.0f });
        tree.layout({ 800.0f, 600.0f });

        auto saved = aegis::serialize::saveUiDocument(tree, types, 0xbb);
        REQUIRE(saved.has_value());
        const std::string text = aegis::serialize::writeUiDocument(*saved).value();
        CHECK(text.contains(R"("horizontalScrollMode": "Disabled")"));
        CHECK(text.contains(R"("verticalScrollMode": "ShowAlways")"));
        CHECK(text.contains(R"("followFocus": false)"));
        // The scroll offset is run-time state: no field
        CHECK_FALSE(text.contains("scrollOffset"));

        auto document = parse(text, types);
        REQUIRE(document.has_value());
        CHECK(aegis::serialize::writeUiDocument(*document).value() == text);
        auto loaded = aegis::serialize::instantiate(*document, types);
        REQUIRE(loaded.has_value());
        auto* loadedScroll = loaded->find<aegis::ui::ScrollContainer>("List");
        REQUIRE(loadedScroll != nullptr);
        CHECK(loadedScroll->horizontalScrollMode() == aegis::ui::ScrollMode::Disabled);
        CHECK(loadedScroll->verticalScrollMode() == aegis::ui::ScrollMode::ShowAlways);
        CHECK_FALSE(loadedScroll->followFocus());
        CHECK(loadedScroll->scrollOffset() == aegis::math::Float2{});
        CHECK(loadedScroll->clipChildren());
        CHECK(loadedScroll->mouseFilter() == aegis::ui::MouseFilter::Stop);
        // Its bars are no controls: the one child is the Column
        REQUIRE(loadedScroll->children().size() == 1);
        CHECK(loaded->find<Column>("List/Items") == loadedScroll->children()[0].get());
    }

    TEST_CASE("round-trips a document holding a Popup, closed")
    {
        TypeRegistry types;
        registerTypes(types);
        ControlTree tree;
        tree.root().setName("Root");
        tree.root().setId(ControlId{ 1 });
        auto& popup = tree.root().emplaceChild<aegis::ui::Popup>();
        popup.setName("Choices");
        popup.setId(ControlId{ 2 });
        popup.setCustomMinimumSize({ 120.0f, 80.0f });
        auto& items = popup.emplaceChild<Column>();
        items.setName("Items");
        items.setId(ControlId{ 3 });
        // Whether it is open is run-time state: an open one saves as a closed one
        popup.open(aegis::ui::Rect{ .position = { 10.0f, 10.0f }, .size = { 100.0f, 20.0f } });
        tree.layout({ 800.0f, 600.0f });

        auto saved = aegis::serialize::saveUiDocument(tree, types, 0xcc);
        REQUIRE(saved.has_value());
        const std::string text = aegis::serialize::writeUiDocument(*saved).value();
        CHECK(text.contains(R"("type": "Popup")"));
        CHECK_FALSE(text.contains("open"));

        auto document = parse(text, types);
        REQUIRE(document.has_value());
        CHECK(aegis::serialize::writeUiDocument(*document).value() == text);
        auto loaded = aegis::serialize::instantiate(*document, types);
        REQUIRE(loaded.has_value());
        auto* loadedPopup = loaded->find<aegis::ui::Popup>("Choices");
        REQUIRE(loadedPopup != nullptr);
        CHECK_FALSE(loadedPopup->isOpen());
        CHECK(loadedPopup->customMinimumSize() == aegis::math::Float2{ 120.0f, 80.0f });
        CHECK(loadedPopup->mouseFilter() == aegis::ui::MouseFilter::Stop);
        CHECK(loaded->find<Column>("Choices/Items") != nullptr);
    }

    TEST_CASE("round-trips buttons' action modes and an OptionButton, writing no popup or list")
    {
        TypeRegistry types;
        registerTypes(types);
        ControlTree tree;
        tree.root().setName("Root");
        tree.root().setId(ControlId{ 1 });
        auto& play = tree.root().emplaceChild<aegis::ui::Button>("Play");
        play.setName("Play");
        play.setId(ControlId{ 2 });
        play.setActionMode(aegis::ui::ActionMode::Press);
        auto& quality = tree.root().emplaceChild<aegis::ui::OptionButton>();
        quality.setName("Quality");
        quality.setId(ControlId{ 3 });
        quality.setItemsText("Low\nMedium\nHigh");
        quality.setSelected(2);
        quality.setActionMode(aegis::ui::ActionMode::Release);
        // Open: its popup and list are run-time parts, saved neither open nor closed
        tree.layout({ 800.0f, 600.0f });
        tree.setFocus(&quality);
        tree.handleInput({ .keysPressed = aegis::ui::InputKey::Space });
        tree.layout({ 800.0f, 600.0f });
        REQUIRE(quality.popup().isOpen());

        auto saved = aegis::serialize::saveUiDocument(tree, types, 0xee);
        REQUIRE(saved.has_value());
        const std::string text = aegis::serialize::writeUiDocument(*saved).value();
        CHECK(text.contains(R"("actionMode": "Press")"));
        CHECK(text.contains(R"("actionMode": "Release")"));
        CHECK(text.contains(R"("items": "Low\nMedium\nHigh")"));
        CHECK(text.contains(R"("selected": 2)"));
        CHECK_FALSE(text.contains("Popup"));
        CHECK_FALSE(text.contains("ItemList"));
        CHECK(saved->root.children.size() == 2);
        CHECK(saved->root.children[1].children.empty());

        auto document = parse(text, types);
        REQUIRE(document.has_value());
        CHECK(aegis::serialize::writeUiDocument(*document).value() == text);
        auto loaded = aegis::serialize::instantiate(*document, types);
        REQUIRE(loaded.has_value());
        auto* loadedPlay = loaded->find<aegis::ui::Button>("Play");
        REQUIRE(loadedPlay != nullptr);
        CHECK(loadedPlay->actionMode() == aegis::ui::ActionMode::Press);
        auto* loadedQuality = loaded->find<aegis::ui::OptionButton>("Quality");
        REQUIRE(loadedQuality != nullptr);
        CHECK(loadedQuality->actionMode() == aegis::ui::ActionMode::Release);
        CHECK(loadedQuality->itemsText() == "Low\nMedium\nHigh");
        CHECK(loadedQuality->selected() == 2);
        CHECK(loadedQuality->text() == "High");
        CHECK_FALSE(loadedQuality->popup().isOpen());
    }

    TEST_CASE("round-trips a LineEdit's fields, writing no caret or selection")
    {
        TypeRegistry types;
        registerTypes(types);
        ControlTree tree;
        tree.root().setName("Root");
        tree.root().setId(ControlId{ 1 });
        auto& name = tree.root().emplaceChild<aegis::ui::LineEdit>();
        name.setName("Name");
        name.setId(ControlId{ 2 });
        name.setText("Ad\xC3\xA1");
        name.setPlaceholder("Your name");
        name.setMaxLength(12);
        name.setEditable(false);
        name.selectAll();

        auto saved = aegis::serialize::saveUiDocument(tree, types, 0xef);
        REQUIRE(saved.has_value());
        const std::string text = aegis::serialize::writeUiDocument(*saved).value();
        CHECK(text.contains(R"("type": "LineEdit")"));
        CHECK(text.contains(R"("placeholder": "Your name")"));
        CHECK(text.contains(R"("maxLength": 12)"));
        CHECK(text.contains(R"("editable": false)"));
        CHECK_FALSE(text.contains("caret"));

        auto document = parse(text, types);
        REQUIRE(document.has_value());
        CHECK(aegis::serialize::writeUiDocument(*document).value() == text);
        auto loaded = aegis::serialize::instantiate(*document, types);
        REQUIRE(loaded.has_value());
        auto* loadedName = loaded->find<aegis::ui::LineEdit>("Name");
        REQUIRE(loadedName != nullptr);
        CHECK(loadedName->text() == "Ad\xC3\xA1");
        CHECK(loadedName->placeholder() == "Your name");
        CHECK(loadedName->maxLength() == 12);
        CHECK_FALSE(loadedName->editable());
        CHECK(loadedName->caret() == 4);
        CHECK(loadedName->mouseFilter() == aegis::ui::MouseFilter::Stop);
        CHECK(loadedName->focusMode() == aegis::ui::FocusMode::All);
    }

    TEST_CASE("a button whose document leaves its action mode out activates on release")
    {
        TypeRegistry types;
        registerTypes(types);
        auto document = parse(documentText(controlText("0000000000000002", "Play", "Button"), R"("Button": 1, "Control": 1)"), types);
        REQUIRE(document.has_value());
        auto loaded = aegis::serialize::instantiate(*document, types);
        REQUIRE(loaded.has_value());
        auto* play = loaded->find<aegis::ui::Button>("Play");
        REQUIRE(play != nullptr);
        CHECK(play->actionMode() == aegis::ui::ActionMode::Release);
    }

    TEST_CASE("writes no internal child of a control")
    {
        TypeRegistry types;
        registerTypes(types);
        ControlTree tree;
        tree.root().setName("Root");
        tree.root().setId(ControlId{ 1 });
        auto& owner = tree.root().emplaceChild<Row>();
        owner.setName("Owner");
        owner.setId(ControlId{ 2 });
        auto& child = owner.emplaceChild<Control>();
        child.setName("Child");
        child.setId(ControlId{ 3 });
        // An internal child of an unregistered type, with an ID used above: saving would fail if it were walked
        auto& internal = owner.addInternalChild(std::make_unique<Unregistered>());
        internal.setName("Part");
        internal.setId(ControlId{ 3 });

        auto saved = aegis::serialize::saveUiDocument(tree, types, 0xdd);
        REQUIRE(saved.has_value());
        const std::string text = aegis::serialize::writeUiDocument(*saved).value();
        CHECK(text.contains(R"("name": "Child")"));
        CHECK_FALSE(text.contains("Part"));
        auto subtree = aegis::serialize::saveControl(owner, types);
        REQUIRE(subtree.has_value());
        CHECK(subtree->children.size() == 1);
    }

    TEST_CASE("reads a document that leaves out fields and children")
    {
        TypeRegistry types;
        registerTypes(types);
        auto document = parse(documentText(controlText("0000000000000002", "Bar", "HealthBar")), types);
        REQUIRE(document.has_value());
        auto tree = aegis::serialize::instantiate(*document, types);
        REQUIRE(tree.has_value());
        auto* bar = tree->find<HealthBar>("Bar");
        REQUIRE(bar != nullptr);
        CHECK(bar->fraction == 1.0f);
        CHECK(bar->children().empty());
    }
}

TEST_SUITE("serialize::ui_document subtrees")
{
    // The file of `control` as a document's root, to compare subtrees by: UiControl has no operator==.
    auto subtreeText(const aegis::serialize::UiControl& control) -> std::string
    {
        aegis::serialize::UiControl root = control;
        return aegis::serialize::writeUiDocument(UiDocument{ .id = 0xaa, .root = std::move(root) }).value();
    }

    // saveControl, then instantiateControl, then saveControl again: both saves give the same file
    void checkRoundTrip(const Control& subtree, const TypeRegistry& types)
    {
        auto saved = aegis::serialize::saveControl(subtree, types);
        REQUIRE(saved.has_value());
        CHECK(saved->id == subtree.id().value);
        CHECK(saved->name == subtree.name());
        auto created = aegis::serialize::instantiateControl(*saved, types);
        REQUIRE(created.has_value());
        const Control& made = **created;
        CHECK(typeid(made) == typeid(subtree));
        CHECK(made.parent() == nullptr);
        auto again = aegis::serialize::saveControl(made, types);
        REQUIRE(again.has_value());
        CHECK(subtreeText(*again) == subtreeText(*saved));
    }

    TEST_CASE("a subtree round-trips through saveControl and instantiateControl to identical bytes")
    {
        TypeRegistry types;
        registerTypes(types);
        auto document = parse(golden(), types);
        REQUIRE(document.has_value());
        auto tree = aegis::serialize::instantiate(*document, types);
        REQUIRE(tree.has_value());

        const Control* hud = tree->find("Hud");
        REQUIRE(hud != nullptr);
        checkRoundTrip(*hud, types);
        auto saved = aegis::serialize::saveControl(*hud, types);
        REQUIRE(saved.has_value());
        REQUIRE(saved->children.size() == 1);
        CHECK(saved->children[0].name == "Bar");
        CHECK(saved->children[0].children.size() == 2);

        // A leaf and a subtree with theme overrides
        checkRoundTrip(*tree->find("Hud/Bar/Score"), types);
        ControlTree themed = themedTree();
        checkRoundTrip(*themed.find("Bar"), types);
    }

    TEST_CASE("saveControl checks IDs within the subtree only")
    {
        TypeRegistry types;
        registerTypes(types);
        ControlTree tree = themedTree();
        // The title takes the root's ID, which is outside the Bar's subtree
        tree.find("Bar/Title")->setId(ControlId{ 1 });
        CHECK(aegis::serialize::saveControl(*tree.find("Bar"), types).has_value());
        CHECK_FALSE(aegis::serialize::saveControl(tree.root(), types).has_value());
    }

    TEST_CASE("saveControl refuses a subtree with a duplicate ID or a sibling name used twice")
    {
        TypeRegistry types;
        registerTypes(types);

        // A Row "Panel" (ID 10) with the children A (ID 11) and B (ID 12), and C (ID 13) below A
        auto panel = [] {
            auto row = std::make_unique<Row>();
            row->setName("Panel");
            row->setId(ControlId{ 10 });
            auto& a = row->emplaceChild<Control>();
            a.setName("A");
            a.setId(ControlId{ 11 });
            auto& b = row->emplaceChild<Control>();
            b.setName("B");
            b.setId(ControlId{ 12 });
            auto& c = a.emplaceChild<Control>();
            c.setName("C");
            c.setId(ControlId{ 13 });
            return row;
        };
        REQUIRE(aegis::serialize::saveControl(*panel(), types).has_value());

        auto duplicateId = panel();
        duplicateId->children()[0]->children()[0]->setId(ControlId{ 12 });
        auto saved = aegis::serialize::saveControl(*duplicateId, types);
        REQUIRE_FALSE(saved.has_value());
        CHECK(saved.error().code == ErrorCode::DuplicateControl);

        auto duplicateName = panel();
        duplicateName->children()[1]->setName("A");
        saved = aegis::serialize::saveControl(*duplicateName, types);
        REQUIRE_FALSE(saved.has_value());
        CHECK(saved.error().code == ErrorCode::DuplicateControl);
    }
}

TEST_SUITE("serialize::ui_document theme overrides")
{
    TEST_CASE("round-trips theme overrides on a nested control to identical bytes")
    {
        TypeRegistry types;
        registerTypes(types);
        const std::string text = golden("themed.ui");
        auto document = parse(text, types);
        REQUIRE(document.has_value());
        CHECK(aegis::serialize::writeUiDocument(*document).value() == text);

        auto tree = aegis::serialize::instantiate(*document, types);
        REQUIRE(tree.has_value());
        auto* title = tree->find("Bar/Title");
        REQUIRE(title != nullptr);
        CHECK(title->themeOverrides() == titleOverrides());
        CHECK(title->themeOverrides() == document->root.children.at(0).children.at(0).themeOverrides);
        CHECK(tree->root().themeOverrides().empty());
        CHECK(tree->find("Bar")->themeOverrides().empty());
    }

    TEST_CASE("saves a tree's theme overrides")
    {
        TypeRegistry types;
        registerTypes(types);
        auto saved = aegis::serialize::saveUiDocument(themedTree(), types, 0xaa);
        REQUIRE(saved.has_value());
        CHECK(saved->root.children.at(0).children.at(0).themeOverrides == titleOverrides());
        CHECK(aegis::serialize::writeUiDocument(*saved).value() == golden("themed.ui"));
    }

    TEST_CASE("writes no theme overrides for a tree without them")
    {
        TypeRegistry types;
        registerTypes(types);
        ControlTree tree = themedTree();
        tree.find("Bar/Title")->themeOverrides() = {};
        auto saved = aegis::serialize::saveUiDocument(tree, types, 0xaa);
        REQUIRE(saved.has_value());
        const std::string text = aegis::serialize::writeUiDocument(*saved).value();
        CHECK_FALSE(text.contains("themeOverrides"));

        // The same bytes as the file with the overrides taken out
        std::string expected = golden("themed.ui");
        const auto start = expected.find(",\n            \"themeOverrides\"");
        const auto end = expected.find(",\n            \"children\"", start);
        REQUIRE(start != std::string::npos);
        REQUIRE(end != std::string::npos);
        expected.erase(start, end - start);
        CHECK(text == expected);
    }
}

TEST_SUITE("serialize::ui_document versions")
{
    TEST_CASE("upgrades a control type at an older version through its migration")
    {
        // HealthBar version 1 saved "percent" from 0 to 100; version 2 holds "fraction" from 0 to 1
        TypeRegistry types;
        REQUIRE(registerControls(types).has_value());
        auto bar = registerControl<HealthBar>(types, "HealthBar");
        REQUIRE(bar.has_value());
        bar->field("fraction", &HealthBar::fraction).version(2).migration(1, [](Node& fields) -> std::expected<void, aegis::reflect::Error> {
            if (const Node* percent = fields.find("percent"); percent && percent->number())
            {
                const double fraction = *percent->number() / 100.0;
                fields.remove("percent");
                fields.set("fraction", Node::makeNumber(fraction));
            }
            return {};
        });
        REQUIRE(bar->status().has_value());

        auto document = parse(documentText(controlText("0000000000000002", "Bar", "HealthBar", R"(, "fields": { "percent": 25 })"), R"("Control": 1, "HealthBar": 1)"), types);
        REQUIRE(document.has_value());
        auto tree = aegis::serialize::instantiate(*document, types);
        REQUIRE(tree.has_value());
        auto* loaded = tree->find<HealthBar>("Bar");
        REQUIRE(loaded != nullptr);
        CHECK(loaded->fraction == 0.25f);

        const std::string saved = aegis::serialize::writeUiDocument(*document).value();
        CHECK(saved.contains(R"("HealthBar": 2)"));
        CHECK(saved.contains(R"("fraction": 0.25)"));
        CHECK_FALSE(saved.contains("percent"));
    }

    TEST_CASE("reads earlier type and field names and writes the current ones")
    {
        TypeRegistry types;
        REQUIRE(registerControls(types).has_value());
        auto bar = registerControl<HealthBar>(types, "HealthBar");
        REQUIRE(bar.has_value());
        REQUIRE(bar->field("fraction", &HealthBar::fraction).alias("LifeBar").fieldAlias("amount", "fraction").status().has_value());

        auto document = parse(documentText(controlText("0000000000000002", "Bar", "LifeBar", R"(, "fields": { "amount": 0.5 })"), R"("Control": 1, "LifeBar": 1)"), types);
        REQUIRE(document.has_value());
        auto tree = aegis::serialize::instantiate(*document, types);
        REQUIRE(tree.has_value());
        auto* loaded = tree->find<HealthBar>("Bar");
        REQUIRE(loaded != nullptr);
        CHECK(loaded->fraction == 0.5f);

        const std::string saved = aegis::serialize::writeUiDocument(*document).value();
        CHECK(saved.contains(R"("type": "HealthBar")"));
        CHECK(saved.contains(R"("fraction": 0.5)"));
        CHECK_FALSE(saved.contains("LifeBar"));
        CHECK_FALSE(saved.contains("amount"));
    }
}

TEST_SUITE("serialize::ui_document errors")
{
    struct Case
    {
        std::string_view name;
        std::string children;
        ErrorCode code;
        std::uint32_t line;
        std::string types{ R"("Control": 1, "HealthBar": 1, "Row": 1)" };
    };

    TEST_CASE("fails with the line of the problem")
    {
        // documentText puts the header's types on line 5, the root on line 7 and its children from line 9 on
        const auto cases = std::to_array<Case>({
            { "an unknown control key", controlText("0000000000000002", "A", "Control", R"(, "parent": "0000000000000001")"), ErrorCode::InvalidData, 9 },
            { "an unknown control type", controlText("0000000000000002", "A", "Sprite"), ErrorCode::UnknownType, 9 },
            { "a type that is not a control", controlText("0000000000000002", "A", "Plain"), ErrorCode::InvalidData, 9 },
            { "a type in the types table that is not a control", controlText("0000000000000002", "A"), ErrorCode::InvalidData, 5, R"("Control": 1, "Plain": 1)" },
            { "a control type missing from the types table", controlText("0000000000000002", "A", "Column"), ErrorCode::InvalidData, 9 },
            { "an unknown field", controlText("0000000000000002", "A", "Control", R"(, "fields": { "color": 1 })"), ErrorCode::UnknownField, 9 },
            { "a field of the wrong kind", controlText("0000000000000002", "A", "HealthBar", R"(, "fields": { "fraction": "full" })"), ErrorCode::InvalidValue, 9 },
            { "an enum value that is no enumerator", controlText("0000000000000002", "A", "Control", R"(, "fields": { "horizontalAlign": "Middle" })"), ErrorCode::InvalidValue, 9 },
            { "fields that are not an object", controlText("0000000000000002", "A", "Control", R"(, "fields": [])"), ErrorCode::InvalidData, 9 },
            { "a missing name", R"(      { "id": "0000000000000002", "type": "Control" })", ErrorCode::InvalidData, 9 },
            { "a missing type", R"(      { "id": "0000000000000002", "name": "A" })", ErrorCode::InvalidData, 9 },
            { "a zero control ID", controlText("0000000000000000", "A"), ErrorCode::InvalidData, 9 },
            { "a bad control ID", controlText("00000000000000XY", "A"), ErrorCode::InvalidData, 9 },
            { "a control ID used twice", controlText("0000000000000002", "A") + ",\n" + controlText("0000000000000002", "B"), ErrorCode::DuplicateControl, 10 },
            { "the root's control ID used again", controlText("0000000000000001", "A"), ErrorCode::DuplicateControl, 9 },
            { "an empty name", controlText("0000000000000002", ""), ErrorCode::InvalidData, 9 },
            { "a name with a slash", controlText("0000000000000002", "Hud/Score"), ErrorCode::InvalidData, 9 },
            { "two siblings with one name", controlText("0000000000000002", "A") + ",\n" + controlText("0000000000000003", "A"), ErrorCode::DuplicateControl, 10 },
            { "an unknown type in the types table", controlText("0000000000000002", "A"), ErrorCode::UnknownType, 5, R"("Control": 1, "Sprite": 1)" },
            { "a type version newer than the engine", controlText("0000000000000002", "A"), ErrorCode::UnsupportedVersion, 7, R"("Control": 2)" },
            { "theme overrides that are not an object", controlText("0000000000000002", "A", "Control", R"(, "themeOverrides": [])"), ErrorCode::InvalidData, 9 },
            { "an unknown state in theme overrides", R"(      { "id": "0000000000000002", "name": "A", "type": "Control", "themeOverrides": {
        "pressd": {} } })",
                ErrorCode::InvalidData, 10 },
            { "a base in theme overrides", R"(      { "id": "0000000000000002", "name": "A", "type": "Control", "themeOverrides": {
        "base": "Label" } })",
                ErrorCode::InvalidData, 10 },
            { "an unknown property in theme overrides", R"(      { "id": "0000000000000002", "name": "A", "type": "Control", "themeOverrides": {
        "normal": {
          "color": {} } } })",
                ErrorCode::InvalidData, 11 },
            { "an override color of 3 numbers", R"(      { "id": "0000000000000002", "name": "A", "type": "Control", "themeOverrides": {
        "normal": { "colors": {
          "fontColor": [1, 1, 1] } } } })",
                ErrorCode::InvalidValue, 11 },
        });

        TypeRegistry types;
        registerTypes(types);
        for (const auto& c : cases)
        {
            CAPTURE(c.name);
            auto document = aegis::serialize::parseUiDocument(documentText(c.children, c.types), types);
            REQUIRE_FALSE(document.has_value());
            CAPTURE(aegis::serialize::describe(document.error()));
            CHECK(document.error().code == c.code);
            CHECK(document.error().line == c.line);
        }
    }

    TEST_CASE("names the line in the description")
    {
        TypeRegistry types;
        registerTypes(types);
        auto document = aegis::serialize::parseUiDocument(documentText(controlText("0000000000000002", "A", "Sprite")), types);
        REQUIRE_FALSE(document.has_value());
        CHECK(aegis::serialize::describe(document.error()).starts_with("line 9: UnknownType"));
    }

    TEST_CASE("allows one name in different parents")
    {
        TypeRegistry types;
        registerTypes(types);
        const std::string children = controlText("0000000000000002", "Label", "Control", R"(, "children": [{ "id": "0000000000000004", "name": "Label", "type": "Control" }])") + ",\n" + controlText("0000000000000003", "Other", "Control", R"(, "children": [{ "id": "0000000000000005", "name": "Label", "type": "Control" }])");
        auto document = parse(documentText(children), types);
        REQUIRE(document.has_value());
        auto tree = aegis::serialize::instantiate(*document, types);
        REQUIRE(tree.has_value());
        CHECK(tree->find("Label/Label") != nullptr);
        CHECK(tree->find("Other/Label") != nullptr);
    }

    TEST_CASE("rejects another file type and a newer layout version")
    {
        TypeRegistry types;
        registerTypes(types);
        std::string scene = documentText(controlText("0000000000000002", "A"));
        scene.replace(scene.find("UiDocument"), 10, "Scene");
        auto wrongType = aegis::serialize::parseUiDocument(scene, types);
        REQUIRE_FALSE(wrongType.has_value());
        CHECK(wrongType.error().code == ErrorCode::WrongType);
        CHECK(wrongType.error().line == 2);

        std::string newer = documentText(controlText("0000000000000002", "A"));
        newer.replace(newer.find(R"("version": 1)"), 12, R"("version": 2)");
        auto unsupported = aegis::serialize::parseUiDocument(newer, types);
        REQUIRE_FALSE(unsupported.has_value());
        CHECK(unsupported.error().code == ErrorCode::UnsupportedVersion);
        CHECK(unsupported.error().line == 4);
    }

    TEST_CASE("fails to instantiate a control type that cannot be created")
    {
        TypeRegistry types;
        registerTypes(types);
        auto document = parse(documentText(controlText("0000000000000002", "A", "NotDefaultConstructible"), R"("Control": 1, "NotDefaultConstructible": 1)"), types);
        REQUIRE(document.has_value());
        auto tree = aegis::serialize::instantiate(*document, types);
        REQUIRE_FALSE(tree.has_value());
        CHECK(tree.error().code == ErrorCode::UnknownType);
        CHECK(tree.error().line == 9);
    }

    TEST_CASE("refuses to save a tree that would not read back")
    {
        TypeRegistry types;
        registerTypes(types);

        // Each tree: a root "Root" with ID 1 and two children, A (ID 2) and B (ID 3), then one change
        struct SaveCase
        {
            std::string_view name;
            std::function<void(ControlTree&)> change;
            ErrorCode code;
        };
        const auto cases = std::to_array<SaveCase>({
            { "a zero control ID", [](ControlTree& tree) { tree.root().children()[1]->setId(ControlId{}); }, ErrorCode::InvalidData },
            { "a control ID used twice", [](ControlTree& tree) { tree.root().children()[1]->setId(ControlId{ 2 }); }, ErrorCode::DuplicateControl },
            { "two siblings with one name", [](ControlTree& tree) { tree.root().children()[1]->setName("A"); }, ErrorCode::DuplicateControl },
            { "an empty name", [](ControlTree& tree) { tree.root().setName(""); }, ErrorCode::InvalidData },
            { "a name with a slash", [](ControlTree& tree) { tree.root().children()[0]->setName("A/B"); }, ErrorCode::InvalidData },
            { "an unregistered control type", [](ControlTree& tree) { tree.root().children()[0]->emplaceChild<Unregistered>().setId(ControlId{ 4 }); }, ErrorCode::UnknownType },
        });
        for (const auto& c : cases)
        {
            CAPTURE(c.name);
            ControlTree tree;
            tree.root().setName("Root");
            tree.root().setId(ControlId{ 1 });
            auto& a = tree.root().emplaceChild<Control>();
            a.setName("A");
            a.setId(ControlId{ 2 });
            auto& b = tree.root().emplaceChild<Control>();
            b.setName("B");
            b.setId(ControlId{ 3 });
            REQUIRE(aegis::serialize::saveUiDocument(tree, types, 0xaa).has_value());

            c.change(tree);
            auto saved = aegis::serialize::saveUiDocument(tree, types, 0xaa);
            REQUIRE_FALSE(saved.has_value());
            CAPTURE(aegis::serialize::describe(saved.error()));
            CHECK(saved.error().code == c.code);
        }
    }
}
