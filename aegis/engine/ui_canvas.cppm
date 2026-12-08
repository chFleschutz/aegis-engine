// aegis.engine:ui_canvas: UI documents on screen (docs/adr/0016-own-retained-ui-for-games-and-editor.md). The UiCanvas
// component names a UI document, the canvas system makes its control tree, and the engine lays the trees out and draws
// them on every main view through the canvas pass. aegis.ui stays free of the world; the engine joins the two.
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

/// @brief Registers UiCanvas (see world::registerComponent), so a scene file saves it and the editor shows it.
[[nodiscard]] auto registerUiCanvas(reflect::TypeRegistry& types) -> std::expected<void, reflect::Error>;

/// @brief Registers the asset loaders of UI documents (`.ui`, read against 'types', which must outlive 'assets'), themes
///        (`.theme`) and fonts (`.ttf`, `.otf`) with 'assets'. A theme requests the fonts and textures it names through the
///        library. A failed font falls back to the engine content's Inter (assets::engine::defaultFont).
[[nodiscard]] auto registerUiAssetLoaders(AssetLibrary& assets, const reflect::TypeRegistry& types) -> std::expected<void, AssetLibraryError>;

/// @brief Makes and keeps each canvas's control tree: once its document is ready, and again when the document field
///        changes or the document is hot-reloaded (a new object in its slot). A document named by an ID without a slot
///        (one set by ID) is requested; the assets the tree's controls name (themes, textures) are requested through the
///        library. A document that can't be instantiated is logged once and shows nothing. Runs in edit mode too, so
///        the editor's viewport shows canvases, and before the game's systems, so scripts find this frame's tree.
class UiCanvasSystem : public world::System
{
public:
    /// @brief 'assets' and 'types' must outlive the system.
    UiCanvasSystem(AssetLibrary& assets, const reflect::TypeRegistry& types) :
        m_assets{ assets },
        m_types{ types }
    {
    }

    [[nodiscard]] auto phase() const -> world::Phase override { return world::Phase::PreUpdate; }
    [[nodiscard]] auto runsInEdit() const -> bool override { return true; }

    void onUpdate(world::Registry& registry, float deltaSeconds) override;

private:
    // Makes the tree of 'canvas' from 'document' if it can, requesting what the controls name
    void build(UiCanvas& canvas, const serialize::UiDocument& document);

    AssetLibrary& m_assets;
    const reflect::TypeRegistry& m_types;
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
