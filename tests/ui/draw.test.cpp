#include <doctest/doctest.h>

import std;
import aegis.assets.data;
import aegis.math;
import aegis.ui;

namespace
{
using namespace aegis;
using namespace aegis::ui;

// A tree whose UI units are pixels times `scale`: the DPI scale mode
auto treeAt(float scale = 1.0f) -> ControlTree
{
    ControlTree tree{ ScaleSettings{ .mode = ScaleMode::Dpi } };
    tree.layout({ 800.0f, 600.0f }, scale);
    return tree;
}

// Places `control` at (x, y) with a size of (width, height) UI units, below the root's top left corner
void place(Control& control, float x, float y, float width, float height)
{
    control.setOffsets({ x, y, x + width, y + height });
}

auto drawn(ControlTree& tree, DrawList list = {}) -> DrawList
{
    tree.layout({ 800.0f, 600.0f }, tree.scale());
    tree.draw(list);
    return list;
}

auto readyTexture(std::uint64_t id) -> assets::AssetRef<assets::Texture>
{
    // A ready slot without a texture object: aegis.ui never looks inside one
    return { assets::AssetId{ id }, std::make_shared<assets::AssetSlot<assets::Texture>>(assets::AssetSlot<assets::Texture>{ .state = assets::AssetState::Ready }) };
}

void checkRect(const Rect& rect, float x, float y, float width, float height)
{
    CHECK(rect.position.x == doctest::Approx(x));
    CHECK(rect.position.y == doctest::Approx(y));
    CHECK(rect.size.x == doctest::Approx(width));
    CHECK(rect.size.y == doctest::Approx(height));
}

auto defaultStyleBox(std::string_view type, std::string_view name) -> const FlatStyleBox&
{
    return std::get<FlatStyleBox>(ControlTree::defaultTheme().find(type)->properties[ControlState::Normal].styleBoxes.at(std::string{ name }));
}

template<class Command>
auto as(const DrawCommand& command) -> const Command&
{
    REQUIRE(std::holds_alternative<Command>(command));
    return std::get<Command>(command);
}

// A Box that keeps a strip of `strip` pixels at its right to itself: its children are cut to the rest, and it draws a
// style box over the strip after them
class Framed : public Box
{
public:
    float strip{ 20.0f };

    [[nodiscard]] auto childClip() const -> Rect override { return { .position = rect().position, .size = { rect().size.x - strip, rect().size.y } }; }
    void drawOverChildren(DrawList& list) const override
    {
        list.addStyleBox(Rect{ .position = { rect().right() - strip, rect().top() }, .size = { strip, rect().size.y } }, FlatStyleBox{});
    }
};
}

TEST_SUITE("ui::DrawList")
{
    TEST_CASE("draws a Box as its theme's panel style box over its rectangle")
    {
        ControlTree tree = treeAt();
        auto& box = tree.root().emplaceChild<Box>();
        place(box, 10.0f, 20.0f, 100.0f, 50.0f);
        const DrawList list = drawn(tree);

        REQUIRE(list.commands().size() == 1);
        const auto& command = as<DrawStyleBox>(list.commands()[0]);
        checkRect(command.rect, 10.0f, 20.0f, 100.0f, 50.0f);
        CHECK(std::get<FlatStyleBox>(command.box) == defaultStyleBox("Box", "panel"));
    }

    TEST_CASE("turns a style box's lengths into pixels by the tree's scale")
    {
        ControlTree tree = treeAt(2.0f);
        auto& box = tree.root().emplaceChild<Box>();
        place(box, 10.0f, 20.0f, 100.0f, 50.0f);
        box.themeOverrides()[ControlState::Normal].styleBoxes["panel"] = FlatStyleBox{
            .cornerRadius = { 1.0f, 2.0f, 3.0f, 4.0f },
            .borderWidth = 1.5f,
            .shadowSize = 3.0f,
            .shadowOffset = { 1.0f, 2.0f },
            .contentMargins = { 1.0f, 2.0f, 3.0f, 4.0f },
        };
        const DrawList list = drawn(tree);

        REQUIRE(list.commands().size() == 1);
        const auto& command = as<DrawStyleBox>(list.commands()[0]);
        checkRect(command.rect, 20.0f, 40.0f, 200.0f, 100.0f);
        const auto& box2 = std::get<FlatStyleBox>(command.box);
        CHECK(box2.cornerRadius == Corners{ 2.0f, 4.0f, 6.0f, 8.0f });
        CHECK(box2.borderWidth == 3.0f);
        CHECK(box2.shadowSize == 6.0f);
        CHECK(box2.shadowOffset == math::Float2{ 2.0f, 4.0f });
        CHECK(box2.contentMargins == Sides{ 2.0f, 4.0f, 6.0f, 8.0f });
    }

    TEST_CASE("leaves out a texture style box until its texture is ready")
    {
        ControlTree tree = treeAt();
        auto& box = tree.root().emplaceChild<Box>();
        place(box, 0.0f, 0.0f, 10.0f, 10.0f);
        box.themeOverrides()[ControlState::Normal].styleBoxes["panel"] = TextureStyleBox{ .texture = assets::AssetRef<assets::Texture>{ assets::AssetId{ 5 } } };
        CHECK(drawn(tree).commands().empty());

        box.themeOverrides()[ControlState::Normal].styleBoxes["panel"] = TextureStyleBox{ .texture = readyTexture(5), .sliceMargins = { 4.0f, 4.0f, 4.0f, 4.0f } };
        const DrawList list = drawn(tree);
        REQUIRE(list.commands().size() == 1);
        CHECK(std::get<TextureStyleBox>(as<DrawStyleBox>(list.commands()[0]).box).sliceMargins == Sides{ 4.0f, 4.0f, 4.0f, 4.0f });
    }

    TEST_CASE("fits a TextureRect's texture by each stretch mode")
    {
        ControlTree tree = treeAt();
        auto& image = tree.root().emplaceChild<TextureRect>();
        place(image, 0.0f, 0.0f, 100.0f, 100.0f);
        image.setTexture(readyTexture(9));
        image.setTint({ 1.0f, 0.5f, 0.5f, 1.0f });
        const DrawList::TextureSizeLookup sizes = [](const assets::AssetRef<assets::Texture>& texture) -> std::optional<math::Float2> {
            if (texture.id() == assets::AssetId{ 9 })
                return math::Float2{ 20.0f, 10.0f };
            return std::nullopt;
        };

        SUBCASE("Stretch: over the whole rectangle")
        {
            image.setStretch(TextureStretch::Stretch);
            const DrawList list = drawn(tree, DrawList{ sizes });
            REQUIRE(list.commands().size() == 1);
            const auto& command = as<DrawTexture>(list.commands()[0]);
            checkRect(command.rect, 0.0f, 0.0f, 100.0f, 100.0f);
            CHECK(command.texture == image.texture());
            CHECK(command.tint == math::Float4{ 1.0f, 0.5f, 0.5f, 1.0f });
        }
        SUBCASE("KeepAspect: as large as fits, in the middle")
        {
            image.setStretch(TextureStretch::KeepAspect);
            const DrawList list = drawn(tree, DrawList{ sizes });
            REQUIRE(list.commands().size() == 1);
            checkRect(as<DrawTexture>(list.commands()[0]).rect, 0.0f, 25.0f, 100.0f, 50.0f);
        }
        SUBCASE("Center: at its own size, in the middle")
        {
            image.setStretch(TextureStretch::Center);
            const DrawList list = drawn(tree, DrawList{ sizes });
            REQUIRE(list.commands().size() == 1);
            checkRect(as<DrawTexture>(list.commands()[0]).rect, 40.0f, 45.0f, 20.0f, 10.0f);
        }
        SUBCASE("KeepAspect and Center draw nothing while the size is unknown")
        {
            image.setStretch(TextureStretch::KeepAspect);
            CHECK(drawn(tree).commands().empty());
            image.setStretch(TextureStretch::Center);
            CHECK(drawn(tree).commands().empty());
        }
        SUBCASE("nothing while the texture is not ready")
        {
            image.setTexture(assets::AssetRef<assets::Texture>{ assets::AssetId{ 9 } });
            CHECK(drawn(tree, DrawList{ sizes }).commands().empty());
        }
    }

    TEST_CASE("scales a centered texture's own size with the UI")
    {
        ControlTree tree = treeAt(2.0f);
        auto& image = tree.root().emplaceChild<TextureRect>();
        place(image, 0.0f, 0.0f, 100.0f, 100.0f);
        image.setTexture(readyTexture(9));
        image.setStretch(TextureStretch::Center);
        const DrawList list = drawn(tree, DrawList{ [](const auto&) { return std::optional{ math::Float2{ 20.0f, 10.0f } }; } });
        REQUIRE(list.commands().size() == 1);
        checkRect(as<DrawTexture>(list.commands()[0]).rect, 80.0f, 90.0f, 40.0f, 20.0f);
    }

    TEST_CASE("fills a ProgressBar from the left by its value")
    {
        ControlTree tree = treeAt();
        auto& bar = tree.root().emplaceChild<ProgressBar>();
        place(bar, 10.0f, 10.0f, 200.0f, 20.0f);
        bar.setMinimum(10.0f);
        bar.setMaximum(30.0f);

        SUBCASE("at 0 %: the background only")
        {
            bar.setValue(10.0f);
            const DrawList list = drawn(tree);
            REQUIRE(list.commands().size() == 1);
            const auto& background = as<DrawStyleBox>(list.commands()[0]);
            checkRect(background.rect, 10.0f, 10.0f, 200.0f, 20.0f);
            CHECK(std::get<FlatStyleBox>(background.box) == defaultStyleBox("ProgressBar", "background"));
        }
        SUBCASE("at 50 %: the fill over the left half")
        {
            bar.setValue(20.0f);
            const DrawList list = drawn(tree);
            REQUIRE(list.commands().size() == 2);
            checkRect(as<DrawStyleBox>(list.commands()[0]).rect, 10.0f, 10.0f, 200.0f, 20.0f);
            const auto& fill = as<DrawStyleBox>(list.commands()[1]);
            checkRect(fill.rect, 10.0f, 10.0f, 100.0f, 20.0f);
            CHECK(std::get<FlatStyleBox>(fill.box) == defaultStyleBox("ProgressBar", "fill"));
        }
        SUBCASE("at 100 %: the fill over all of it, even past the maximum")
        {
            bar.setValue(45.0f);
            const DrawList list = drawn(tree);
            REQUIRE(list.commands().size() == 2);
            checkRect(as<DrawStyleBox>(list.commands()[1]).rect, 10.0f, 10.0f, 200.0f, 20.0f);
        }
        SUBCASE("with the percentage as text in the middle")
        {
            bar.setValue(20.0f);
            bar.setShowPercentage(true);
            const DrawList list = drawn(tree);
            REQUIRE(list.commands().size() == 3);
            const auto& text = as<DrawGlyphs>(list.commands()[2]);
            REQUIRE(text.glyphs.size() == 3);
            CHECK(text.glyphs[0].codepoint == U'5');
            CHECK(text.glyphs[2].codepoint == U'%');
            const float left = text.glyphs.front().rect.left();
            const float right = text.glyphs.back().rect.right();
            CHECK((left + right) * 0.5f == doctest::Approx(110.0f).epsilon(0.02));
        }
    }

    TEST_CASE("gives an empty ProgressBar range a ratio of 0")
    {
        ProgressBar bar;
        bar.setMinimum(5.0f);
        bar.setMaximum(5.0f);
        bar.setValue(5.0f);
        CHECK(bar.ratio() == 0.0f);
    }

    TEST_CASE("draws a Label's glyphs in pixels with its theme's font and colors")
    {
        ControlTree tree = treeAt(2.0f);
        auto& label = tree.root().emplaceChild<Label>("Hi you");
        place(label, 10.0f, 20.0f, 0.0f, 0.0f);
        const DrawList list = drawn(tree);

        REQUIRE(list.commands().size() == 1);
        const auto& text = as<DrawGlyphs>(list.commands()[0]);
        const auto& theme = ControlTree::defaultTheme().find("Label")->properties[ControlState::Normal];
        CHECK(text.font.get() == ControlTree::defaultFont().get());
        CHECK(text.fontSize == 32.0f);
        CHECK(text.color == theme.colors.at("fontColor"));
        CHECK(text.outlineColor == theme.colors.at("fontOutlineColor"));
        CHECK(text.outlineSize == theme.constants.at("outlineSize") * 2.0f);

        // One quad per glyph with an outline: the space has none. Each is the layout's quad, scaled and moved to the
        // label's top left.
        const TextLayout& layout = label.textLayout();
        REQUIRE(text.glyphs.size() == 5);
        REQUIRE(layout.glyphs.size() == 5);
        for (std::size_t i = 0; i < text.glyphs.size(); ++i)
        {
            const Rect& expected = layout.glyphs[i].rect;
            checkRect(text.glyphs[i].rect, 20.0f + expected.left() * 2.0f, 40.0f + expected.top() * 2.0f, expected.size.x * 2.0f, expected.size.y * 2.0f);
            CHECK(text.glyphs[i].atlasRect == layout.glyphs[i].atlasRect);
        }
    }

    TEST_CASE("lays a Label out again at the theme's font size until it sets its own")
    {
        ControlTree tree = treeAt();
        auto& label = tree.root().emplaceChild<Label>("Score");
        tree.layout({ 800.0f, 600.0f });
        const float themed = label.minimumSize().y;

        label.themeOverrides()[ControlState::Normal].fontSize = 32.0f;
        tree.layout({ 800.0f, 600.0f });
        CHECK(label.effectiveFontSize() == 32.0f);
        CHECK(label.minimumSize().y == doctest::Approx(themed * 2.0f));

        label.setFontSize(8.0f);
        tree.layout({ 800.0f, 600.0f });
        CHECK(label.minimumSize().y == doctest::Approx(themed * 0.5f));
    }

    TEST_CASE("draws a Button's style box by its state, its text, and its focus box on top")
    {
        ControlTree tree = treeAt();
        auto& button = tree.root().emplaceChild<Button>("Play");
        place(button, 10.0f, 20.0f, 100.0f, 40.0f);

        const DrawList normal = drawn(tree);
        REQUIRE(normal.commands().size() == 2);
        const auto& box = as<DrawStyleBox>(normal.commands()[0]);
        checkRect(box.rect, 10.0f, 20.0f, 100.0f, 40.0f);
        CHECK(std::get<FlatStyleBox>(box.box) == defaultStyleBox("Button", "normal"));
        CHECK_FALSE(as<DrawGlyphs>(normal.commands()[1]).glyphs.empty());

        static_cast<void>(tree.handleInput(InputFrame{ .cursor = math::Float2{ 50.0f, 30.0f } }));
        const DrawList hovered = drawn(tree);
        CHECK(std::get<FlatStyleBox>(as<DrawStyleBox>(hovered.commands()[0]).box) == defaultStyleBox("Button", "hover"));

        static_cast<void>(tree.handleInput(InputFrame{ .keysPressed = InputKey::Tab }));
        const DrawList focused = drawn(tree);
        REQUIRE(focused.commands().size() == 3);
        CHECK(std::get<FlatStyleBox>(as<DrawStyleBox>(focused.commands()[0]).box) == defaultStyleBox("Button", "normal"));
        const auto& focus = as<DrawStyleBox>(focused.commands()[2]);
        checkRect(focus.rect, 10.0f, 20.0f, 100.0f, 40.0f);
        CHECK(std::get<FlatStyleBox>(focus.box) == defaultStyleBox("Button", "focus"));
    }

    TEST_CASE("draws a CheckBox's check square by whether it is checked")
    {
        ControlTree tree = treeAt();
        auto& box = tree.root().emplaceChild<CheckBox>("Music");
        place(box, 0.0f, 0.0f, 100.0f, 30.0f);

        const DrawList unchecked = drawn(tree);
        REQUIRE(unchecked.commands().size() == 2);
        const auto& square = as<DrawStyleBox>(unchecked.commands()[0]);
        checkRect(square.rect, 0.0f, 7.0f, 16.0f, 16.0f);
        CHECK(std::get<FlatStyleBox>(square.box) == defaultStyleBox("CheckBox", "unchecked"));
        CHECK(as<DrawGlyphs>(unchecked.commands()[1]).glyphs.front().rect.left() > 20.0f); // After the square (16) and the gap (8), less the glyph's padding

        box.setChecked(true);
        CHECK(std::get<FlatStyleBox>(as<DrawStyleBox>(drawn(tree).commands()[0]).box) == defaultStyleBox("CheckBox", "checked"));
    }

    TEST_CASE("draws a Slider's track, its filled part and its grabber at the value")
    {
        ControlTree tree = treeAt();
        auto& slider = tree.root().emplaceChild<Slider>();
        place(slider, 0.0f, 0.0f, 216.0f, 20.0f);
        slider.setValue(50.0f);

        const DrawList list = drawn(tree);
        REQUIRE(list.commands().size() == 3);
        checkRect(as<DrawStyleBox>(list.commands()[0]).rect, 0.0f, 8.0f, 216.0f, 4.0f);
        checkRect(as<DrawStyleBox>(list.commands()[1]).rect, 0.0f, 8.0f, 108.0f, 4.0f);
        const auto& grabber = as<DrawStyleBox>(list.commands()[2]);
        checkRect(grabber.rect, 100.0f, 2.0f, 16.0f, 16.0f);
        CHECK(std::get<FlatStyleBox>(grabber.box) == defaultStyleBox("Slider", "grabber"));
    }

    TEST_CASE("draws controls in tree order and clips those that ask to")
    {
        ControlTree tree = treeAt();
        auto& outer = tree.root().emplaceChild<Box>();
        place(outer, 0.0f, 0.0f, 100.0f, 100.0f);
        outer.setClipChildren(true);
        auto& inner = outer.emplaceChild<Box>();
        place(inner, 50.0f, 50.0f, 100.0f, 100.0f);
        inner.setClipChildren(true);
        auto& after = tree.root().emplaceChild<Box>();
        place(after, 200.0f, 0.0f, 10.0f, 10.0f);
        auto& hidden = tree.root().emplaceChild<Box>();
        hidden.setVisible(false);

        const DrawList list = drawn(tree);
        REQUIRE(list.commands().size() == 7);
        checkRect(as<PushClip>(list.commands()[0]).rect, 0.0f, 0.0f, 100.0f, 100.0f);
        checkRect(as<DrawStyleBox>(list.commands()[1]).rect, 0.0f, 0.0f, 100.0f, 100.0f);
        // Cut to the clip rectangle around it
        checkRect(as<PushClip>(list.commands()[2]).rect, 50.0f, 50.0f, 50.0f, 50.0f);
        checkRect(as<DrawStyleBox>(list.commands()[3]).rect, 50.0f, 50.0f, 100.0f, 100.0f);
        as<PopClip>(list.commands()[4]);
        as<PopClip>(list.commands()[5]);
        checkRect(as<DrawStyleBox>(list.commands()[6]).rect, 200.0f, 0.0f, 10.0f, 10.0f);
    }

    TEST_CASE("cuts children to the control's child clip and draws over them after its subtree")
    {
        ControlTree tree = treeAt();
        auto& framed = tree.root().emplaceChild<Framed>();
        place(framed, 0.0f, 0.0f, 100.0f, 100.0f);
        framed.setClipChildren(true);
        auto& child = framed.emplaceChild<Box>();
        place(child, 50.0f, 0.0f, 100.0f, 10.0f);

        DrawList list = drawn(tree);
        REQUIRE(list.commands().size() == 7);
        checkRect(as<PushClip>(list.commands()[0]).rect, 0.0f, 0.0f, 100.0f, 100.0f);
        checkRect(as<DrawStyleBox>(list.commands()[1]).rect, 0.0f, 0.0f, 100.0f, 100.0f);
        // The children's clip, then the child, then what the control draws over it: outside that clip, inside its own
        checkRect(as<PushClip>(list.commands()[2]).rect, 0.0f, 0.0f, 80.0f, 100.0f);
        checkRect(as<DrawStyleBox>(list.commands()[3]).rect, 50.0f, 0.0f, 100.0f, 10.0f);
        as<PopClip>(list.commands()[4]);
        checkRect(as<DrawStyleBox>(list.commands()[5]).rect, 80.0f, 0.0f, 20.0f, 100.0f);
        as<PopClip>(list.commands()[6]);

        // A control that doesn't clip draws over its children all the same, with no clip
        framed.setClipChildren(false);
        list = drawn(tree);
        REQUIRE(list.commands().size() == 3);
        checkRect(as<DrawStyleBox>(list.commands()[0]).rect, 0.0f, 0.0f, 100.0f, 100.0f);
        checkRect(as<DrawStyleBox>(list.commands()[1]).rect, 50.0f, 0.0f, 100.0f, 10.0f);
        checkRect(as<DrawStyleBox>(list.commands()[2]).rect, 80.0f, 0.0f, 20.0f, 100.0f);
    }
}
