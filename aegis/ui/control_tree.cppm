export module aegis.ui:control_tree;
import std;
import aegis.math;
import :control;
import :error;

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
// placed by its anchors-and-offsets layout or, below a container, by the container.
class ControlTree
{
public:
    ControlTree() = default;
    explicit ControlTree(const ScaleSettings& settings) :
        m_settings(settings)
    {
    }

    [[nodiscard]] auto root() -> Control& { return m_root; }
    [[nodiscard]] auto root() const -> const Control& { return m_root; }

    [[nodiscard]] auto scaleSettings() const -> const ScaleSettings& { return m_settings; }
    void setScaleSettings(const ScaleSettings& settings) { m_settings = settings; }

    // The pixels per UI unit of the last layout; 1 before the first.
    [[nodiscard]] auto scale() const -> float { return m_scale; }

    // Lays the whole tree out for a target of `targetSize` pixels on a display of content scale `contentScale`, in
    // two passes: minimum sizes bottom-up, then rectangles top-down. A target with a side at or below zero (a
    // minimized window) or an invisible root changes nothing, keeping the last rectangles and scale.
    void layout(math::Float2 targetSize, float contentScale = 1.0f);

    // Moves `control` with its subtree from its parent to `newParent`, before the child at `index` there (counted
    // without `control`), or last for an index past the end or none. Fails with NotInTree when either is not in this
    // tree, and with InvalidMove for the root or a move into `control` itself or its subtree.
    auto moveControl(Control& control, Control& newParent, std::optional<std::size_t> index = std::nullopt) -> std::expected<void, Error>;

private:
    // Whether `control` is the root or below it
    [[nodiscard]] auto contains(const Control& control) const -> bool;

    Control m_root;
    ScaleSettings m_settings;
    float m_scale{ 1.0f };
};
}
