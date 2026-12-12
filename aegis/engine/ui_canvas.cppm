// aegis.engine:ui_canvas: UI documents on screen (docs/adr/0016-own-retained-ui-for-games-and-editor.md). The UiCanvas
// component names a UI document, the canvas system makes its control tree, and the engine lays the trees out and draws
// them on every main view through the canvas pass. The engine also routes the game's input to the canvases of the world
// it shows (routeCanvasInput), and the canvas system turns what the controls did into world events for scripts (the
// ControlPressed family). aegis.ui stays free of the world; the engine joins the two.
export module aegis.engine:ui_canvas;

import std;
import aegis.asset_library;
import aegis.assets.data;
import aegis.math;
import aegis.reflect;
import aegis.render_passes;
import aegis.rhi;
import aegis.serialize;
import aegis.ui;
import aegis.ui.render;
import aegis.world;

export namespace aegis
{
/// @brief Shows a UI document over the views (the glossary's Canvas). The canvas system (UiCanvasSystem) makes the
///        document's control tree once the document is ready, and every main view lays it out at its own extent and
///        draws it, after the scene and before the shell's passes. The tree is an instance: another document, or a hot
///        reload of this one, makes a new tree, dropping what changed at run time. A canvas whose document is pending
///        or failed to load shows nothing.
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

/// @brief A Button of a canvas was pressed (ui::ControlEventKind::Pressed): a world event, which scripts read in the
///        update after the one the canvas system emitted it in (ScriptContext::events). A script finds the control
///        through the canvas: `registry.get<UiCanvas>(event.canvas).tree()->find(event.path)`.
struct ControlPressed
{
    world::Entity canvas;  ///< The entity whose UiCanvas holds the control
    ui::ControlId control; ///< The control's ID
    std::string path;      ///< The control's control path ("Panel/Press")
};

/// @brief A control of a canvas changed its value (ui::ControlEventKind::ValueChanged): a Slider's new value, or 1 for
///        a checked CheckBox and 0 for an unchecked one. A world event, as ControlPressed is.
struct ControlValueChanged
{
    world::Entity canvas;
    ui::ControlId control;
    std::string path;
    float value{ 0.0f };
};

/// @brief Escape went to a canvas that is modal or holds the focus (ui::ControlEventKind::Cancel), as when a pause menu
///        closes. A world event, as ControlPressed is.
struct CanvasCancelled
{
    world::Entity canvas;
};

/// @brief A world event of a canvas, as routeCanvasInput returns it.
using CanvasEvent = std::variant<ControlPressed, ControlValueChanged, CanvasCancelled>;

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
    /// @brief A canvas took the keyboard (ui::InputResult::keyboardConsumed): the game doesn't see the keys.
    bool keyboardConsumed{ false };
    /// @brief The world events of what the controls did, the top canvas's first, each canvas's in the order it happened.
    std::vector<CanvasEvent> events;
};

/// @brief Feeds one frame of input to the visible canvases of 'canvases' (in any order), from the top down: by sort
///        order, then entity, the reverse of the order they draw in. 'frame' has its cursor in the pixels of the view
///        that shows the game, of 'viewSize' pixels; each tree gets it in its own pixels, scaled by its root's size at
///        the last layout (none for a tree not laid out yet, or a cursor outside the tree). The first canvas that takes
///        the pointer takes it from the canvases below it, which get no cursor and no buttons; the first that takes
///        the keyboard takes the keys from them. A hidden canvas takes nothing and gets nothing.
/// @return What they consumed, and their events, each control's with its control path.
[[nodiscard]] auto routeCanvasInput(std::span<const CanvasInputTarget> canvases, const ui::InputFrame& frame, math::Float2 viewSize)
    -> CanvasInputResult;

/// @brief The control path of 'control' (ui::ControlTree::find takes it): the names of the control and its ancestors
///        below the root, joined by '/'; empty for the root.
[[nodiscard]] auto controlPath(const ui::Control& control) -> std::string;

/// @brief The game's input for one world's canvases this frame, and what they consumed. The engine fills it before the
///        worlds update; the canvas system of the world it names routes it (routeCanvasInput), emits the events and
///        calls 'routed', with which the engine keeps what the canvases consumed from that update's scripts
///        (Shell::inputCapture's merge).
struct CanvasInput
{
    /// @brief The world whose canvases take the input this frame (the shown world, when it plays), by its registry;
    ///        null for none. The canvas system that routes it clears it.
    const world::Registry* target{ nullptr };
    /// @brief The frame, its cursor in the pixels of the view that shows the game.
    ui::InputFrame frame;
    /// @brief That view's size in pixels.
    math::Float2 viewSize;
    /// @brief What the canvases consumed when they last took input (its events stay empty); the engine clears it in a
    ///        frame in which no canvas takes input.
    CanvasInputResult consumed;
    /// @brief Called by the canvas system once it routed the frame and set 'consumed', before the scripts of its world
    ///        update, so they don't see this frame's input that a canvas took; empty for none.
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
///        (one set by ID) is requested; the assets the tree's controls name (themes, textures, the fonts and textures of
///        their theme overrides) are requested through the library. A document that can't be instantiated is logged
///        once and shows nothing. Runs in edit mode too, so the editor's viewport shows canvases, and before the game's
///        systems, so scripts find this frame's tree.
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
    // Makes the tree of 'canvas' from 'document' if it can, requesting what the controls name
    void build(UiCanvas& canvas, const serialize::UiDocument& document);

    // Routes the input to the canvases of 'registry' and emits their events
    void routeInput(world::Registry& registry);

    AssetLibrary& m_assets;
    const reflect::TypeRegistry& m_types;
    CanvasInput* m_input;
};

/// @brief Lays out and draws a world's visible canvases on each main view, for the canvas passes: what the engine binds
///        to the canvas source before the frame graph prepares.
class CanvasFrameBuilder
{
public:
    /// @brief Textures resolve to their descriptors and sizes on 'device', which must outlive the builder.
    explicit CanvasFrameBuilder(rhi::Device& device) :
        m_device{ &device }
    {
    }

    /// @brief Lays the tree of each visible canvas of 'registry' out at the extent of each main view of 'views' ('output'
    ///        for a view that follows the output) on a display of 'contentScale', and draws it into that view's draw
    ///        lists, ordered by sort order, then entity. The textures they draw resolve to their sampled descriptors.
    /// @return The frame, valid until the next call.
    [[nodiscard]] auto build(world::Registry& registry, const render_passes::ViewPlan& views, rhi::Extent2D output, float contentScale)
        -> const ui::CanvasFrame&;

private:
    // A cleared draw list from the pool
    [[nodiscard]] auto nextList() -> ui::DrawList&;
    // Adds the textures 'list' draws to the frame
    void addTextures(const ui::DrawList& list);

    rhi::Device* m_device;
    ui::CanvasFrame m_frame;
    std::vector<std::unique_ptr<ui::DrawList>> m_lists; // Reused across frames; the first m_used are this frame's
    std::size_t m_used{ 0 };
};
}
