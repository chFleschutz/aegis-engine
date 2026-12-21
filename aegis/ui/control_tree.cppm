export module aegis.ui:control_tree;
import std;
import aegis.assets.data;
import aegis.math;
import :control;
import :draw_list;
import :error;
import :font;
import :input;
import :popup;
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

// What a control tree did with one frame's input (ControlTree::handleInput).
struct InputResult
{
    // The pointer is the UI's: it is over a hit target, a press is held, or the tree is modal. The host hides the
    // pointer's buttons from scripts then.
    bool pointerConsumed{ false };
    // The whole keyboard is the UI's: the tree is modal. The host hides every key from scripts then.
    bool keyboardConsumed{ false };
    // The keys the UI reads while a control has the focus, modal or not: Tab (with Shift) and the keys that control
    // reads (Control::keysRead: Enter and Space for a Button, Left and Right for a Slider), every key while textFocus
    // is set; none without the focus. It is the control that has the focus after this frame's handling, reported on
    // every frame the focus holds and not only when a key goes down. The host hides these keys from scripts and leaves
    // them the others.
    InputKey keysConsumed{ InputKey::None };
    // The control that had the focus when this frame's keys were handled takes text (Control::takesText): every key
    // and the typed text are the UI's, the frame's Escape that drops that focus included. Unlike keyboardConsumed it
    // leaves the gamepad to the game.
    bool textFocus{ false };
    // What the controls did this frame, in the order it happened.
    std::vector<ControlEvent> events;
    // Text for the host to write to the clipboard: the last one a control set this frame (InputResponse::clipboard);
    // none when none did.
    std::optional<std::string> clipboard;
};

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
    // (controls created in code), the first in depth-first order. Internal children and the controls below them are
    // never found, by ID or by path.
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

    // The default theme's font: the one the host gave (setDefaultFont) once it is ready, else null, so text shows
    // nothing. Shared by every tree. Only the main thread uses it, as its atlas grows when text asks for a new glyph.
    [[nodiscard]] static auto defaultFont() -> std::shared_ptr<Font>;
    // The same as an asset reference: the host's, empty without one.
    [[nodiscard]] static auto defaultFontAsset() -> assets::AssetRef<Font>;
    // Gives the default theme `font` (the engine's asset of Inter, assets::engine::defaultFont, so its hot reload
    // reaches the default theme and a theme naming that asset shares its atlas) and rebuilds the default theme; an empty
    // reference takes it back. The engine calls it at startup; a test that measures text gives the content's Inter.
    // Only the main thread calls it.
    static void setDefaultFont(assets::AssetRef<Font> font);

    // The theme every control falls back to after its own overrides and its ancestors' themes: makeDefaultTheme(),
    // built the first time it is asked for (again after setDefaultFont) and shared by every tree. Only the main thread
    // uses it.
    [[nodiscard]] static auto defaultTheme() -> const Theme&;

    // A modal tree takes the pointer everywhere and the keyboard always (a pause menu); not modal by default.
    [[nodiscard]] auto modal() const -> bool { return m_modal; }
    void setModal(bool modal) { m_modal = modal; }

    // The control with the focus; null for none. As handleInput last left it: a control that has since become
    // invisible, disabled or removed loses it at the next.
    [[nodiscard]] auto focused() -> Control*;
    [[nodiscard]] auto focused() const -> const Control*;
    // Gives `control` the focus, whatever gave it before (a script opening a menu on its first Button); null clears
    // it. A control that can't take it leaves the focus where it was: one that is not in this tree, is disabled, has
    // focus mode None, or is invisible or in a closed popup, itself or through an ancestor. An internal child can.
    void setFocus(Control* control);

    // Reacts to one frame of input against the rectangles of the last layout, and returns what the UI consumed and the
    // control events it caused. First, a control that became invisible or disabled since loses its hover, press and
    // focus. Then:
    //  - The pointer: the hit target is the topmost visible control with mouse filter Stop under the cursor (the last in
    //    draw order), cut by the clipping of its ancestors (Control::childClip). The primary button going down on an enabled hit target
    //    presses it, and focuses it when its focus mode is Click or All (None leaves the focus where it was); going
    //    down anywhere else clears the focus. A press lasts until the button goes up, its control following the pointer
    //    (Control::pointerDragged) and learning at release whether the pointer is still over it; it ends with no
    //    release when the cursor leaves the tree, and when a frame has the button neither down nor released (a release
    //    the host missed). The hovered control is the hit target, or while a press is held, the pressed control when
    //    the pointer is over it; with no press held it learns where the pointer is (Control::pointerMoved).
    //  - The wheel: its steps go to the hit target, then up its ancestors until one scrolls (Control::wheelMoved). Over
    //    no hit target they go nowhere.
    //  - The keyboard: Tab moves the focus to the next visible, enabled control of focus mode All in tree order,
    //    Shift+Tab to the previous one, wrapping around; with no focus, to the first or the last. A control that takes
    //    the focus by Tab or by a press is told to its ancestors (Control::descendantFocused). The focused control
    //    then gets the typed and the pasted text when it takes text (Control::textEntered, Control::pasted), and the
    //    keys it reads (Control::keyPressed), in InputKey's order. Escape drops the focus of a control that takes text,
    //    modal or not, and is consumed; otherwise it adds a Cancel event for the root while the tree is modal, and in a
    //    tree that is not, it drops the focus, and is not consumed.
    //  - Popups (Popup): the tree first takes in the popups opened and closed since it last looked (see layout). While
    //    one is open, the tree takes the pointer and the keyboard as a modal tree does, and the open popups' subtrees
    //    are hit-tested before the rest of the tree, the topmost first, each cut to its popup's rectangle. A press
    //    outside the topmost popup closes every open popup it is outside of, from the top down to the first that holds
    //    it, and presses nothing. Tab cycles within the topmost popup. Escape closes the topmost popup, with no Cancel,
    //    unless a control in it that takes text has the focus: that one drops the focus first, as above. A press held
    //    when a popup opens stays with its control, its drags and its release included. The wheel and the focus's
    //    news (Control::descendantFocused) stop at a popup: its ancestors never scroll for it.
    auto handleInput(const InputFrame& frame) -> InputResult;

    // The pixels per UI unit of the last layout; 1 before the first.
    [[nodiscard]] auto scale() const -> float { return m_scale; }

    // Lays the whole tree out for a target of `targetSize` pixels on a display of content scale `contentScale`, in
    // two passes: minimum sizes bottom-up, then rectangles top-down. The minimum sizes are then computed again, and when
    // one changed (a wrapping Label's height at its new width) the tree is placed once more, never more. A target with a
    // side at or below zero (a minimized window) or an invisible root changes nothing, keeping the last rectangles and
    // scale.
    //
    // Before that, as handleInput does, the tree takes in its popups: an open one that it or an ancestor made invisible
    // or disabled closes; one closed or removed since gives the focus back to the control that had it when it opened,
    // if the focus was in it or nowhere and that control can still take it; one opened since takes the next number of
    // the tree's open order (in tree order, for two opened at once) and gives the focus to its first control of focus
    // mode All, if any. Each open popup is then laid out after the rest of the tree, in open order, at
    // popupRect(its anchor, the larger of its minimum size and the anchor's width by its minimum height, the root's
    // rectangle).
    void layout(math::Float2 targetSize, float contentScale = 1.0f);

    // Adds what the visible tree shows to `list` after its commands, with the scale of the last layout: each control's
    // Control::draw in tree order (a parent, then its children in order, then its internal children), so later controls
    // draw on top, then its Control::drawOverChildren after its subtree. A control that clips its children has its own
    // commands and its subtree's between a PushClip of its rectangle and a PopClip; one whose Control::childClip() is not
    // its rectangle has its subtree's between a second PushClip, of that rectangle, and its PopClip. Open popups are left
    // out of that walk and drawn after it in open order, each with its subtree between a PushClip of its own rectangle
    // and a PopClip, outside every ancestor's clip; one the tree has not taken in yet is not drawn.
    void draw(DrawList& list) const;

    // Moves `control` with its subtree from its parent to `newParent`, before the child at `index` there (counted
    // without `control`), or last for an index past the end or none. Fails with NotInTree when either is not in this
    // tree, and with InvalidMove for the root or a move into `control` itself or its subtree. An internal child and the
    // controls below one are not in the tree for a move, either way.
    auto moveControl(Control& control, Control& newParent, std::optional<std::size_t> index = std::nullopt) -> std::expected<void, Error>;

private:
    // Whether `control` is the root or below it through children alone: no internal child on the way
    [[nodiscard]] auto contains(const Control& control) const -> bool;

    // An open popup the tree has taken in
    struct OpenPopup
    {
        Popup* popup{ nullptr };               // Only compared until a walk finds it again: it may have been removed
        std::uint64_t order{ 0 };              // Its Popup::m_order
        const Control* focusBefore{ nullptr }; // Only compared: the control that had the focus when it opened
        ControlId focusBeforeId;
    };
    // Closes popups opened or hidden since the last call, gives the focus back from those closed, and takes in those
    // opened, giving them the focus
    void updatePopups();
    // Closes the open popups from index `keep` on, the topmost first, and gives the focus back from each
    void closePopups(std::size_t keep);
    // Gives the focus back to the control that had it when `closed` opened; `popup` is the popup when it is still in
    // the tree, null otherwise
    void returnFocus(const OpenPopup& closed, const Popup* popup);
    // Lays the open popups out at their places, in open order
    void placePopups();
    // Lays `popup` out at its place, from the scale and the root's rectangle of the last layout
    void placePopup(Popup& popup);
    // The topmost open popup, after taking in the popups closed or removed since updatePopups (by a control's hook in
    // this frame's handleInput); null for none
    [[nodiscard]] auto topmostPopup() -> const Popup*;
    // Adds `control` and its shown subtree to `list`, open popups below it left out
    static void drawSubtree(const Control& control, DrawList& list);
    // Moves the focus to `control` (null for none) by clearing every other control's
    void focusOnly(Control* control);
    // Whether `control` may take the focus: in this tree (internal children too), enabled, of a focus mode other than
    // None, and shown with all of its ancestors
    [[nodiscard]] auto canFocus(const Control& control) const -> bool;

    // The last press of the primary button, which the next one counts its clicks on from
    struct LastPress
    {
        const Control* control{ nullptr }; // Only compared, never read: the control may be gone. Null for a press on none
        math::Float2 position;
        double time{ 0.0 };
        std::uint32_t clicks{ 0 };
    };
    // The clicks of a press on `control` (null for none, or a disabled one) at `position` and `time`, which becomes
    // the last press
    auto countClicks(const Control* control, math::Float2 position, double time) -> std::uint32_t;

    std::unique_ptr<Control> m_root;
    ScaleSettings m_settings;
    float m_scale{ 1.0f };
    bool m_modal{ false };
    LastPress m_lastPress;
    // The open popups the tree has taken in, in open order: the last is the topmost
    std::vector<OpenPopup> m_popups;
    // The last number of the open order given
    std::uint64_t m_openOrder{ 0 };
};
}
