// aegis.game:ui_canvas: UI documents on screen (docs/adr/0016-own-retained-ui-for-games-and-editor.md). The UiCanvas
// component names a UI document, the canvas system makes its control tree, and the engine lays the trees out and draws
// them on every main view of their world through the canvas pass. The engine also routes the game's input to the
// canvases of the world it shows (routeCanvasInput), and the canvas system turns what the controls did into world events
// (the ControlPressed family: CanvasEvent). Scripts name a control by its canvas's entity and its control path: ui::find
// gives it, and ui::pressed and its siblings tell what it did. aegis.ui stays free of the world; the engine joins the two.
export module aegis.game:ui_canvas;

import std;
import aegis.asset_library;
import aegis.assets.data;
import aegis.math;
import aegis.reflect;
import aegis.serialize;
import aegis.ui;
import aegis.world;

export namespace aegis
{
/// @brief Shows a UI document over the views (the glossary's Canvas). The canvas system (UiCanvasSystem) makes the
///        document's control tree once the document is ready, and every main view of its world lays it out at its own
///        extent and draws it, after the scene and before the shell's passes. The view that shows the game lays it out
///        last, so the tree keeps that view's layout, which input reads (routeCanvasInput). The tree is an instance: another
///        document, or a hot reload of this one, makes a new tree, dropping what changed at run time. A canvas whose
///        document is pending or failed to load shows nothing.
struct UiCanvas
{
    assets::AssetRef<serialize::UiDocument> document;
    /// @brief Canvases draw in this order, later ones on top; canvases of one sort order by entity.
    std::int32_t sortOrder{ 0 };
    /// @brief How UI units turn into pixels: a reference resolution (a game's) or the display's DPI scale.
    ui::ScaleMode scaleMode{ ui::ScaleMode::ReferenceResolution };
    /// @brief ReferenceResolution: the size in UI units the document is authored at.
    math::Float2 referenceResolution{ 1920.0f, 1080.0f };
    /// @brief ReferenceResolution: which side the scale follows, from 0 (the width) to 1 (the height).
    float match{ 0.0f };
    bool visible{ true };
    /// @brief Takes the pointer everywhere and the keyboard always (a pause menu).
    bool modal{ false };

    /// @brief The control tree made from the document; null while there is none (no document yet, or one that is
    ///        pending, failed or could not be instantiated). Not saved.
    [[nodiscard]] auto tree() -> ui::ControlTree* { return m_instance.tree.get(); }
    [[nodiscard]] auto tree() const -> const ui::ControlTree* { return m_instance.tree.get(); }

    /// @brief The tree's scale settings, from the fields.
    [[nodiscard]] auto scaleSettings() const -> ui::ScaleSettings
    {
        return { .mode = scaleMode, .referenceSize = referenceResolution, .match = match };
    }

private:
    friend class UiCanvasSystem;

    // The run-time tree and the document object it was made from. A copy of the component starts without them, so
    // the canvas system makes the copy a tree of its own.
    struct Instance
    {
        Instance() = default;
        Instance(const Instance& /*other*/) {}
        Instance(Instance&&) noexcept = default;
        ~Instance() = default;
        auto operator=(const Instance& other) -> Instance&
        {
            if (this != &other)
                *this = Instance{};
            return *this;
        }
        auto operator=(Instance&&) noexcept -> Instance& = default;

        std::unique_ptr<ui::ControlTree> tree;
        assets::AssetId documentId; // The document field's ID the tree was made for
        // The object it was made from (or failed to be): a hot reload puts another in the slot
        std::shared_ptr<serialize::UiDocument> built;
    };

    Instance m_instance;
};

/// @brief Which canvases of a world the engine lays out and draws (ShellReply::shownCanvases): what a shell shows, apart
///        from the canvases' own 'visible', which it never changes.
struct CanvasFilter
{
    enum class Kind
    {
        All,  ///< The visible canvases
        None, ///< No canvas
        Only, ///< The canvas of 'only', even while its 'visible' is false, and no other
    };

    Kind kind{ Kind::All };
    /// @brief Only: the entity whose UiCanvas draws.
    world::Entity only;

    /// @brief Whether the canvas of 'entity', whose 'visible' is 'visible', draws.
    [[nodiscard]] auto shows(world::Entity entity, bool visible) const -> bool;
};

/// @brief A Button of a canvas was pressed (ui::ControlEventKind::Pressed): a world event, read in the update after the
///        one the canvas system emitted it in. For those that look at every press: one control's are ui::pressed's.
struct ControlPressed
{
    world::Entity canvas;  ///< The entity whose UiCanvas holds the control
    ui::ControlId control; ///< The control's ID
    std::string path;      ///< The control's control path ("Panel/Press")
};

/// @brief A control of a canvas changed its value (ui::ControlEventKind::ValueChanged): a Slider's new value, 1 for a
///        checked CheckBox and 0 for an unchecked one, or the index an ItemList or an OptionButton selected. A world
///        event, as ControlPressed is.
struct ControlValueChanged
{
    world::Entity canvas;
    ui::ControlId control;
    std::string path;
    float value{ 0.0f };
};

/// @brief Escape went to a modal canvas (ui::ControlEventKind::Cancel), as when a pause menu closes; on a canvas that
///        isn't modal, Escape only drops the focus. A world event, as ControlPressed is.
struct CanvasCancelled
{
    world::Entity canvas;
};

/// @brief The text of a control of a canvas was edited (ui::ControlEventKind::TextChanged): a text field's new text.
///        A world event, as ControlPressed is.
struct ControlTextChanged
{
    world::Entity canvas;
    ui::ControlId control;
    std::string path;
    std::string text; ///< The control's whole text after the edit, UTF-8
};

/// @brief The text of a control of a canvas was confirmed (ui::ControlEventKind::TextSubmitted): Enter in a text field.
///        The field keeps the text focus, and with it the keyboard: a script that takes the text and gives the game its
///        keys back drops the focus (`tree->setFocus(nullptr)`). A world event, as ControlPressed is.
struct ControlTextSubmitted
{
    world::Entity canvas;
    ui::ControlId control;
    std::string path;
    std::string text; ///< The control's whole text, UTF-8
};

/// @brief An item of a control of a canvas was activated (ui::ControlEventKind::ItemActivated): a list's item, by a
///        double click or Enter. A world event, as ControlPressed is.
struct ControlItemActivated
{
    world::Entity canvas;
    ui::ControlId control;
    std::string path;
    std::int32_t index{ 0 }; ///< The item's index in its control
};

/// @brief A world event of a canvas, as routeCanvasInput returns it. A script asks for those of one control, or of one
///        canvas, with ui::pressed, ui::valueChanged, ui::textSubmitted, ui::itemActivated and ui::cancelled.
using CanvasEvent = std::variant<ControlPressed, ControlValueChanged, CanvasCancelled, ControlTextChanged, ControlTextSubmitted, ControlItemActivated>;

/// @brief A canvas as routeCanvasInput sees it.
struct CanvasInputTarget
{
    world::Entity entity;
    ui::ControlTree* tree{ nullptr }; ///< Not null
    std::int32_t sortOrder{ 0 };
    bool visible{ true };
};

/// @brief What the canvases did with one frame of input (routeCanvasInput).
struct CanvasInputResult
{
    /// @brief A canvas took the pointer (ui::InputResult::pointerConsumed): the game doesn't see its buttons.
    bool pointerConsumed{ false };
    /// @brief A canvas took the whole keyboard (ui::InputResult::keyboardConsumed): the game doesn't see the keys.
    bool keyboardConsumed{ false };
    /// @brief The keys the canvases with the focus read (ui::InputResult::keysConsumed): the game doesn't see these.
    ui::InputKey keysConsumed{ ui::InputKey::None };
    /// @brief A canvas has the text focus (ui::InputResult::textFocus): the game sees no key and no typed text, and
    ///        keeps the gamepad.
    bool textFocus{ false };
    /// @brief The world events of what the controls did, the top canvas's first, each canvas's in the order it happened.
    std::vector<CanvasEvent> events;
    /// @brief Text a control handed to the clipboard (ui::InputResult::clipboard), the topmost canvas's when several
    ///        did in one frame; none when none did. The engine writes it to the clipboard.
    std::optional<std::string> clipboard;
};

/// @brief The part of 'frame' a canvas gets below the canvases that consumed 'above' (routeCanvasInput, before the
///        cursor is put into the canvas's pixels). Once one took the pointer: no cursor, no buttons and no wheel. Once
///        one took the whole keyboard or has the text focus: no keys, no Shift, no typed text and no paste. Otherwise
///        the keys without those the canvases above read, and no Shift once one of them reads Tab.
[[nodiscard]] auto canvasFrameBelow(ui::InputFrame frame, const CanvasInputResult& above) -> ui::InputFrame;

/// @brief Feeds one frame of input to the visible canvases of 'canvases' (in any order), from the top down: by sort
///        order, then entity, the reverse of the order they draw in. 'frame' has its cursor in the pixels of the view
///        that shows the game, of 'viewSize' pixels; each tree gets it in its own pixels, scaled by its root's size at
///        the last layout, which the engine makes the game view's (canvasLayoutOrder); none for a tree not laid out
///        yet, or a cursor outside the tree. The first canvas that takes the pointer takes it from the canvases below
///        it, which get no cursor, no buttons and no wheel; the first that takes the whole keyboard or has the text
///        focus takes the keys, the typed text and the paste from them, and one with the focus the keys it reads (the
///        others still reach them). A hidden canvas takes nothing and gets nothing.
/// @return What they consumed, their events, each control's with its control path, and the text for the clipboard.
[[nodiscard]] auto routeCanvasInput(std::span<const CanvasInputTarget> canvases, const ui::InputFrame& frame, math::Float2 viewSize)
    -> CanvasInputResult;

/// @brief The control path of 'control' (ui::ControlTree::find takes it): the names of the control and its ancestors
///        below the root, joined by '/'; empty for the root, and for an internal child or a control below one
///        (ui::Control::internalChildren), which have none.
[[nodiscard]] auto controlPath(const ui::Control& control) -> std::string;

/// @brief The game's input for one world's canvases this frame, and what they consumed. The engine fills it before the
///        worlds update; the canvas system of the world it names routes it (routeCanvasInput), emits the events and
///        calls 'routed', with which the engine keeps what the canvases consumed from that update's scripts
///        (the merge with ShellReply::capture).
struct CanvasInput
{
    /// @brief The world whose canvases take the input this frame (the shown world, when it plays), by its registry;
    ///        null for none. The canvas system that routes it clears it.
    const world::Registry* target{ nullptr };
    /// @brief The frame, its cursor in the pixels of the view that shows the game.
    ui::InputFrame frame;
    /// @brief That view's size in pixels.
    math::Float2 viewSize;
    /// @brief What the canvases consumed when they last took input (its events stay empty, and its clipboard text is
    ///        the engine's to take in 'routed'); the engine clears it in a frame in which no canvas takes input.
    CanvasInputResult consumed;
    /// @brief Called by the canvas system once it routed the frame and set 'consumed', before the scripts of its world
    ///        update, so they don't see this frame's input that a canvas took, and the clipboard gets what a control
    ///        copied; empty for none.
    std::function<void()> routed;
};

/// @brief Registers UiCanvas (see world::registerComponent), so a scene file saves it and the editor shows it.
[[nodiscard]] auto registerUiCanvas(reflect::TypeRegistry& types) -> std::expected<void, reflect::Error>;

/// @brief Registers the asset loaders of UI documents (`.ui`, read against 'types', which must outlive 'assets'), themes
///        (`.theme`) and fonts (`.ttf`, `.otf`) with 'assets'. A theme requests the fonts and textures it names through the
///        library. A failed font falls back to the engine content's Inter (assets::engine::defaultFont).
[[nodiscard]] auto registerUiAssetLoaders(AssetLibrary& assets, const reflect::TypeRegistry& types) -> std::expected<void, AssetLibraryError>;

/// @brief Makes and keeps each canvas's control tree: once its document is ready, and again when the document field
///        changes or the document is hot-reloaded (a new object in its slot). A document named by an ID without a slot
///        (one set by ID) is requested, and so are the assets the trees' controls name by such an ID (themes, textures,
///        the fonts and textures of their theme overrides), through the library: every update looks through every tree, a
///        hidden canvas's too, so one that a script sets by ID, or a control it adds names, is requested in the next
///        update. A document that can't be instantiated is logged once and shows nothing. Runs in edit mode too, so the
///        editor's viewport shows canvases, and before the game's systems, so scripts find this frame's tree.
///        When 'input' names its world, it then routes the input to the canvases (routeCanvasInput) and emits their
///        events into the world, which scripts read in the next update.
class UiCanvasSystem : public world::System
{
public:
    /// @brief 'assets', 'types' and 'input' (null for none) must outlive the system.
    UiCanvasSystem(AssetLibrary& assets, const reflect::TypeRegistry& types, CanvasInput* input = nullptr) :
        m_assets{ assets },
        m_types{ types },
        m_input{ input }
    {
    }

    [[nodiscard]] auto phase() const -> world::Phase override { return world::Phase::PreUpdate; }
    [[nodiscard]] auto runsInEdit() const -> bool override { return true; }

    void onUpdate(world::Registry& registry, float deltaSeconds) override;

private:
    // Makes the tree of 'canvas' from 'document' if it can
    void build(UiCanvas& canvas, const serialize::UiDocument& document);

    // Routes the input to the canvases of 'registry' and emits their events
    void routeInput(world::Registry& registry);

    AssetLibrary& m_assets;
    const reflect::TypeRegistry& m_types;
    CanvasInput* m_input;
};
}

namespace aegis::ui::detail
{
// The control at 'path' of the entity's canvas; null without one, after the warnings of ui::find
auto findControl(Entity canvas, std::string_view path) -> Control*;

// Warns once that the control at 'path' is not of the type ui::find was asked for
void warnOtherType(Entity canvas, std::string_view path);
}

// What a script asks about the controls of a canvas, by the entity that has the UiCanvas and a control path
// ("Menu/Items/Resume"). The questions about events read Events::readCurrent, so they are right in every hook: in
// onUpdate they tell what happened since the last update, in onFixedUpdate since the last fixed step. They say nothing of
// a path no control has: ui::find does.
export namespace aegis::ui
{
/// @brief The control at 'path' on the entity's canvas as a T; 'find(canvas, path)' gives one of any type
/// @return Null while the canvas has no control tree yet (its document is still loading), and after a warning
///         (Entity::warnOnce) if the entity has no UiCanvas, or its tree has no control at 'path' or one that is no T
/// @note For the running hook, not for a member: another document, or a hot reload, makes another tree.
template<std::derived_from<Control> T = Control>
[[nodiscard]] auto find(Entity canvas, std::string_view path) -> T*
{
    auto* control = detail::findControl(canvas, path);
    if (!control)
        return nullptr;
    auto* typed = dynamic_cast<T*>(control);
    if (!typed)
        detail::warnOtherType(canvas, path);
    return typed;
}

/// @brief Whether the Button at 'path' on the entity's canvas was pressed (ControlPressed)
[[nodiscard]] auto pressed(Entity canvas, std::string_view path) -> bool;

/// @brief The new value of the control at 'path' on the entity's canvas, if it changed (ControlValueChanged): a Slider's,
///        1 for a checked CheckBox and 0 for an unchecked one, or the index an ItemList or an OptionButton selected; the
///        last one if it changed several times, as a dragged Slider's does
[[nodiscard]] auto valueChanged(Entity canvas, std::string_view path) -> std::optional<float>;

/// @brief The text submitted in the control at 'path' on the entity's canvas, if one was (ControlTextSubmitted); the last
///        of several
[[nodiscard]] auto textSubmitted(Entity canvas, std::string_view path) -> std::optional<std::string>;

/// @brief The index of the item activated in the control at 'path' on the entity's canvas, if one was
///        (ControlItemActivated); the last of several
[[nodiscard]] auto itemActivated(Entity canvas, std::string_view path) -> std::optional<std::int32_t>;

/// @brief Whether Escape went to the entity's canvas, a modal one (CanvasCancelled)
[[nodiscard]] auto cancelled(Entity canvas) -> bool;
}
