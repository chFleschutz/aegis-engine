export module aegis.ui:control;
import std;
import aegis.assets.data;
import aegis.math;
import :draw_list;
import :font;
import :geometry;
import :input;
import :theme;

export namespace aegis::ui
{
class ControlTree;

// A control's identity within its UI document (the glossary's Control ID): a 64-bit value that survives renames and
// moves. Zero means none: a control created in code has none until it is given one, and one loaded from a document
// never has zero.
struct ControlId
{
    std::uint64_t value{ 0 };

    [[nodiscard]] constexpr auto isValid() const -> bool { return value != 0; }
    friend constexpr auto operator==(ControlId, ControlId) -> bool = default;
    friend constexpr auto operator<=>(ControlId, ControlId) = default;
};

// What a control event says happened.
enum class ControlEventKind : std::uint8_t
{
    Pressed,       // A Button was pressed
    ValueChanged,  // A CheckBox was toggled, a Slider moved or an ItemList selected an item
    Cancel,        // Escape, for the tree's root, while the tree is modal
    TextChanged,   // A text field's text was edited
    TextSubmitted, // A text field's text was confirmed
    ItemActivated, // An item of a list was activated
};

// Something a control did in response to input, for the game (the glossary's Control event): what
// ControlTree::handleInput returns.
struct ControlEvent
{
    ControlId control;
    ControlEventKind kind{ ControlEventKind::Pressed };
    // ValueChanged: the new value, a Slider's, 1 for a checked CheckBox and 0 for an unchecked one, or the index an
    // ItemList selected. ItemActivated: the item's index. 0 otherwise.
    float value{ 0.0f };
    // TextChanged and TextSubmitted: the control's text, UTF-8. Empty otherwise.
    std::string text;
    friend constexpr auto operator==(const ControlEvent&, const ControlEvent&) -> bool = default;
};

// What the controls answer one frame's input with: every input hook ControlTree::handleInput calls adds to the same
// one.
struct InputResponse
{
    // The control events the input caused, in the order it happened (see Control::emit).
    std::vector<ControlEvent> events;
    // Text a control hands to the clipboard (Copy, Cut); the last one set in a frame is the host's to write.
    std::optional<std::string> clipboard;
};

// The usual anchors, for Control::setAnchors. A preset sets the anchors only; the offsets stay.
enum class AnchorPreset : std::uint8_t
{
    TopLeft,     // All four at the top left corner
    TopRight,    // All four at the top right corner
    BottomLeft,  // All four at the bottom left corner
    BottomRight, // All four at the bottom right corner
    Center,      // All four at the center
    TopWide,     // Across the top edge
    BottomWide,  // Across the bottom edge
    LeftWide,    // Down the left edge
    RightWide,   // Down the right edge
    FullRect,    // The parent's whole rectangle
};

// The anchors of `preset`, as Control::setAnchors sets them.
[[nodiscard]] auto presetAnchors(AnchorPreset preset) -> Sides;

// How a container places a child on one axis, within the space it gives the child there.
enum class SizeAlign : std::uint8_t
{
    Fill,   // Takes all of the space
    Start,  // Keeps its minimum size at the start (left or top)
    Center, // Keeps its minimum size in the middle
    End,    // Keeps its minimum size at the end (right or bottom)
};

// A child's size flags on one axis, which only a container reads.
struct SizeFlags
{
    SizeAlign align{ SizeAlign::Fill };
    // Along a Row's or Column's axis: the child takes a share of the space left after every child's minimum size, by
    // its stretch ratio. In a Grid: its column or row shares the space left.
    bool expand{ false };
    friend constexpr auto operator==(const SizeFlags&, const SizeFlags&) -> bool = default;
};

// One element of the UI: a name, a rectangle and ordered children it owns. A plain Control places its children by
// their anchors and offsets; a container (Row, Column, Grid, Margin, Center) overrides how it places them, and their
// anchors and offsets are then ignored. Sizes and offsets are in UI units, which the control tree's scale mode turns
// into pixels; the rectangle layout gives each control is in pixels.
class Control
{
public:
    Control() = default;
    Control(const Control&) = delete;
    Control& operator=(const Control&) = delete;
    virtual ~Control() = default;

    [[nodiscard]] auto name() const -> const std::string& { return m_name; }
    void setName(std::string name) { m_name = std::move(name); }

    [[nodiscard]] auto id() const -> ControlId { return m_id; }
    void setId(ControlId id) { m_id = id; }

    // An invisible control and its subtree take no space and are skipped by layout, keeping their last rectangles.
    [[nodiscard]] auto visible() const -> bool { return m_visible; }
    void setVisible(bool visible) { m_visible = visible; }

    // A disabled control takes no input: no hover, press or focus. It draws in its theme's disabled state, and it is
    // still a hit target when its mouse filter is Stop.
    [[nodiscard]] auto disabled() const -> bool { return m_disabled; }
    void setDisabled(bool disabled) { m_disabled = disabled; }

    // Whether the control takes the pointer over its rectangle. Ignore by default, so a HUD never takes the pointer from
    // the game; Button, CheckBox, Slider and ScrollContainer start with Stop.
    [[nodiscard]] auto mouseFilter() const -> MouseFilter { return m_mouseFilter; }
    void setMouseFilter(MouseFilter filter) { m_mouseFilter = filter; }

    // What gives the control the focus: a click, Tab, or nothing. None by default; Button, CheckBox and Slider start
    // with All.
    [[nodiscard]] auto focusMode() const -> FocusMode { return m_focusMode; }
    void setFocusMode(FocusMode mode) { m_focusMode = mode; }

    // Whether the control places its children itself (a container), so their anchors and offsets are ignored: a rule
    // of its control type. No by default; Row, Column, Grid, Margin and Center say yes.
    [[nodiscard]] virtual auto placesChildren() const -> bool { return false; }

    // The keys the control reacts to while it has the focus: the ones keyPressed gets, and the ones the tree then
    // keeps from the game (InputResult::keysConsumed). Tab and Escape are the tree's and never among them. None by
    // default; a BaseButton reads Enter and Space, a Slider Left and Right.
    [[nodiscard]] virtual auto keysRead() const -> InputKey { return InputKey::None; }
    // Whether the control takes typed text while it has the focus (a text field): it then gets textEntered and
    // pasted, and every key is the UI's (InputResult::textFocus). No by default.
    [[nodiscard]] virtual auto takesText() const -> bool { return false; }

    // The input state ControlTree::handleInput left: the pointer is over the control (the topmost hit target, or the
    // one held down); the primary button went down on it and is held, wherever the pointer is now; it has the focus.
    // A control loses all three when it becomes invisible or disabled, or is removed.
    [[nodiscard]] auto isHovered() const -> bool { return m_hovered; }
    [[nodiscard]] auto isPressed() const -> bool { return m_pressed; }
    [[nodiscard]] auto hasFocus() const -> bool { return m_focused; }

    // Where the control's edges sit as fractions of its parent's rectangle: 0 is the parent's left or top edge, 1 its
    // right or bottom edge. The default is the top left corner.
    [[nodiscard]] auto anchors() const -> const Sides& { return m_anchors; }
    void setAnchors(const Sides& anchors) { m_anchors = anchors; }
    void setAnchors(AnchorPreset preset);

    // What layout adds to each anchored edge, in UI units: a right offset of -10 puts the right edge 10 units left
    // of its anchor.
    [[nodiscard]] auto offsets() const -> const Sides& { return m_offsets; }
    void setOffsets(const Sides& offsets) { m_offsets = offsets; }

    // A minimum size set on the control, in UI units; its minimum size is the larger of this and its content's.
    [[nodiscard]] auto customMinimumSize() const -> math::Float2 { return m_customMinimumSize; }
    void setCustomMinimumSize(math::Float2 size) { m_customMinimumSize = size; }

    // How a container places the control, per axis.
    [[nodiscard]] auto horizontalSizeFlags() const -> const SizeFlags& { return m_horizontal; }
    void setHorizontalSizeFlags(const SizeFlags& flags) { m_horizontal = flags; }
    [[nodiscard]] auto verticalSizeFlags() const -> const SizeFlags& { return m_vertical; }
    void setVerticalSizeFlags(const SizeFlags& flags) { m_vertical = flags; }

    // The control's share of a Row's or Column's space left, against its siblings' that expand too.
    [[nodiscard]] auto stretchRatio() const -> float { return m_stretchRatio; }
    void setStretchRatio(float ratio) { m_stretchRatio = ratio; }

    // Whether the control's own drawing and its subtree's are cut to its rectangle. Off by default, containers too; a
    // ScrollContainer starts with it on.
    [[nodiscard]] auto clipChildren() const -> bool { return m_clipChildren; }
    void setClipChildren(bool clip) { m_clipChildren = clip; }
    // The rectangle the children are cut to while clipChildren() is set, in pixels, for drawing and for hit testing:
    // rect() by default. A control that keeps a part of its rectangle to itself returns less (a ScrollContainer its
    // viewport, beside its scroll bars): its own draw stays cut to rect(), and a press inside rect() but outside this
    // rectangle hits the control itself, never a child.
    [[nodiscard]] virtual auto childClip() const -> Rect { return m_rect; }

    // The theme the control and its subtree look properties up in before the tree's default theme; none by default. The
    // canvas's host loads it: a theme that is not ready yet is passed over, as if there were none.
    [[nodiscard]] auto theme() const -> const assets::AssetRef<Theme>& { return m_theme; }
    void setTheme(assets::AssetRef<Theme> theme) { m_theme = std::move(theme); }

    // The theme variation the control picks ("TitleLabel"): looked up before its control type. Empty for none.
    [[nodiscard]] auto themeVariation() const -> const std::string& { return m_themeVariation; }
    void setThemeVariation(std::string variation) { m_themeVariation = std::move(variation); }

    // Properties set on this control alone, looked up before any theme.
    [[nodiscard]] auto themeOverrides() const -> const ThemeStates& { return m_themeOverrides; }
    [[nodiscard]] auto themeOverrides() -> ThemeStates& { return m_themeOverrides; }

    // The control type a theme styles it as ("Label"); a control class of a game's overrides it with its own.
    [[nodiscard]] virtual auto themeType() const -> std::string_view { return "Control"; }
    // The control's theme type chain: the theme types its lookups search after its theme variation, nearest first.
    // {themeType()} by default; a control that takes another type's style for what its own entry leaves out returns
    // more (an OptionButton's is {OptionButton, Button}). It is declared in code, never in a theme file, so a theme
    // that restyles Button restyles the controls that fall back to it.
    [[nodiscard]] virtual auto themeTypes() const -> std::span<const std::string_view>;
    // The state whose properties the control draws with, from its input state: disabled, else pressed while it is held
    // down with the pointer over it, else hover, else focused, else normal.
    [[nodiscard]] virtual auto themeState() const -> ControlState;

    // A theme property of the control in `state` (its themeState() without one). It is looked up, by name, in:
    //  1. its themeOverrides();
    //  2. the theme of the control or, failing that, of its nearest ancestor with a ready one: in the entry of its theme
    //     variation, then of each base it falls back to until one is a type of its theme type chain, then of each type
    //     of that chain in turn (themeTypes());
    //  3. the same entries in the tree's default theme (ControlTree::defaultTheme()).
    // Each entry is asked for `state`, then for the normal state, before the next. None when no entry has it. A theme is
    // searched through the whole chain before the next theme: a game theme's Button entry styles an OptionButton before
    // the default theme's OptionButton entry does.
    //
    // With a `type` that is not empty, the lookup is of that theme type instead of the control's own, for a part that
    // is no control (a scroll bar is styled as "ScrollBar", whichever control it is on): the control's overrides, then
    // the entry named `type` alone, in the same nearest theme and then in the default theme. The control's theme
    // variation and control type are not asked.
    [[nodiscard]] auto themeColor(std::string_view name) const -> std::optional<math::Float4> { return themeColor(name, themeState()); }
    [[nodiscard]] auto themeColor(std::string_view name, ControlState state, std::string_view type = {}) const -> std::optional<math::Float4>;
    [[nodiscard]] auto themeConstant(std::string_view name) const -> std::optional<float> { return themeConstant(name, themeState()); }
    [[nodiscard]] auto themeConstant(std::string_view name, ControlState state, std::string_view type = {}) const -> std::optional<float>;
    // Null for none; the pointer stays valid until the theme it is in changes.
    [[nodiscard]] auto themeStyleBox(std::string_view name) const -> const StyleBox* { return themeStyleBox(name, themeState()); }
    [[nodiscard]] auto themeStyleBox(std::string_view name, ControlState state, std::string_view type = {}) const -> const StyleBox*;
    // The font, found as above. One that is not ready yet gives the default theme's font, which is empty until the
    // host gives one (ControlTree::setDefaultFont).
    [[nodiscard]] auto themeFont() const -> assets::AssetRef<Font> { return themeFont(themeState()); }
    [[nodiscard]] auto themeFont(ControlState state, std::string_view type = {}) const -> assets::AssetRef<Font>;
    // The em size in UI units, found as above; 16 when no theme has one.
    [[nodiscard]] auto themeFontSize() const -> float { return themeFontSize(themeState()); }
    [[nodiscard]] auto themeFontSize(ControlState state, std::string_view type = {}) const -> float;

    // Adds what the control itself shows to `list`, in pixels within rect(); ControlTree::draw calls it after layout, in
    // tree order, a parent before its children. A plain Control draws nothing.
    virtual void draw(DrawList& list) const { static_cast<void>(list); }
    // Adds what the control shows over its children to `list`: ControlTree::draw calls it after the control's subtree,
    // outside the children's clip (childClip()) and, while clipChildren() is set, cut to rect() as draw is. Nothing by
    // default.
    virtual void drawOverChildren(DrawList& list) const { static_cast<void>(list); }

    // The control's rectangle in pixels, as the last layout left it, for drawing and hit testing.
    [[nodiscard]] auto rect() const -> const Rect& { return m_rect; }
    // The control's minimum size in UI units, as the last layout computed it: the larger of the custom minimum size
    // and the content's (for a container, what its children need).
    [[nodiscard]] auto minimumSize() const -> math::Float2 { return m_minimumSize; }

    // The control's parent: the control whose child or internal child it is; null for a root.
    [[nodiscard]] auto parent() const -> Control* { return m_parent; }
    // The control's children: what its UI document saves, control paths and ControlTree::find walk, and the editor
    // lists. Its internal children are not among them.
    [[nodiscard]] auto children() const -> std::span<const std::unique_ptr<Control>> { return m_children; }

    // The children the control owns as a part of itself (the glossary's Internal child): layout, drawing, input and
    // focus treat them as its children, drawn after the others, but children() does not list them, so a UI document
    // never saves them and they have no control path. A control that is one, or below one, emits its control events to
    // the internal child's owner (internalEvent), never to InputResult.
    [[nodiscard]] auto internalChildren() const -> std::span<const std::unique_ptr<Control>> { return m_internalChildren; }
    // Whether the control is an internal child of its parent.
    [[nodiscard]] auto isInternal() const -> bool { return m_internal; }

    // Calls `visit` with each child and then each internal child, in draw order: the walk of the tree's own passes.
    template<class Visit>
    void forEachChild(Visit&& visit) const
    {
        for (const auto& child : m_children)
            visit(*child);
        for (const auto& child : m_internalChildren)
            visit(*child);
    }

    // The children the control places (placeChildren) and sizes itself by (contentMinimumSize): the visible children
    // and then the visible internal children, without popups, which the tree lays out itself.
    [[nodiscard]] auto placedChildren() const -> std::vector<Control*>;

    // Appends `child` as an internal child, which the control then owns, and returns it.
    template<std::derived_from<Control> T>
    auto addInternalChild(std::unique_ptr<T> child) -> T&
    {
        T& added = *child;
        Control& control = added;
        control.m_parent = this;
        control.m_internal = true;
        m_internalChildren.push_back(std::move(child));
        return added;
    }

    // Appends `child`, which the control then owns, and returns it.
    template<std::derived_from<Control> T>
    auto addChild(std::unique_ptr<T> child) -> T&
    {
        return insertChild(m_children.size(), std::move(child));
    }

    // Inserts `child` before the child at `index`, or appends it for an index past the end, and returns it; the
    // control then owns it.
    template<std::derived_from<Control> T>
    auto insertChild(std::size_t index, std::unique_ptr<T> child) -> T&
    {
        T& inserted = *child;
        static_cast<Control&>(inserted).m_parent = this;
        static_cast<Control&>(inserted).m_internal = false;
        m_children.insert(m_children.begin() + static_cast<std::ptrdiff_t>(std::min(index, m_children.size())), std::move(child));
        return inserted;
    }

    // Creates a T from `args` and appends it.
    template<std::derived_from<Control> T, class... Args>
    auto emplaceChild(Args&&... args) -> T&
    {
        return addChild(std::make_unique<T>(std::forward<Args>(args)...));
    }

    // Takes `child` out of the control and hands it over; null when it is not a child of this one. The child and its
    // subtree lose their hover, press and focus, and the popups among them close.
    auto removeChild(const Control& child) -> std::unique_ptr<Control>;

protected:
    // The minimum size of the control's own content in UI units: zero by default. A container returns what its
    // visible children need, from their minimumSize() (computed before their parent's).
    [[nodiscard]] virtual auto contentMinimumSize() const -> math::Float2 { return {}; }

    // Gives each of placedChildren() its rectangle in pixels, within rect(); `scale` is pixels per UI unit. The default
    // places each by its anchors and offsets, grown to its minimum size towards the right and the bottom. A container
    // overrides it to place its children itself, and overrides placesChildren() to say so; a control that only adds to
    // the default (a hook that calls it) does not.
    virtual void placeChildren(float scale);

    // What ControlTree::handleInput calls on an enabled control, which adds the control events the input causes to
    // `response` (see emit) and sets its clipboard text to hand one to the host. Positions are in pixels, the space of
    // rect(). The defaults do nothing.
    //
    // The primary button went down over the control, the topmost hit target. `clicks` is 1, or 2 for a double click, 3
    // for a triple click and so on: a press counts on from the last one when that was on this control, at most 0.4
    // seconds earlier (InputFrame::time) and at most 4 pixels away. `modifiers` are the modifier keys held then.
    virtual void pointerPressed(math::Float2 position, std::uint32_t clicks, InputModifiers modifiers, InputResponse& response);
    // The pointer is at `position` while the press that began on the control is held: every frame until it ends, the
    // first and the last included, wherever the pointer is.
    virtual void pointerDragged(math::Float2 position, InputResponse& response);
    // The primary button went up, ending the press; `over` says whether the pointer is over the control. A press that
    // ends otherwise (the cursor leaves the tree, the control becomes invisible or disabled) calls nothing.
    virtual void pointerReleased(bool over, InputResponse& response);
    // The pointer is at `position` over the control, the hovered one, with no press held: every such frame, whether
    // the pointer moved or not.
    virtual void pointerMoved(math::Float2 position);
    // The wheel turned by `steps` (InputFrame::wheel) with the cursor over the control or over a control below it in
    // the tree; whether the control scrolled. The hit target under the cursor is asked first, then each of its
    // ancestors until one says yes; a disabled one is passed over. `modifiers` are the modifier keys held then.
    virtual auto wheelMoved(math::Float2 steps, InputModifiers modifiers) -> bool;
    // `key`, one of keysRead(), went down while the control has the focus, with `modifiers` held.
    virtual void keyPressed(InputKey key, InputModifiers modifiers, InputResponse& response);
    // `text` (UTF-8, never empty) was typed while the control has the focus and takesText().
    virtual void textEntered(std::string_view text, InputResponse& response);
    // `text` (UTF-8, never empty) was pasted from the clipboard while the control has the focus and takesText().
    virtual void pasted(std::string_view text, InputResponse& response);
    // The focus moved to `control`, one below this control, by Tab or by a press: each of its ancestors is told, from
    // the nearest outwards, disabled ones too (a ScrollContainer then scrolls it into view). ControlTree::setFocus
    // tells no one.
    virtual void descendantFocused(const Control& control);
    // `event`, which an internal child of this control or a control below one emitted, for this control alone: it
    // never reaches InputResult, so the control answers it, by emitting an event of its own say (an OptionButton picks
    // the item its list activated). Nothing by default, which drops it.
    virtual void internalEvent(const ControlEvent& event, InputResponse& response);

    // Adds an event of `kind` from this control to `response`, with `value` or, for the text kinds, `text`. From an
    // internal child or a control below one, the event goes to the internal child's owner (internalEvent) instead.
    void emit(InputResponse& response, ControlEventKind kind, float value = 0.0f) const;
    void emit(InputResponse& response, ControlEventKind kind, std::string text) const;

    // Sets `child`'s rectangle to `rect`, for placeChildren.
    static void setChildRect(Control& child, const Rect& rect) { child.m_rect = rect; }
    // Places `child` in `slot` (pixels) by its size flags: on each axis it fills the slot or keeps its minimum size at
    // the slot's start, center or end. What containers use.
    static void fitChild(Control& child, const Rect& slot, float scale);

private:
    friend class ControlTree;
    friend class InputWalk;
    friend class Popup;

    // Whether the tree's passes walk the control: it is visible, and no closed popup
    [[nodiscard]] auto shown() const -> bool;
    // Whether the control is an open popup, which the tree lays out, draws and hit-tests on its own
    [[nodiscard]] auto isOpenPopup() const -> bool;
    // Adds `event` to `response`, or hands it to the owner of the internal child it comes from
    void deliver(ControlEvent event, InputResponse& response) const;

    // Takes `child` out, keeping its input state; null when it is not a child of this one
    auto detachChild(const Control& child) -> std::unique_ptr<Control>;
    // Clears the hover, press and focus of the control and its subtree
    void clearInputState();
    // The minimum sizes of the visible subtree, children first; whether any of them changed.
    auto updateMinimumSizes() -> bool;
    // Places the visible subtree below the control, whose own rectangle is set.
    void layoutChildren(float scale);

    std::string m_name;
    ControlId m_id;
    bool m_visible{ true };
    bool m_disabled{ false };
    MouseFilter m_mouseFilter{ MouseFilter::Ignore };
    FocusMode m_focusMode{ FocusMode::None };
    Sides m_anchors;
    Sides m_offsets;
    math::Float2 m_customMinimumSize;
    SizeFlags m_horizontal;
    SizeFlags m_vertical;
    float m_stretchRatio{ 1.0f };
    bool m_clipChildren{ false };
    assets::AssetRef<Theme> m_theme;
    std::string m_themeVariation;
    ThemeStates m_themeOverrides;

    Rect m_rect;
    math::Float2 m_minimumSize;

    bool m_hovered{ false };
    bool m_pressed{ false };
    bool m_focused{ false };

    Control* m_parent{ nullptr };
    std::vector<std::unique_ptr<Control>> m_children;
    std::vector<std::unique_ptr<Control>> m_internalChildren;
    // themeType(), which the default themeTypes() points at
    mutable std::string_view m_ownThemeType;
    bool m_internal{ false }; // An internal child of its parent
    bool m_popup{ false };    // A Popup, which sets it
};
}
