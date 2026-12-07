export module aegis.ui:control;
import std;
import aegis.assets.data;
import aegis.math;
import :draw_list;
import :font;
import :geometry;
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

    // Whether the control's own drawing and its subtree's are cut to its rectangle. Off by default, containers too.
    [[nodiscard]] auto clipChildren() const -> bool { return m_clipChildren; }
    void setClipChildren(bool clip) { m_clipChildren = clip; }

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
    // The state whose properties the control draws with; normal until input sets others.
    [[nodiscard]] virtual auto themeState() const -> ControlState { return ControlState::Normal; }

    // A theme property of the control in `state` (its themeState() without one). It is looked up, by name, in:
    //  1. its themeOverrides();
    //  2. the theme of the control or, failing that, of its nearest ancestor with a ready one: in the entry of its theme
    //     variation, then of each base it falls back to, then of its control type (themeType());
    //  3. the same entries in the tree's default theme (ControlTree::defaultTheme()).
    // Each entry is asked for `state`, then for the normal state, before the next. None when no entry has it.
    [[nodiscard]] auto themeColor(std::string_view name) const -> std::optional<math::Float4> { return themeColor(name, themeState()); }
    [[nodiscard]] auto themeColor(std::string_view name, ControlState state) const -> std::optional<math::Float4>;
    [[nodiscard]] auto themeConstant(std::string_view name) const -> std::optional<float> { return themeConstant(name, themeState()); }
    [[nodiscard]] auto themeConstant(std::string_view name, ControlState state) const -> std::optional<float>;
    // Null for none; the pointer stays valid until the theme it is in changes.
    [[nodiscard]] auto themeStyleBox(std::string_view name) const -> const StyleBox* { return themeStyleBox(name, themeState()); }
    [[nodiscard]] auto themeStyleBox(std::string_view name, ControlState state) const -> const StyleBox*;
    // The font, found as above. One that is not ready yet gives the default theme's font, which is empty when
    // ControlTree::defaultFont() could not be read.
    [[nodiscard]] auto themeFont() const -> assets::AssetRef<Font> { return themeFont(themeState()); }
    [[nodiscard]] auto themeFont(ControlState state) const -> assets::AssetRef<Font>;
    // The em size in UI units, found as above; 16 when no theme has one.
    [[nodiscard]] auto themeFontSize() const -> float { return themeFontSize(themeState()); }
    [[nodiscard]] auto themeFontSize(ControlState state) const -> float;

    // Adds what the control itself shows to `list`, in pixels within rect(); ControlTree::draw calls it after layout, in
    // tree order, a parent before its children. A plain Control draws nothing.
    virtual void draw(DrawList& list) const { static_cast<void>(list); }

    // The control's rectangle in pixels, as the last layout left it, for drawing and hit testing.
    [[nodiscard]] auto rect() const -> const Rect& { return m_rect; }
    // The control's minimum size in UI units, as the last layout computed it: the larger of the custom minimum size
    // and the content's (for a container, what its children need).
    [[nodiscard]] auto minimumSize() const -> math::Float2 { return m_minimumSize; }

    [[nodiscard]] auto parent() const -> Control* { return m_parent; }
    [[nodiscard]] auto children() const -> std::span<const std::unique_ptr<Control>> { return m_children; }

    // Appends `child`, which the control then owns, and returns it.
    template<std::derived_from<Control> T>
    auto addChild(std::unique_ptr<T> child) -> T&
    {
        T& added = *child;
        insertChild(m_children.size(), std::move(child));
        return added;
    }

    // Creates a T from `args` and appends it.
    template<std::derived_from<Control> T, class... Args>
    auto emplaceChild(Args&&... args) -> T&
    {
        return addChild(std::make_unique<T>(std::forward<Args>(args)...));
    }

    // Takes `child` out of the control and hands it over; null when it is not a child of this one.
    auto removeChild(const Control& child) -> std::unique_ptr<Control>;

protected:
    // The minimum size of the control's own content in UI units: zero by default. A container returns what its
    // visible children need, from their minimumSize() (computed before their parent's).
    [[nodiscard]] virtual auto contentMinimumSize() const -> math::Float2 { return {}; }

    // Gives each visible child its rectangle in pixels, within rect(); `scale` is pixels per UI unit. The default
    // places each by its anchors and offsets, grown to its minimum size towards the right and the bottom. A container
    // overrides it to place its children itself.
    virtual void placeChildren(float scale);

    // Sets `child`'s rectangle to `rect`, for placeChildren.
    static void setChildRect(Control& child, const Rect& rect) { child.m_rect = rect; }
    // Places `child` in `slot` (pixels) by its size flags: on each axis it fills the slot or keeps its minimum size at
    // the slot's start, center or end. What containers use.
    static void fitChild(Control& child, const Rect& slot, float scale);

private:
    friend class ControlTree;

    void insertChild(std::size_t index, std::unique_ptr<Control> child);
    // The minimum sizes of the visible subtree, children first.
    void updateMinimumSizes();
    // Places the visible subtree below the control, whose own rectangle is set.
    void layoutChildren(float scale);

    std::string m_name;
    ControlId m_id;
    bool m_visible{ true };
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

    Control* m_parent{ nullptr };
    std::vector<std::unique_ptr<Control>> m_children;
};
}
