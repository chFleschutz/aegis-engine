export module aegis.ui:option_button;
import std;
import aegis.math;
import :control;
import :draw_list;
import :input;
import :interactive;
import :item_list;
import :popup;
import :text_layout;

export namespace aegis::ui
{
// A dropdown choosing one of a few named options (Godot's OptionButton): a button showing the selected item, which
// opens a list of all of them below itself (above, when it doesn't fit below).
//
// Opening: activating it opens its popup (a press, with its action mode Press, the default; Enter or Space). The popup
// and its ItemList are internal children: a UI document holds only the OptionButton's fields, and the list's events
// reach the OptionButton alone. The popup is at least as wide as the button and shows at most the `maxVisibleItems`
// constant's rows, scrolling past them; the list shows the selected item selected and in view, and takes the focus.
// With no items it opens nothing.
//
// Picking: a press on an item, or Enter in the list, picks it: it becomes the selected item, ValueChanged is emitted
// with its index if that changed, and the popup closes, the focus going back to the button. Pressing the button,
// dragging into the list and releasing over an item picks that item; a release anywhere else (on the button, outside
// the list) leaves the popup open for a second click. Escape and a press outside close it with no change.
//
// While closed and focused, Up and Down select the item before or after the selected one, emitting ValueChanged.
//
// It draws as a Button (its state's box, `focus` on top), its text aligned to the start and cut with "…" before an
// arrow at its end: U+25BC at 0.6 of its font size, in its font and `fontColor`, inset by the `normal` box's right
// content margin. Its theme type chain is {OptionButton, Button}, so a theme's Button entry styles it where its
// OptionButton entry is silent.
class OptionButton : public BaseButton
{
public:
    OptionButton();

    // The items, one line of UTF-8 each.
    [[nodiscard]] auto items() const -> std::span<const std::string>;
    void setItems(std::vector<std::string> items);
    // The items as the `items` field holds them, as ItemList's: one per line, '\n' between them; an empty line is an
    // empty item, and a '\n' at the very end adds none.
    [[nodiscard]] auto itemsText() const -> std::string;
    void setItemsText(std::string_view text);

    // The selected item's index, -1 for none: the item the button shows. Setting it emits nothing; an index past the
    // items (or below -1) becomes -1 at the next layout.
    [[nodiscard]] auto selected() const -> std::int32_t { return m_selected; }
    void setSelected(std::int32_t index);

    // The popup and its list, for their rectangles and state.
    [[nodiscard]] auto popup() const -> const Popup& { return *m_popup; }
    [[nodiscard]] auto list() const -> const ItemList& { return *m_list; }

    [[nodiscard]] auto themeType() const -> std::string_view override { return "OptionButton"; }
    // {themeType(), Button}: {OptionButton, Button}, or a derived class's own type then Button
    [[nodiscard]] auto themeTypes() const -> std::span<const std::string_view> override;
    // Up, Down, Enter and Space
    [[nodiscard]] auto keysRead() const -> InputKey override;
    void draw(DrawList& list) const override;

protected:
    // The arrow and one line of text high, inside the `normal` box's content margins: no item's text, which is cut to
    // the width the button gets
    [[nodiscard]] auto contentMinimumSize() const -> math::Float2 override;
    // Makes a selection past the items none
    void placeChildren(float scale) override;
    void pointerPressed(math::Float2 position, std::uint32_t clicks, InputModifiers modifiers, InputResponse& response) override;
    void pointerDragged(math::Float2 position, InputResponse& response) override;
    void pointerReleased(bool over, InputResponse& response) override;
    void keyPressed(InputKey key, InputModifiers modifiers, InputResponse& response) override;
    void internalEvent(const ControlEvent& event, InputResponse& response) override;
    // Opens the popup, or closes an open one
    void activate(InputResponse& response) override;

private:
    [[nodiscard]] auto count() const -> std::int32_t;
    // Shows the selected item's text, none for a selection outside the items
    void updateText();
    // Selects `index`, emits ValueChanged when that changed it, and closes the popup
    void pick(std::int32_t index, InputResponse& response);
    // The arrow laid out at the theme's font and size; null without a font
    [[nodiscard]] auto arrow() const -> const TextLayout*;

    Popup* m_popup{ nullptr };
    ItemList* m_list{ nullptr };
    std::int32_t m_selected{ -1 };

    // The press that opened the popup, while it is held: where it began, where the pointer was last, and whether it
    // was dragged into the list since
    bool m_openingPress{ false };
    math::Float2 m_pressPosition;
    math::Float2 m_pointer;
    bool m_draggedIntoList{ false };

    mutable TextLayoutCache m_arrowText;
    // What themeTypes() points at
    mutable std::array<std::string_view, 2> m_themeTypes;
};
}
