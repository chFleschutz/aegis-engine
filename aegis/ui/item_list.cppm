export module aegis.ui:item_list;
import std;
import aegis.math;
import :control;
import :draw_list;
import :font;
import :geometry;
import :input;
import :scroll_bar;
import :text_layout;

export namespace aegis::ui
{
// A column of one-line text items drawn from data, with no control per row (Godot's ItemList): layout, drawing and hit
// testing visit only the rows in view, so a list of 100,000 items costs about what one of 100 does.
//
// Rows: each is one line of the theme's font at its size, plus the `itemMargin` constant above and below; the text is
// inset by `itemMargin` at the left and ellipsized to the row's width (the content width less the scroll bar). The list
// scrolls vertically with a ScrollBar, which shows while the rows overflow and is styled by the "ScrollBar" theme type.
//
// Input: a press on a row selects it and emits ValueChanged with its index, unless it was selected already; a second
// click on the same row, or Enter, emits ItemActivated with the selected index. Up and Down move the selection by a row,
// PageUp and PageDown by the rows that fit, Home and End to the ends, each emitting ValueChanged when it moved and
// keeping the selection in view; an empty list ignores them and Enter. The wheel scrolls by the ScrollBar's
// `scrollStep`, and is left to the controls above at the end of the range (and with Shift held, as the list has no
// sideways scrolling).
//
// It draws its theme's `panel` style box, then for each row in view `hovered` under the pointer, `selected` on the
// selected row and its text in `fontColor` or `fontSelectedColor`, the rows cut to the panel's content rectangle; then
// the scroll bar, and `focus` on top while it has the focus. It starts with mouse filter Stop and focus mode All.
//
// One item is selected at most. The selection and the items are fields; the scroll offset is run-time state.
class ItemList : public Control
{
public:
    ItemList();

    // The items, one line of UTF-8 each.
    [[nodiscard]] auto items() const -> std::span<const std::string> { return m_items; }
    void setItems(std::vector<std::string> items);
    // The items as the `items` field holds them: one per line, '\n' between them. Setting it splits the text at each
    // '\n': an empty line is an empty item, and a '\n' at the very end adds none.
    [[nodiscard]] auto itemsText() const -> std::string;
    void setItemsText(std::string_view text);

    // The selected item's index, -1 for none. Setting it emits nothing and scrolls nowhere; an index past the items
    // (or below -1) becomes -1 at the next layout.
    [[nodiscard]] auto selected() const -> std::int32_t { return m_selected; }
    void setSelected(std::int32_t index) { m_selected = index; }

    // Scrolls the least distance that brings the item at `index` whole into view, as of the last layout's viewport;
    // nothing for an index outside the items.
    void ensureVisible(std::int32_t index);

    // The scroll offset in UI units: how far the first row's top is above the viewport's. Setting it keeps the value as
    // given until the next layout brings it into the range.
    [[nodiscard]] auto scrollOffset() const -> float { return m_bar.offset(); }
    void setScrollOffset(float offset) { m_bar.setOffset(offset); }
    // The largest scroll offset as of the last layout, in UI units; 0 while the rows fit.
    [[nodiscard]] auto maxScrollOffset() const -> float { return m_bar.maxOffset(); }

    // One row's height in UI units: the theme font's line height at its size plus `itemMargin` above and below. A
    // control that sizes a list to show a few rows (a dropdown's) sets its custom minimum size from it.
    [[nodiscard]] auto rowHeight() const -> float;
    // The rows in view as of the last layout and the current scroll offset, [first, end) item indices: the only ones
    // drawn and hit.
    [[nodiscard]] auto visibleRows() const -> std::pair<std::int32_t, std::int32_t>;
    // The item at `position` (pixels), -1 for none: outside the rows or past the last.
    [[nodiscard]] auto itemAt(math::Float2 position) const -> std::int32_t;

    // The bar, for its rectangle and whether it shows.
    [[nodiscard]] auto scrollBar() const -> const ScrollBar& { return m_bar; }

    [[nodiscard]] auto themeType() const -> std::string_view override { return "ItemList"; }
    // Up, Down, Home, End, PageUp, PageDown and Enter
    [[nodiscard]] auto keysRead() const -> InputKey override;
    // The rows' rectangle of the last layout: the panel's content rectangle less the bar
    [[nodiscard]] auto childClip() const -> Rect override { return m_rowsRect; }
    void draw(DrawList& list) const override;

protected:
    // One row high and 4 ems wide, plus the panel's content margins and the bar's width
    [[nodiscard]] auto contentMinimumSize() const -> math::Float2 override;
    void placeChildren(float scale) override;
    void pointerPressed(math::Float2 position, std::uint32_t clicks, InputModifiers modifiers, InputResponse& response) override;
    void pointerDragged(math::Float2 position, InputResponse& response) override;
    void pointerReleased(bool over, InputResponse& response) override;
    void pointerMoved(math::Float2 position) override;
    auto wheelMoved(math::Float2 steps, InputModifiers modifiers) -> bool override;
    void keyPressed(InputKey key, InputModifiers modifiers, InputResponse& response) override;

private:
    // A row's text as the last draw laid it out
    struct RowText
    {
        std::int32_t index{ 0 };
        TextLayout layout;
    };

    [[nodiscard]] auto count() const -> std::int32_t { return static_cast<std::int32_t>(m_items.size()); }
    // The `itemMargin` constant in UI units
    [[nodiscard]] auto itemMargin() const -> float;
    // How many rows fit in the viewport, at least 1
    [[nodiscard]] auto pageRows() const -> std::int32_t;
    // Selects `index` (within the items), emits ValueChanged when that changed it, and scrolls it into view
    void select(std::int32_t index, InputResponse& response);
    // The text of the rows in view, laid out again only for the rows the last draw didn't lay out
    void layOutRowTexts(std::int32_t first, std::int32_t end, float width) const;

    std::vector<std::string> m_items;
    std::int32_t m_selected{ -1 };

    ScrollBar m_bar{ Orientation::Vertical };
    // The last layout's: the pixels per UI unit, the panel's content rectangle and the rows' (less the bar), and the
    // row height in UI units
    float m_scale{ 1.0f };
    Rect m_contentRect;
    Rect m_rowsRect;
    float m_rowHeight{ 0.0f };

    // The pointer as the hooks last told it, in pixels; none before the first
    std::optional<math::Float2> m_pointer;
    // The row the last press landed on, -1 for none: a second click activates only on the same row
    std::int32_t m_pressedRow{ -1 };

    // The text layouts of the last draw's rows, by ascending item index, and the font, em size and width they were made
    // with: rows that stay in view are not laid out again
    mutable std::vector<RowText> m_rowTexts;
    mutable const Font* m_textFont{ nullptr };
    mutable float m_textFontSize{ 0.0f };
    mutable float m_textWidth{ 0.0f };
};
}
