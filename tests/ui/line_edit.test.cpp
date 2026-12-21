#include <doctest/doctest.h>

import std;
import aegis.math;
import aegis.ui;

namespace
{
using namespace aegis;
using namespace aegis::ui;

auto typed(std::string text) -> InputFrame
{
    return { .text = std::move(text) };
}

auto key(InputKey pressed, bool shift = false) -> InputFrame
{
    return { .keysPressed = pressed, .shiftDown = shift };
}

auto paste(std::string text) -> InputFrame
{
    return { .paste = std::move(text) };
}

auto press(float x, float y, double time = 0.0, bool shift = false) -> InputFrame
{
    return { .cursor = math::Float2{ x, y }, .primaryDown = true, .primaryPressed = true, .shiftDown = shift, .time = time };
}

auto drag(float x, float y) -> InputFrame
{
    return { .cursor = math::Float2{ x, y }, .primaryDown = true };
}

auto release(float x, float y) -> InputFrame
{
    return { .cursor = math::Float2{ x, y }, .primaryReleased = true };
}

auto changed(std::string text) -> ControlEvent
{
    return { .control = ControlId{ 3 }, .kind = ControlEventKind::TextChanged, .text = std::move(text) };
}

auto submitted(std::string text) -> ControlEvent
{
    return { .control = ControlId{ 3 }, .kind = ControlEventKind::TextSubmitted, .text = std::move(text) };
}

// Whether `text` is valid UTF-8: decoding it gives no U+FFFD (none of the tests' texts holds one)
auto validUtf8(std::string_view text) -> bool
{
    return !decodeUtf8(text).contains(U'\xFFFD');
}

// A tree whose UI units are pixels, holding a focused LineEdit `width` units wide and 40 high at its top left, in the
// default theme (content margins 8 at the sides, a caret 1 wide)
struct Fixture
{
    ControlTree tree{ ScaleSettings{ .mode = ScaleMode::Dpi } };
    LineEdit& field;

    explicit Fixture(float width = 300.0f) :
        field{ tree.root().emplaceChild<LineEdit>() }
    {
        field.setId(ControlId{ 3 });
        field.setOffsets({ 0.0f, 0.0f, width, 40.0f });
        layout();
        tree.setFocus(&field);
    }

    void layout() { tree.layout({ 800.0f, 600.0f }); }

    // Handles `frame`, then lays out, as a host's frame does
    auto run(const InputFrame& frame) -> InputResult
    {
        InputResult result = tree.handleInput(frame);
        layout();
        return result;
    }

    // A press and its release at `x`, at the field's middle
    auto click(float x, double time = 0.0, bool shift = false) -> InputResult
    {
        InputResult result = run(press(x, 20.0f, time, shift));
        run(release(x, 20.0f));
        return result;
    }

    // The x a third of the way from the boundary at byte `index` to the next one: nearest to it
    auto near(std::size_t index, std::size_t next) const -> float
    {
        return field.caretX(index) + (field.caretX(next) - field.caretX(index)) / 3.0f;
    }
};
}

TEST_SUITE("ui::LineEdit")
{
    TEST_CASE("starts as a field that takes the pointer, the focus and text")
    {
        const LineEdit field;
        CHECK(field.mouseFilter() == MouseFilter::Stop);
        CHECK(field.focusMode() == FocusMode::All);
        CHECK(field.editable());
        CHECK(field.takesText());
        CHECK(field.text().empty());
        CHECK(field.maxLength() == 0);
        CHECK(field.themeType() == "LineEdit");
    }

    TEST_CASE("types, erases and moves over multibyte UTF-8, keeping the text valid")
    {
        Fixture f;
        // a (1 byte), é (2), € (3), 😀 (4)
        const std::string text = "a\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80";
        InputResult result = f.run(typed(text));
        CHECK(f.field.text() == text);
        CHECK(f.field.caret() == 10);
        CHECK(result.textFocus);
        CHECK(result.events == std::vector{ changed(text) });

        f.run(key(InputKey::Left));
        CHECK(f.field.caret() == 6);
        result = f.run(key(InputKey::Backspace));
        CHECK(f.field.text() == "a\xC3\xA9\xF0\x9F\x98\x80");
        CHECK(f.field.caret() == 3);
        CHECK(result.events == std::vector{ changed(f.field.text()) });

        f.run(key(InputKey::Delete));
        CHECK(f.field.text() == "a\xC3\xA9");
        CHECK(f.field.caret() == 3);

        f.run(key(InputKey::Left));
        CHECK(f.field.caret() == 1);
        f.run(typed("\xE2\x82\xAC"));
        CHECK(f.field.text() == "a\xE2\x82\xAC\xC3\xA9");
        CHECK(f.field.caret() == 4);
        f.run(key(InputKey::Home));
        f.run(key(InputKey::Delete));
        CHECK(f.field.text() == "\xE2\x82\xAC\xC3\xA9");
        f.run(key(InputKey::Right));
        CHECK(f.field.caret() == 3);
        f.run(key(InputKey::Delete));
        CHECK(f.field.text() == "\xE2\x82\xAC");
        CHECK(validUtf8(f.field.text()));

        // Nothing to erase: no edit, no event
        f.run(key(InputKey::Delete));
        f.run(key(InputKey::Home));
        CHECK(f.run(key(InputKey::Backspace)).events.empty());
        CHECK(f.field.text() == "\xE2\x82\xAC");
    }

    TEST_CASE("selects with Shift and the arrows, Home and End, and types over the selection")
    {
        Fixture f;
        f.field.setText("hello");
        f.run(key(InputKey::Left, true));
        f.run(key(InputKey::Left, true));
        CHECK(f.field.selection() == std::pair<std::size_t, std::size_t>{ 3, 5 });
        CHECK(f.field.caret() == 3);
        f.run(key(InputKey::Right, true));
        CHECK(f.field.selection() == std::pair<std::size_t, std::size_t>{ 4, 5 });

        f.run(key(InputKey::Home, true));
        CHECK(f.field.selection() == std::pair<std::size_t, std::size_t>{ 0, 5 });
        CHECK(f.field.caret() == 0);
        // Right without Shift goes to the selection's end and ends it
        f.run(key(InputKey::Right));
        CHECK(f.field.caret() == 5);
        CHECK(f.field.selection() == std::pair<std::size_t, std::size_t>{ 5, 5 });

        f.run(key(InputKey::Left));
        f.run(key(InputKey::End, true));
        CHECK(f.field.selection() == std::pair<std::size_t, std::size_t>{ 4, 5 });
        f.run(key(InputKey::Left));
        CHECK(f.field.caret() == 4);

        f.run(key(InputKey::Home, true));
        const InputResult result = f.run(typed("J"));
        CHECK(f.field.text() == "Jo");
        CHECK(f.field.caret() == 1);
        CHECK(result.events == std::vector{ changed("Jo") });

        f.run(key(InputKey::SelectAll));
        CHECK(f.field.selection() == std::pair<std::size_t, std::size_t>{ 0, 2 });
        f.run(key(InputKey::Backspace));
        CHECK(f.field.text().empty());
    }

    TEST_CASE("pastes one line, dropping line breaks and control characters, and cuts input to maxLength")
    {
        Fixture f;
        InputResult result = f.run(paste("one\ntwo\r\n\tthree\x7F"));
        CHECK(f.field.text() == "onetwo three");
        CHECK(result.events == std::vector{ changed("onetwo three") });
        // Nothing left after the cleaning: no edit
        CHECK(f.run(paste("\n\r")).events.empty());

        f.field.setText("abc");
        f.field.setMaxLength(5);
        f.run(paste("d\xC3\xA9"
                    "fgh"));
        CHECK(f.field.text() == "abcd\xC3\xA9");
        result = f.run(typed("x"));
        CHECK(f.field.text() == "abcd\xC3\xA9");
        CHECK(result.events.empty());

        // Typed over a selection, what fits replaces it
        f.run(key(InputKey::Left, true));
        f.run(typed("xyz"));
        CHECK(f.field.text() == "abcdx");

        // setText keeps a longer text; input can't lengthen it, but erases from it
        f.field.setText("abcdefgh");
        CHECK(f.field.text() == "abcdefgh");
        f.run(typed("i"));
        CHECK(f.field.text() == "abcdefgh");
        f.run(key(InputKey::Backspace));
        CHECK(f.field.text() == "abcdefg");

        // setText keeps one line too: a line break would break the drawn text away from its caret
        f.field.setText("Ada\r\nLove\tlace");
        CHECK(f.field.text() == "AdaLove lace");
        CHECK(f.field.caret() == 12);
    }

    TEST_CASE("copies and cuts the selection to the clipboard")
    {
        Fixture f;
        f.field.setText("hello world");
        // Nothing selected: nothing copied
        CHECK_FALSE(f.run(key(InputKey::Copy)).clipboard.has_value());

        f.run(key(InputKey::SelectAll));
        InputResult result = f.run(key(InputKey::Copy));
        CHECK(result.clipboard == std::optional<std::string>{ "hello world" });
        CHECK(result.events.empty());
        CHECK(f.field.text() == "hello world");

        f.field.setCaret(6);
        f.run(key(InputKey::End, true));
        result = f.run(key(InputKey::Cut));
        CHECK(result.clipboard == std::optional<std::string>{ "world" });
        CHECK(f.field.text() == "hello ");
        CHECK(result.events == std::vector{ changed("hello ") });
    }

    TEST_CASE("places the caret by a press, extends by a drag or Shift, and selects a word or all by more clicks")
    {
        Fixture f;
        f.field.setText("hello big world");
        f.layout();
        f.click(f.near(2, 3));
        CHECK(f.field.caret() == 2);
        CHECK(f.field.selection() == std::pair<std::size_t, std::size_t>{ 2, 2 });

        // Shift+press extends from the caret
        f.click(f.near(9, 10), 1.0, true);
        CHECK(f.field.selection() == std::pair<std::size_t, std::size_t>{ 2, 9 });

        // A drag extends from the press
        f.run(press(f.near(0, 1), 20.0f, 2.0));
        CHECK(f.field.selection() == std::pair<std::size_t, std::size_t>{ 0, 0 });
        f.run(drag(f.near(5, 6), 20.0f));
        CHECK(f.field.selection() == std::pair<std::size_t, std::size_t>{ 0, 5 });
        CHECK(f.field.caret() == 5);
        f.run(release(f.near(5, 6), 20.0f));

        // In the middle of "big": one click places, two select the word, three everything
        const float big = (f.field.caretX(6) + f.field.caretX(9)) * 0.5f;
        f.click(big, 3.0);
        CHECK(f.field.selection().first == f.field.selection().second);
        f.click(big, 3.1);
        CHECK(f.field.selection() == std::pair<std::size_t, std::size_t>{ 6, 9 });
        CHECK(f.field.caret() == 9);
        f.click(big, 3.2);
        CHECK(f.field.selection() == std::pair<std::size_t, std::size_t>{ 0, 15 });

        // Two clicks on a space select the run of whitespace
        f.field.setText("a   b");
        f.layout();
        const float space = (f.field.caretX(2) + f.field.caretX(3)) * 0.5f;
        f.click(space, 5.0);
        f.click(space, 5.1);
        CHECK(f.field.selection() == std::pair<std::size_t, std::size_t>{ 1, 4 });

        // A press past the text's end puts the caret at the end
        f.click(250.0f, 7.0);
        CHECK(f.field.caret() == 5);
    }

    TEST_CASE("scrolls a text wider than the field so the caret stays inside its content rectangle")
    {
        Fixture f{ 80.0f };
        const auto caretInside = [&f] {
            const float x = f.field.caretX(f.field.caret());
            const Rect& content = f.field.contentRect();
            return x >= content.left() - 0.01f && x + 1.0f <= content.right() + 0.01f;
        };
        f.run(typed("a text much wider than the field it is typed in"));
        CHECK(f.field.contentRect().size.x == doctest::Approx(64.0f));
        CHECK(f.field.scrollOffset() > 0.0f);
        CHECK(caretInside());
        // The end of the text (and the caret after it) at the content's right edge
        CHECK(f.field.caretX(f.field.text().size()) + 1.0f == doctest::Approx(f.field.contentRect().right()));

        f.run(key(InputKey::Home));
        CHECK(f.field.scrollOffset() == 0.0f);
        CHECK(f.field.caretX(0) == doctest::Approx(f.field.contentRect().left()));

        for (int i = 0; i < 20; ++i)
            f.run(key(InputKey::Right));
        CHECK(caretInside());

        // A text that got shorter pulls the scroll back
        f.run(key(InputKey::End));
        f.run(key(InputKey::SelectAll));
        f.run(typed("ab"));
        CHECK(f.field.scrollOffset() == 0.0f);
        CHECK(caretInside());
    }

    TEST_CASE("takes no typing while not editable, but moves, selects and copies")
    {
        Fixture f;
        f.field.setText("fixed");
        f.field.setEditable(false);
        CHECK_FALSE(f.field.takesText());
        CHECK((f.field.keysRead() & InputKey::Backspace) == InputKey::None);
        CHECK((f.field.keysRead() & InputKey::Enter) == InputKey::None);

        InputResult result = f.run(typed("x"));
        CHECK_FALSE(result.textFocus);
        CHECK(f.field.text() == "fixed");
        CHECK(f.run(key(InputKey::Backspace)).events.empty());
        CHECK(f.run(paste("y")).events.empty());
        CHECK(f.field.text() == "fixed");

        f.run(key(InputKey::Left, true));
        CHECK(f.field.selection() == std::pair<std::size_t, std::size_t>{ 4, 5 });
        f.run(key(InputKey::SelectAll));
        result = f.run(key(InputKey::Copy));
        CHECK(result.clipboard == std::optional<std::string>{ "fixed" });
        CHECK(f.run(key(InputKey::Cut)).events.empty());
        CHECK(f.field.text() == "fixed");
    }

    TEST_CASE("emits TextChanged for each edit and TextSubmitted on Enter, keeping the focus, and nothing for setText")
    {
        Fixture f;
        f.field.setText("Ada");
        CHECK(f.field.caret() == 3);
        CHECK(f.run({}).events.empty());

        CHECK(f.run(typed("m")).events == std::vector{ changed("Adam") });
        CHECK(f.run(key(InputKey::Backspace)).events == std::vector{ changed("Ada") });
        CHECK(f.run(paste("!")).events == std::vector{ changed("Ada!") });

        const InputResult result = f.run(key(InputKey::Enter));
        CHECK(result.events == std::vector{ submitted("Ada!") });
        CHECK(f.field.hasFocus());
        CHECK(result.textFocus);

        // Escape drops the focus, on a frame that still has the text focus
        const InputResult escaped = f.run(key(InputKey::Escape));
        CHECK(escaped.textFocus);
        CHECK_FALSE(f.field.hasFocus());
    }

    TEST_CASE("snaps a caret set inside a codepoint to the boundary before it")
    {
        LineEdit field{ "a\xE2\x82\xAC"
                        "b" };
        CHECK(field.caret() == 5);
        field.setCaret(2);
        CHECK(field.caret() == 1);
        field.setCaret(4);
        CHECK(field.caret() == 4);
        field.setCaret(99);
        CHECK(field.caret() == 5);
        field.selectAll();
        CHECK(field.selection() == std::pair<std::size_t, std::size_t>{ 0, 5 });
        field.setCaret(1);
        CHECK(field.selection() == std::pair<std::size_t, std::size_t>{ 1, 1 });
    }

    TEST_CASE("is one line high and 4 ems wide inside its box's margins")
    {
        Fixture f;
        const auto& font = ControlTree::defaultFont();
        REQUIRE(font);
        CHECK(f.field.minimumSize().x == doctest::Approx(4.0f * 16.0f + 16.0f));
        CHECK(f.field.minimumSize().y == doctest::Approx(font->lineHeight() * 16.0f + 12.0f));
    }

    TEST_CASE("draws its box, the selection, the text and the caret while focused")
    {
        Fixture f;
        f.field.setText("draw me");
        f.run(key(InputKey::Left, true));
        DrawList list;
        f.tree.draw(list);
        std::size_t boxes = 0;
        std::size_t glyphRuns = 0;
        for (const DrawCommand& command : list.commands())
        {
            if (std::holds_alternative<DrawStyleBox>(command))
                ++boxes;
            if (std::holds_alternative<DrawGlyphs>(command))
                ++glyphRuns;
        }
        // normal, selection, caret, focus
        CHECK(boxes == 4);
        CHECK(glyphRuns == 1);

        // Unfocused: no caret and no focus ring
        f.tree.setFocus(nullptr);
        list.clear();
        f.tree.draw(list);
        boxes = 0;
        for (const DrawCommand& command : list.commands())
            boxes += std::holds_alternative<DrawStyleBox>(command) ? 1 : 0;
        CHECK(boxes == 2);
    }
}
