export module aegis.ui:popup;
import std;
import aegis.math;
import :control;
import :draw_list;
import :geometry;

export namespace aegis::ui
{
// Where a popup of `size` pixels opened from `anchor` sits within `bounds` (the tree's rectangle), all in pixels: below
// the anchor with their left edges aligned; above it when it doesn't fit below; when it fits neither, on the side with
// more room (below on a tie), its height cut to that room. Horizontally it is kept inside `bounds`, and one wider than
// `bounds` takes their width.
[[nodiscard]] auto popupRect(const Rect& anchor, math::Float2 size, const Rect& bounds) -> Rect;

// A control whose subtree shows above the whole control tree while it is open, outside its parent's rectangle and
// clip (the glossary's Popup): a dropdown's list, say. It stays where its owner put it in the tree, a child or an
// internal child, so it keeps its control path and its theme lookups; only its layout, drawing and hit testing are the
// tree's own.
//
// While closed it is skipped as an invisible control is. Open or closed, its parent neither places it nor counts it in
// its own minimum size: the tree lays an open popup out as a root of its own, at popupRect of its anchor, the larger of
// its minimum size and the anchor's width by its minimum height. Its minimum size is its custom minimum size or its
// largest visible child's, and it places its children by their anchors and offsets, as a plain Control does.
//
// Open popups draw after the whole tree, in the order the tree saw them open, each cut to its own rectangle; the theme's
// `panel` is drawn behind its children. While one is open the tree takes the pointer and the keyboard as a modal tree
// does: a press outside the topmost popup closes it (and every open popup the press is outside of) and presses
// nothing, Escape closes it, and Tab cycles within it. Opening gives the focus to its first control of focus mode All;
// closing gives it back to the control that had it. An open popup closes by itself when it or an ancestor becomes
// invisible or disabled, or is removed from the tree.
//
// It starts closed, with mouse filter Stop (so a press on its empty parts presses nothing below it) and focus mode None.
class Popup : public Control
{
public:
    Popup();

    // Opens the popup below or above `anchor` (pixels, usually the opening control's rect()); the tree lays it out and
    // gives it the focus at its next handleInput or layout. An open popup moves to the new anchor. Nothing for an
    // invisible popup.
    void open(const Rect& anchor);
    // Closes the popup; the tree gives the focus back at its next handleInput or layout. Nothing for a closed one.
    void close();
    [[nodiscard]] auto isOpen() const -> bool { return m_open; }
    // The rectangle it was last opened from, in pixels.
    [[nodiscard]] auto anchor() const -> const Rect& { return m_anchor; }

    [[nodiscard]] auto themeType() const -> std::string_view override { return "Popup"; }
    void draw(DrawList& list) const override;

protected:
    [[nodiscard]] auto contentMinimumSize() const -> math::Float2 override;

private:
    friend class ControlTree;

    bool m_open{ false };
    Rect m_anchor;
    // The tree's open order, set when the tree first sees it open; 0 until then
    std::uint64_t m_order{ 0 };
};
}
