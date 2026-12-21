export module aegis.ui:line_edit;
import std;
import aegis.math;
import :control;
import :draw_list;
import :font;
import :geometry;
import :input;
import :text_layout;

export namespace aegis::ui
{
// A one-line text field (Godot's LineEdit): it holds one line of UTF-8 text, a caret and a selection, both byte indices
// into the text on codepoint boundaries. Grapheme clusters (combining marks, emoji sequences) are not kept together.
//
// Keys, while it has the focus: Left and Right move the caret by a codepoint (to the selection's start or end when
// there is one), Home and End to the ends, extending the selection with Shift held; Backspace and Delete remove the
// selection, or the codepoint before or after the caret; Select All selects everything; Copy and Cut hand the selection
// to the clipboard (InputResponse::clipboard), Cut also removing it; Enter emits TextSubmitted and keeps the focus.
// Escape drops the focus (the tree's rule for a control that takes text).
//
// Text: typed and pasted text replace the selection at the caret, after losing its line breaks and other control
// characters (a tab becomes a space) and cut to `maxLength`. Every edit by input emits TextChanged; the setters emit
// nothing.
//
// Pointer: a press puts the caret at the nearest boundary and dragging extends the selection; Shift+press extends it
// from the caret; two clicks select the word around the press (a run between whitespace), three select all.
//
// Text wider than the field scrolls sideways so the caret stays inside the content rectangle (the `normal` style box's
// content margins), and is cut to it. It draws the `normal` style box (`readOnly` while it isn't editable, `disabled`
// while disabled), the selection in `selectionColor`, the text in `fontColor` or the placeholder in `placeholderColor`,
// the caret (`caretWidth` wide, one line high, in `caretColor`) while it is focused and editable, and `focus` on top while
// it has the focus. It starts with mouse filter Stop and focus mode All.
class LineEdit : public Control
{
public:
    LineEdit();
    explicit LineEdit(std::string text);

    // The text, UTF-8. Setting it cleans the text as typed text is (line breaks and other control characters dropped,
    // a tab as a space, an invalid byte as U+FFFD), so it stays one line, but keeps it longer than `maxLength`; it puts
    // the caret at the end, clears the selection and emits nothing.
    [[nodiscard]] auto text() const -> const std::string& { return m_text; }
    void setText(std::string text);

    // Shown dimmed while the text is empty.
    [[nodiscard]] auto placeholder() const -> const std::string& { return m_placeholder; }
    void setPlaceholder(std::string placeholder) { m_placeholder = std::move(placeholder); }

    // The most codepoints input leaves in the text, 0 for no limit: input can't lengthen a text at or past it.
    [[nodiscard]] auto maxLength() const -> std::int32_t { return m_maxLength; }
    void setMaxLength(std::int32_t length) { m_maxLength = std::max(length, 0); }

    // Whether input edits the text. A field that isn't takes no text and reads only the keys that move the caret, Select
    // All and Copy; it draws no caret.
    [[nodiscard]] auto editable() const -> bool { return m_editable; }
    void setEditable(bool editable) { m_editable = editable; }

    // The caret as a byte index into the text. Setting it snaps it to the codepoint boundary at or before it (the end for
    // one past the text) and clears the selection.
    [[nodiscard]] auto caret() const -> std::size_t { return m_caret; }
    void setCaret(std::size_t caret);
    // The selection's start and end byte indices, start first; equal for none.
    [[nodiscard]] auto selection() const -> std::pair<std::size_t, std::size_t>;
    // Selects the whole text, the caret at its end.
    void selectAll();

    // How far the text is scrolled left behind the content rectangle, in UI units, as of the last layout.
    [[nodiscard]] auto scrollOffset() const -> float { return m_scroll; }
    // The content rectangle of the last layout, in pixels: the rectangle less the `normal` box's content margins.
    [[nodiscard]] auto contentRect() const -> const Rect& { return m_contentRect; }
    // The x in pixels, as of the last layout's scroll offset, of the codepoint boundary at or before byte `index`:
    // where the caret shows when it is there. The content rectangle's left without a ready font.
    [[nodiscard]] auto caretX(std::size_t index) const -> float;

    [[nodiscard]] auto themeType() const -> std::string_view override { return "LineEdit"; }
    // Editable: Left, Right, Home, End, Backspace, Delete, Select All, Copy, Cut and Enter. Otherwise Left, Right, Home,
    // End, Select All and Copy.
    [[nodiscard]] auto keysRead() const -> InputKey override;
    // While it is editable
    [[nodiscard]] auto takesText() const -> bool override { return m_editable; }
    void draw(DrawList& list) const override;

protected:
    // One line high and 4 ems wide, plus the `normal` box's content margins
    [[nodiscard]] auto contentMinimumSize() const -> math::Float2 override;
    // Keeps the content rectangle and scrolls the caret into it
    void placeChildren(float scale) override;
    void pointerPressed(math::Float2 position, std::uint32_t clicks, InputModifiers modifiers, InputResponse& response) override;
    void pointerDragged(math::Float2 position, InputResponse& response) override;
    void keyPressed(InputKey key, InputModifiers modifiers, InputResponse& response) override;
    void textEntered(std::string_view text, InputResponse& response) override;
    void pasted(std::string_view text, InputResponse& response) override;

private:
    // The text laid out with a font at a size, and the x of its codepoint boundaries (caretOffsets)
    struct LaidOutText
    {
        const Font* font{ nullptr };
        float fontSize{ 0.0f };
        std::uint64_t version{ 0 };
        TextLayout layout;
        std::vector<float> offsets;
    };

    // The text's codepoints: the number of boundaries less one
    [[nodiscard]] auto length() const -> std::size_t { return m_boundaries.size() - 1; }
    // The boundary index of the byte index `byte`, which is one
    [[nodiscard]] auto boundaryIndex(std::size_t byte) const -> std::size_t;
    // The text laid out with the theme's font, made again only when the text, the font or its size changed; null
    // without a ready font
    [[nodiscard]] auto laidOut() const -> const LaidOutText*;
    // The boundary nearest to `x` (pixels) as of the last layout; the end without a ready font
    [[nodiscard]] auto boundaryAt(float x) const -> std::size_t;
    // The `caretWidth` constant, in UI units
    [[nodiscard]] auto caretWidth() const -> float;

    // Moves the caret to the byte index `caret`, a boundary, keeping the selection's anchor with `extend`
    void moveCaret(std::size_t caret, bool extend);
    // Selects the run of whitespace or of other codepoints around the codepoint under `x` (pixels)
    void selectWord(float x);
    // Replaces the selection by `text` (control characters dropped, cut to maxLength) and puts the caret after it;
    // emits TextChanged when the text changed
    void insert(std::string_view text, InputResponse& response);
    // Removes the bytes [start, end) and puts the caret at `start`; emits TextChanged when they were not empty
    void erase(std::size_t start, std::size_t end, InputResponse& response);
    // Takes note that m_text changed: its boundaries and its layout's version
    void textChanged();
    // Scrolls so the caret is inside the content rectangle
    void keepCaretVisible();

    std::string m_text;
    std::string m_placeholder;
    std::int32_t m_maxLength{ 0 };
    bool m_editable{ true };

    // The caret and the selection's other end, byte indices on boundaries
    std::size_t m_caret{ 0 };
    std::size_t m_anchor{ 0 };
    // The byte index of each codepoint boundary, 0 and the text's size included
    std::vector<std::size_t> m_boundaries{ 0 };
    // Counts the text's changes, so the laid-out text knows its own is stale
    std::uint64_t m_version{ 0 };

    // The last layout's pixels per UI unit and content rectangle, and the scroll offset in UI units
    float m_scale{ 1.0f };
    Rect m_contentRect;
    float m_scroll{ 0.0f };

    // A press that drags the caret: the pointer's x at the last press or drag; none after two or three clicks, which
    // select by word or all
    std::optional<float> m_dragX;

    mutable std::optional<LaidOutText> m_laidOut;
    mutable TextLayoutCache m_placeholderText;
};
}
