export module aegis.ui:scroll_container;
import std;
import aegis.math;
import :control;
import :draw_list;
import :geometry;
import :input;
import :scroll_bar;

export namespace aegis::ui
{
// How a ScrollContainer scrolls one axis, as Godot's ScrollContainer.ScrollMode.
enum class ScrollMode : std::uint8_t
{
    Disabled,   // No scrolling: the children are laid out to the container's size on this axis
    Auto,       // Scrolls, with a bar while the content overflows
    ShowAlways, // Scrolls, with a bar always
    ShowNever,  // Scrolls by the wheel and by following the focus, with no bar
};

// A container that shows content larger than itself through a viewport, moved by a scroll offset: by the wheel, by
// its scroll bars and by following the focus.
//
// Layout: the viewport is its rectangle less the bars that show, the vertical one down its right edge and the
// horizontal one along its bottom. Every visible child is placed at the viewport's top left, less the scroll offset,
// and gets the larger of its minimum size and the viewport's size on each axis, whatever its size flags: the usual
// content is one child, a Column say. The content's size is the largest child's minimum size, and the offset is kept
// within [0, content - viewport] at every layout, so content that shrinks pulls it back. Its own minimum size is its
// children's on a Disabled axis and nothing on one that scrolls, plus the width of a bar that shows beside it.
//
// Input: a wheel step scrolls vertically by the "ScrollBar" theme type's `scrollStep` constant, and horizontally with
// Shift held or for the wheel's x; at the end of the range the wheel is left to the controls above (a container
// around this one). A press on a bar's grabber drags it and one on its track pages by the viewport's size. The offset
// changes when the input is handled and moves the children at the next layout.
//
// It starts with mouse filter Stop (so the wheel over its empty parts reaches it), focus mode None and clipChildren
// set: its children are cut to the viewport. It draws its theme's `panel` style box behind the viewport (the default
// theme has none) and its bars over its children; the bars are no controls, so a UI document never holds them. The
// scroll offset is run-time state: no field, so a document never saves it.
class ScrollContainer : public Control
{
public:
    ScrollContainer();

    [[nodiscard]] auto horizontalScrollMode() const -> ScrollMode { return m_horizontalMode; }
    void setHorizontalScrollMode(ScrollMode mode) { m_horizontalMode = mode; }
    [[nodiscard]] auto verticalScrollMode() const -> ScrollMode { return m_verticalMode; }
    void setVerticalScrollMode(ScrollMode mode) { m_verticalMode = mode; }

    // Whether the container scrolls to a control below it that takes the focus by Tab or by a press (ensureVisible).
    // On by default. ControlTree::setFocus does not scroll: a script calls ensureVisible itself.
    [[nodiscard]] auto followFocus() const -> bool { return m_followFocus; }
    void setFollowFocus(bool follow) { m_followFocus = follow; }

    // The scroll offset in UI units: how far the content's top left is above and left of the viewport's. Setting it
    // keeps the value as given until the next layout brings it into [0, maxScrollOffset()], so one set before the
    // content is laid out holds; the children move at that layout.
    [[nodiscard]] auto scrollOffset() const -> math::Float2 { return { m_horizontal.offset(), m_vertical.offset() }; }
    void setScrollOffset(math::Float2 offset);
    // The largest scroll offset as of the last layout, in UI units: the content's size less the viewport's, 0 on an
    // axis that does not scroll or whose content fits (content less than half a pixel larger fits: no bar, no range).
    [[nodiscard]] auto maxScrollOffset() const -> math::Float2 { return { m_horizontal.maxOffset(), m_vertical.maxOffset() }; }
    // Scrolls the least distance that brings `control`, one below this container, into the viewport, from its
    // rectangle of the last layout; a control larger than the viewport is scrolled until it covers the viewport.
    // Nothing for a control that is not below this one, before the first layout, and for a control no layout has
    // placed yet (one added since the last, whose rectangle is empty): call it after the layout that places it.
    void ensureVisible(const Control& control);

    // The bars, for their rectangles and whether they show.
    [[nodiscard]] auto horizontalScrollBar() const -> const ScrollBar& { return m_horizontal; }
    [[nodiscard]] auto verticalScrollBar() const -> const ScrollBar& { return m_vertical; }

    [[nodiscard]] auto placesChildren() const -> bool override { return true; }
    [[nodiscard]] auto themeType() const -> std::string_view override { return "ScrollContainer"; }
    // The viewport of the last layout
    [[nodiscard]] auto childClip() const -> Rect override { return m_viewportRect; }
    void draw(DrawList& list) const override;
    void drawOverChildren(DrawList& list) const override;

protected:
    [[nodiscard]] auto contentMinimumSize() const -> math::Float2 override;
    void placeChildren(float scale) override;
    void pointerPressed(math::Float2 position, std::uint32_t clicks, InputModifiers modifiers, InputResponse& response) override;
    void pointerDragged(math::Float2 position, InputResponse& response) override;
    void pointerReleased(bool over, InputResponse& response) override;
    void pointerMoved(math::Float2 position) override;
    auto wheelMoved(math::Float2 steps, InputModifiers modifiers) -> bool override;
    void descendantFocused(const Control& control) override;

private:
    ScrollMode m_horizontalMode{ ScrollMode::Auto };
    ScrollMode m_verticalMode{ ScrollMode::Auto };
    bool m_followFocus{ true };

    // The bars hold the scroll offset and its range, shown or not
    ScrollBar m_horizontal{ Orientation::Horizontal };
    ScrollBar m_vertical{ Orientation::Vertical };
    // The last layout's: the viewport in pixels, the pixels per UI unit and the offset the children were placed at
    Rect m_viewportRect;
    float m_scale{ 1.0f };
    math::Float2 m_placedOffset;
};
}
