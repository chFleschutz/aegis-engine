export module aegis.ui:scroll_bar;
import std;
import aegis.math;
import :control;
import :draw_list;
import :geometry;

export namespace aegis::ui
{
// The way a scroll bar runs.
enum class Orientation : std::uint8_t
{
    Horizontal,
    Vertical,
};

// One scroll bar of a control that scrolls its content (a ScrollContainer's two, an ItemList's): a value type, not a
// control, which its owner holds as a member. It holds the scroll offset along its axis and the range it moves in,
// and does a bar's work for the owner, which
//  - at layout gives it the range (setRange) and where it shows (show, or hide for none);
//  - hands it the pointer from its own input hooks (pointerMoved, pointerPressed, pointerDragged, pointerReleased) and
//    the wheel (scrollBy);
//  - draws it over its children (draw, from Control::drawOverChildren), and keeps the children out from under it
//    (Control::childClip).
// Every bar is styled by the one theme type "ScrollBar", looked up through its owner (Control::themeStyleBox with a
// type), so a theme restyles all bars with one entry: the `scroll` style box is its track and `grabber` its grabber,
// `grabberHighlight` while the pointer is over the grabber and `grabberPressed` while it is dragged; the constant
// `scrollBarWidth` is how wide a bar is and `scrollStep` what a wheel step moves.
class ScrollBar
{
public:
    static constexpr std::string_view themeType{ "ScrollBar" };

    explicit ScrollBar(Orientation orientation) :
        m_orientation{ orientation }
    {
    }

    [[nodiscard]] auto orientation() const -> Orientation { return m_orientation; }

    // How wide a bar of `owner` is (the `scrollBarWidth` constant, 8 without one) and what a wheel step moves
    // (`scrollStep`, 48 without one), in UI units.
    [[nodiscard]] static auto width(const Control& owner) -> float;
    [[nodiscard]] static auto step(const Control& owner) -> float;

    // The scroll offset along the bar's axis, in UI units: how far the content's start is before the viewport's.
    [[nodiscard]] auto offset() const -> float { return m_offset; }
    // Sets the offset as it is given: the next setRange brings it into the range, so an offset set before the content
    // is laid out holds.
    void setOffset(float offset) { m_offset = offset; }
    // The content's and the viewport's sizes along the axis, in UI units, as setRange last gave them.
    [[nodiscard]] auto contentSize() const -> float { return m_content; }
    [[nodiscard]] auto viewportSize() const -> float { return m_viewport; }
    // The largest offset: the content's size less the viewport's, 0 for content that fits.
    [[nodiscard]] auto maxOffset() const -> float { return std::max(m_content - m_viewport, 0.0f); }
    // Sets the range and brings the offset into [0, maxOffset()].
    void setRange(float content, float viewport);
    // Moves the offset by `delta` within [0, maxOffset()]; whether that changed it (not at the end of the range).
    auto scrollBy(float delta) -> bool;

    // Shows the bar over `track` (pixels); hide takes it away, when it takes no pointer and draws nothing. Hidden at
    // first. A hidden bar keeps its offset and range.
    void show(const Rect& track);
    void hide();
    [[nodiscard]] auto shown() const -> bool { return m_shown; }
    // The bar's whole rectangle and the grabber's within it, in pixels: the grabber is as long as the track times the
    // viewport's share of the content, at least as long as the bar is wide, and sits at the offset's share of
    // maxOffset() along what is left. Meaningless while hidden.
    [[nodiscard]] auto track() const -> const Rect& { return m_track; }
    [[nodiscard]] auto grabber() const -> Rect;
    // The hit test: whether the bar is shown and `point` (pixels) is on its track.
    [[nodiscard]] auto contains(math::Float2 point) const -> bool;

    // The owner's input hooks hand these on, positions in pixels.
    //
    // The pointer is at `position` over the owner with no press held: the grabber is highlighted while it is over it.
    void pointerMoved(math::Float2 position);
    // The primary button went down at `position` on the owner; whether that was on the bar. On the grabber it starts a
    // drag; on the track it moves the offset one viewport's size towards the pointer.
    auto pointerPressed(math::Float2 position) -> bool;
    // The pointer is at `position` while the press is held: a drag moves the grabber with it, keeping where it was
    // taken. Whether the offset changed.
    auto pointerDragged(math::Float2 position) -> bool;
    // The press ended.
    void pointerReleased();
    // Whether a drag of the grabber is going on: one began and `owner` is still held down.
    [[nodiscard]] auto dragging(const Control& owner) const -> bool { return m_dragging && owner.isPressed(); }

    // Adds the track and the grabber to `list`, with `owner`'s theme; nothing while hidden.
    void draw(const Control& owner, DrawList& list) const;

private:
    // The index of the bar's axis in a Float2
    [[nodiscard]] auto axis() const -> std::size_t { return m_orientation == Orientation::Horizontal ? 0 : 1; }

    Orientation m_orientation;
    float m_offset{ 0.0f };
    float m_content{ 0.0f };
    float m_viewport{ 0.0f };
    bool m_shown{ false };
    Rect m_track;
    // The pointer as the owner last told it, in pixels; none before the first
    std::optional<math::Float2> m_pointer;
    bool m_dragging{ false };
    // Where the pointer took the grabber, in pixels from the grabber's start, and where it was at the last press or
    // drag, both along the axis
    float m_grabOffset{ 0.0f };
    float m_dragPosition{ 0.0f };
};
}
