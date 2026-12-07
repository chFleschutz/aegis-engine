export module aegis.ui:control_tree;
import std;
import aegis.math;
import :control;
import :draw_list;
import :error;
import :font;
import :theme;

export namespace aegis::ui
{
// How a control tree turns UI units into pixels (the glossary's Scale mode).
enum class ScaleMode : std::uint8_t
{
    // A game's: the UI is authored at a reference size and scaled with the window, keeping its proportions.
    ReferenceResolution,
    // The editor's: the display's content scale (its DPI scale) is the factor.
    Dpi,
};

// A control tree's scale mode and what it needs.
struct ScaleSettings
{
    ScaleMode mode{ ScaleMode::ReferenceResolution };
    // ReferenceResolution: the size in UI units the UI is authored at.
    math::Float2 referenceSize{ 1920.0f, 1080.0f };
    // ReferenceResolution: which side the factor follows, from 0 (the width) to 1 (the height); between them it blends
    // the two logarithmically, so a window twice as wide and half as tall keeps a factor of 1 at 0.5.
    float match{ 0.0f };
};

// The pixels per UI unit for `settings` at a target of `targetSize` pixels on a display of content scale
// `contentScale`. ReferenceResolution blends log2(target width / reference width) and log2(target height / reference
// height) by `match` and raises 2 to the result, as Unity's CanvasScaler does; a reference or target with a side at or
// below zero gives 1. Dpi gives `contentScale`, or 1 when it is not positive.
[[nodiscard]] auto scaleFactor(const ScaleSettings& settings, math::Float2 targetSize, float contentScale) -> float;

// Owns a root control and the tree below it, and lays them out. The root takes the whole target; its children are
// placed by its anchors-and-offsets layout or, below a container, by the container. The root is a plain Control
// unless the tree is given one of another type (a UI document's root, say).
class ControlTree
{
public:
    ControlTree() :
        ControlTree(ScaleSettings{})
    {
    }
    explicit ControlTree(const ScaleSettings& settings) :
        ControlTree(std::make_unique<Control>(), settings)
    {
    }
    // Takes `root`, which must not be null and must have no parent, as the root control.
    explicit ControlTree(std::unique_ptr<Control> root, const ScaleSettings& settings = {});

    [[nodiscard]] auto root() -> Control& { return *m_root; }
    [[nodiscard]] auto root() const -> const Control& { return *m_root; }

    // The control with the control ID `id`, the root's included; null for none or an invalid ID. With an ID used twice
    // (controls created in code), the first in depth-first order.
    [[nodiscard]] auto find(ControlId id) -> Control*;
    [[nodiscard]] auto find(ControlId id) const -> const Control*;

    // The control at the control path `path`: the names of the controls from one of the root's children down, joined
    // by '/' ("Hud/Score"), without the root's own name. An empty path is the root. Null when a name is missing, or for
    // an empty name in the path ("Hud//Score"). With a name used twice among siblings (controls created in code), the
    // first.
    [[nodiscard]] auto find(std::string_view path) -> Control*;
    [[nodiscard]] auto find(std::string_view path) const -> const Control*;

    // The control at `path` if it is a T (or derived from one); null for none or another type.
    template<std::derived_from<Control> T>
    [[nodiscard]] auto find(std::string_view path) -> T*
    {
        return dynamic_cast<T*>(find(path));
    }
    template<std::derived_from<Control> T>
    [[nodiscard]] auto find(std::string_view path) const -> const T*
    {
        return dynamic_cast<const T*>(find(path));
    }

    [[nodiscard]] auto scaleSettings() const -> const ScaleSettings& { return m_settings; }
    void setScaleSettings(const ScaleSettings& settings) { m_settings = settings; }

    // The default theme's font: the engine content's Inter (fonts/Inter-Regular.ttf), read through
    // aegis.paths the first time it is asked for and shared by every tree. Null, with a warning logged once, when it
    // can't be read. Only the main thread uses it, as its atlas grows when text asks for a new glyph.
    [[nodiscard]] static auto defaultFont() -> const std::shared_ptr<Font>&;

    // The theme every control falls back to after its own overrides and its ancestors' themes: makeDefaultTheme(),
    // built the first time it is asked for and shared by every tree. Only the main thread uses it.
    [[nodiscard]] static auto defaultTheme() -> const Theme&;

    // The pixels per UI unit of the last layout; 1 before the first.
    [[nodiscard]] auto scale() const -> float { return m_scale; }

    // Lays the whole tree out for a target of `targetSize` pixels on a display of content scale `contentScale`, in
    // two passes: minimum sizes bottom-up, then rectangles top-down. A target with a side at or below zero (a
    // minimized window) or an invisible root changes nothing, keeping the last rectangles and scale.
    void layout(math::Float2 targetSize, float contentScale = 1.0f);

    // Adds what the visible tree shows to `list` after its commands, with the scale of the last layout: each control's
    // Control::draw in tree order (a parent, then its children in order), so later controls draw on top. A control that
    // clips its children has its own commands and its subtree's between a PushClip of its rectangle and a PopClip.
    void draw(DrawList& list) const;

    // Moves `control` with its subtree from its parent to `newParent`, before the child at `index` there (counted
    // without `control`), or last for an index past the end or none. Fails with NotInTree when either is not in this
    // tree, and with InvalidMove for the root or a move into `control` itself or its subtree.
    auto moveControl(Control& control, Control& newParent, std::optional<std::size_t> index = std::nullopt) -> std::expected<void, Error>;

private:
    // Whether `control` is the root or below it
    [[nodiscard]] auto contains(const Control& control) const -> bool;

    std::unique_ptr<Control> m_root;
    ScaleSettings m_settings;
    float m_scale{ 1.0f };
};
}
