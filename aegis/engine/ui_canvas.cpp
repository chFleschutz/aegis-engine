module aegis.game;

import std;
import aegis.asset_library;
import aegis.assets.data;
import aegis.assets.store;
import aegis.assets;
import aegis.core;
import aegis.math;
import aegis.reflect;
import aegis.serialize;
import aegis.ui;
import aegis.world;

namespace aegis
{
namespace
{
// The font in the file 'entry' (a TrueType file, read as it is), with its glyphs rendered: the CPU work of a font's
// load, which runs on a worker for a request
auto makeFont(const assets::AssetStore& store, const assets::AssetEntry& entry) -> Loaded<ui::Font>
{
    auto bytes = store.read(entry);
    if (!bytes)
        return makeError(AssetLibraryErrorCode::ReadFailed, bytes.error(), std::format("cannot read font {} ('{}')", entry.id, entry.path));
    std::vector<std::byte> ttf(bytes->size());
    std::ranges::transform(*bytes, ttf.begin(), [](char c) { return static_cast<std::byte>(c); });
    // An AssetLibraryError carries no ui::Error: its text goes into the message, here only
    auto font = ui::Font::create(std::move(ttf));
    if (!font)
        return makeError(AssetLibraryErrorCode::ReadFailed, std::format("cannot read font {} ('{}'): {}", entry.id, entry.path, ui::describe(font.error())));
    return *std::move(font);
}

// The path of the file 'id' for a message; empty for an ID the store does not have
auto pathOf(const AssetLibrary& assets, assets::AssetId id) -> std::string
{
    const auto* entry = assets.store().find(id);
    return entry ? entry->path : std::string{};
}

// Requests the fonts and textures 'states' name by an ID without a slot
void requestStateAssets(AssetLibrary& assets, ui::ThemeStates& states)
{
    for (auto& properties : states.states)
    {
        if (properties.font && properties.font->id().valid() && !properties.font->slot())
            properties.font = assets.request<ui::Font>(properties.font->id());
        for (auto& [boxName, box] : properties.styleBoxes)
        {
            auto* textured = std::get_if<ui::TextureStyleBox>(&box);
            if (textured && textured->texture.id().valid() && !textured->texture.slot())
                textured->texture = assets.request<assets::Texture>(textured->texture.id());
        }
    }
}

// Requests the fonts and textures 'theme' names by an ID without a slot
void requestThemeAssets(AssetLibrary& assets, ui::Theme& theme)
{
    for (auto& [name, entry] : theme.entries)
        requestStateAssets(assets, entry.properties);
}

// 'cursor', in the pixels of a view of 'viewSize', in the pixels of 'tree' (its root's rectangle at the last layout);
// none outside the tree, and for a tree not laid out yet
auto treeCursor(std::optional<math::Float2> cursor, const ui::ControlTree& tree, math::Float2 viewSize) -> std::optional<math::Float2>
{
    const auto size = tree.root().rect().size;
    if (!cursor || size.x <= 0.0f || size.y <= 0.0f || viewSize.x <= 0.0f || viewSize.y <= 0.0f)
        return std::nullopt;
    const math::Float2 position{ cursor->x * size.x / viewSize.x, cursor->y * size.y / viewSize.y };
    if (position.x < 0.0f || position.y < 0.0f || position.x >= size.x || position.y >= size.y)
        return std::nullopt;
    return position;
}

// The world event of 'event', which a control of the canvas 'canvas' caused
auto canvasEvent(const CanvasInputTarget& canvas, ui::ControlEvent event) -> CanvasEvent
{
    const auto* control = canvas.tree->find(event.control);
    auto path = control ? controlPath(*control) : std::string{};
    switch (event.kind)
    {
    case ui::ControlEventKind::Pressed: return ControlPressed{ .canvas = canvas.entity, .control = event.control, .path = std::move(path) };
    case ui::ControlEventKind::ValueChanged:
        return ControlValueChanged{ .canvas = canvas.entity, .control = event.control, .path = std::move(path), .value = event.value };
    case ui::ControlEventKind::Cancel: return CanvasCancelled{ .canvas = canvas.entity };
    case ui::ControlEventKind::TextChanged:
        return ControlTextChanged{ .canvas = canvas.entity, .control = event.control, .path = std::move(path), .text = std::move(event.text) };
    case ui::ControlEventKind::TextSubmitted:
        return ControlTextSubmitted{ .canvas = canvas.entity, .control = event.control, .path = std::move(path), .text = std::move(event.text) };
    case ui::ControlEventKind::ItemActivated:
        // The control event carries the index as its value
        return ControlItemActivated{ .canvas = canvas.entity, .control = event.control, .path = std::move(path), .index = static_cast<std::int32_t>(std::lround(event.value)) };
    }
    std::unreachable();
}

// Requests what 'control' and its subtree name by an ID without a slot: what their fields name (a theme, a texture),
// through each control's registered type, and the fonts and textures of their theme overrides
void requestControlAssets(AssetLibrary& assets, const reflect::TypeRegistry& types, ui::Control& control)
{
    if (const auto* type = types.find(std::type_index{ typeid(control) }))
        assets.resolve(*type, dynamic_cast<void*>(&control)); // The fields take the most derived object
    requestStateAssets(assets, control.themeOverrides());
    control.forEachChild([&](ui::Control& child) { requestControlAssets(assets, types, child); });
}
}

auto CanvasFilter::shows(world::Entity entity, bool visible) const -> bool
{
    switch (kind)
    {
    case Kind::All:
        return visible;
    case Kind::None:
        return false;
    case Kind::Only:
        return entity && entity == only;
    }
    return false;
}

auto controlPath(const ui::Control& control) -> std::string
{
    std::vector<const std::string*> names;
    for (const auto* each = &control; each->parent(); each = each->parent())
    {
        // An internal child is no document content: it and the controls below it have no path
        if (each->isInternal())
            return {};
        names.push_back(&each->name());
    }
    std::string path;
    for (auto name = names.rbegin(); name != names.rend(); ++name)
    {
        if (name != names.rbegin())
            path += '/';
        path += **name;
    }
    return path;
}

auto routeCanvasInput(std::span<const CanvasInputTarget> canvases, const ui::InputFrame& frame, math::Float2 viewSize)
    -> CanvasInputResult
{
    std::vector<const CanvasInputTarget*> fromTop;
    for (const auto& canvas : canvases)
    {
        if (canvas.visible && canvas.tree)
            fromTop.push_back(&canvas);
    }
    // The reverse of the draw order (CanvasFrameBuilder::build): the canvas drawn last is on top
    std::ranges::sort(fromTop, std::greater{}, [](const CanvasInputTarget* canvas) { return std::pair{ canvas->sortOrder, std::to_underlying(canvas->entity.id()) }; });

    CanvasInputResult result;
    for (const auto* canvas : fromTop)
    {
        ui::InputFrame own = canvasFrameBelow(frame, result);
        own.cursor = treeCursor(own.cursor, *canvas->tree, viewSize);
        auto handled = canvas->tree->handleInput(own);
        result.pointerConsumed = result.pointerConsumed || handled.pointerConsumed;
        result.keyboardConsumed = result.keyboardConsumed || handled.keyboardConsumed;
        result.keysConsumed |= handled.keysConsumed;
        result.textFocus = result.textFocus || handled.textFocus;
        for (auto& event : handled.events)
            result.events.push_back(canvasEvent(*canvas, std::move(event)));
        // The topmost canvas's wins
        if (handled.clipboard && !result.clipboard)
            result.clipboard = std::move(handled.clipboard);
    }
    return result;
}

auto canvasFrameBelow(ui::InputFrame frame, const CanvasInputResult& above) -> ui::InputFrame
{
    if (above.pointerConsumed)
    {
        frame.cursor.reset();
        frame.primaryDown = false;
        frame.primaryPressed = false;
        frame.primaryReleased = false;
        frame.wheel = {};
    }
    if (above.keyboardConsumed || above.textFocus)
    {
        frame.keysPressed = ui::InputKey::None;
        frame.shiftDown = false;
        frame.text.clear();
        frame.paste.reset();
    }
    frame.keysPressed &= ~above.keysConsumed;
    if (core::hasFlag(above.keysConsumed, ui::InputKey::Tab))
        frame.shiftDown = false;
    return frame;
}

auto registerUiCanvas(reflect::TypeRegistry& types) -> std::expected<void, reflect::Error>
{
    auto builder = world::registerComponent<UiCanvas>(types, "UiCanvas");
    if (!builder)
        return std::unexpected{ builder.error() };
    builder->displayName("UI Canvas")
        .category("UI")
        .field("document", &UiCanvas::document, { .tooltip = "The UI document it shows" })
        .field("sortOrder", &UiCanvas::sortOrder, { .step = 1.0, .tooltip = "Canvases draw in this order, later ones on top" })
        .field("scaleMode", &UiCanvas::scaleMode, { .tooltip = "ReferenceResolution scales the UI with the view; Dpi with the display's scale" })
        .field("referenceResolution", &UiCanvas::referenceResolution, { .min = 1.0, .step = 1.0, .tooltip = "The size in UI units the document is authored at", .group = "Scale" })
        .field("match", &UiCanvas::match, { .widget = reflect::FieldWidget::Slider, .min = 0.0, .max = 1.0, .tooltip = "Which side the scale follows: 0 the width, 1 the height", .group = "Scale" })
        .field("visible", &UiCanvas::visible)
        .field("modal", &UiCanvas::modal, { .tooltip = "Takes the pointer everywhere and the keyboard always, as a pause menu does" });
    return builder->status();
}

auto registerUiAssetLoaders(AssetLibrary& assets, const reflect::TypeRegistry& types) -> std::expected<void, AssetLibraryError>
{
    auto documents = assets.registerLoader<serialize::UiDocument>({
        .load = [&assets, &types](assets::AssetId id) -> Loaded<serialize::UiDocument> {
            auto text = assets.read(id);
            if (!text)
                return std::unexpected{ std::move(text.error()) };
            auto document = serialize::parseUiDocument(*text, types);
            if (!document)
                return makeError(AssetLibraryErrorCode::ReadFailed, document.error(), std::format("cannot read UI document {} ('{}')", id, pathOf(assets, id)));
            return std::make_shared<serialize::UiDocument>(std::move(*document));
        },
    });
    if (!documents)
        return documents;

    auto themes = assets.registerLoader<ui::Theme>({
        .load = [&assets](assets::AssetId id) -> Loaded<ui::Theme> {
            auto text = assets.read(id);
            if (!text)
                return std::unexpected{ std::move(text.error()) };
            auto file = serialize::parseTheme(*text);
            if (!file)
                return makeError(AssetLibraryErrorCode::ReadFailed, file.error(), std::format("cannot read theme {} ('{}')", id, pathOf(assets, id)));
            auto theme = std::make_shared<ui::Theme>(std::move(file->theme));
            requestThemeAssets(assets, *theme);
            return theme;
        },
    });
    if (!themes)
        return themes;

    return assets.registerLoader<ui::Font>({
        // Rendering a font's glyphs takes long (all of Latin-1 into the atlas): a request does it on a worker, a load
        // on the calling thread
        .prepare = [&assets](assets::AssetId id) { return stagedJob(assets.store(), id,
                                                       StagedLoad<ui::Font, assets::AssetEntry, std::shared_ptr<ui::Font>>{
                                                           .source = [&assets](assets::AssetId file) -> std::expected<assets::AssetEntry, AssetLibraryError> {
                                                               const auto* entry = assets.store().find(file);
                                                               if (!entry)
                                                                   return makeError(AssetLibraryErrorCode::NotFound, std::format("no asset has the ID {}", file));
                                                               return *entry;
                                                           },
                                                           .prepare = [&store = assets.store()](const assets::AssetEntry& entry) { return makeFont(store, entry); },
                                                           // A pass-through: makeFont made the font
                                                           .upload = [](const assets::AssetEntry&, std::shared_ptr<ui::Font>& font) -> Loaded<ui::Font> { return font; },
                                                       }); },
        // Text in a broken font shows in Inter
        .fallback = [&assets](assets::AssetId id) -> std::shared_ptr<ui::Font> {
            return id != assets::engine::defaultFont ? assets.load<ui::Font>(assets::engine::defaultFont).shared() : nullptr;
        },
    });
}

void UiCanvasSystem::onUpdate(world::Registry& registry, float /*deltaSeconds*/)
{
    for (auto&& [entity, canvas] : registry.view<UiCanvas>().each())
    {
        // A document set by its ID alone (a script, the editor) has no slot yet
        if (canvas.document.id().valid() && !canvas.document.slot())
            canvas.document = m_assets.request<serialize::UiDocument>(canvas.document.id());

        auto& instance = canvas.m_instance;
        auto current = canvas.document.shared(); // Null while pending, and for a failed load (no fallback)
        if (canvas.document.id() != instance.documentId || current != instance.built)
        {
            instance.tree.reset();
            instance.documentId = canvas.document.id();
            instance.built = current;
            if (current)
                build(canvas, *current);
        }
        if (instance.tree)
        {
            // Every frame, not only after a build: a script may name an asset by ID or add a control that does
            requestControlAssets(m_assets, m_types, instance.tree->root());
            instance.tree->setScaleSettings(canvas.scaleSettings());
            instance.tree->setModal(canvas.modal);
        }
    }
    // Once the trees are this frame's, so the scripts, which run after, see what the input did to them
    if (m_input && m_input->target == &registry)
        routeInput(registry);
}

void UiCanvasSystem::routeInput(world::Registry& registry)
{
    std::vector<CanvasInputTarget> canvases;
    for (auto&& [entity, canvas] : registry.view<UiCanvas>().each())
    {
        if (canvas.tree())
            canvases.push_back({ .entity = world::Entity{ entity }, .tree = canvas.tree(), .sortOrder = canvas.sortOrder, .visible = canvas.visible });
    }
    auto routed = routeCanvasInput(canvases, m_input->frame, m_input->viewSize);
    for (auto& event : routed.events)
        std::visit([&registry](auto& each) { registry.events().emit(std::move(each)); }, event);
    m_input->consumed = {
        .pointerConsumed = routed.pointerConsumed,
        .keyboardConsumed = routed.keyboardConsumed,
        .keysConsumed = routed.keysConsumed,
        .textFocus = routed.textFocus,
        .clipboard = std::move(routed.clipboard),
    };
    m_input->target = nullptr;
    if (m_input->routed)
        m_input->routed();
}

void UiCanvasSystem::build(UiCanvas& canvas, const serialize::UiDocument& document)
{
    auto tree = serialize::instantiate(document, m_types);
    if (!tree)
    {
        // Once per document object: the next try waits for another document or a reload
        log::warn("Cannot show UI document {} on a canvas: {}", canvas.document.id(), serialize::describe(tree.error()));
        return;
    }
    canvas.m_instance.tree = std::make_unique<ui::ControlTree>(std::move(*tree));
}
}

namespace aegis::ui
{
namespace
{
// The last event of type T of the control at 'path' on the entity's canvas among those the running hook reads, or null
template<typename T>
auto lastEvent(Entity canvas, std::string_view path) -> const T*
{
    if (!canvas)
        return nullptr;
    const T* last{ nullptr };
    for (const auto& event : canvas.registry().events().readCurrent<T>())
    {
        if (event.canvas == canvas.id() && event.path == path)
            last = &event;
    }
    return last;
}
}

auto detail::findControl(Entity canvas, std::string_view path) -> Control*
{
    auto* component = canvas.tryGet<UiCanvas>();
    if (!component)
    {
        canvas.warnOnce(std::format("Cannot find the control '{}': the entity has no UiCanvas", path));
        return nullptr;
    }
    auto* tree = component->tree();
    if (!tree)
        return nullptr; // Normal until the document is loaded; a failed one is logged by whoever loads it
    auto* control = tree->find(path);
    if (!control)
        canvas.warnOnce(std::format("Cannot find the control '{}': the canvas has none at that path", path));
    return control;
}

void detail::warnOtherType(Entity canvas, std::string_view path)
{
    canvas.warnOnce(std::format("Cannot use the control '{}': it is of another type than the one asked for", path));
}

auto pressed(Entity canvas, std::string_view path) -> bool
{
    return lastEvent<ControlPressed>(canvas, path) != nullptr;
}

auto valueChanged(Entity canvas, std::string_view path) -> std::optional<float>
{
    const auto* changed = lastEvent<ControlValueChanged>(canvas, path);
    return changed ? std::optional{ changed->value } : std::nullopt;
}

auto textSubmitted(Entity canvas, std::string_view path) -> std::optional<std::string>
{
    const auto* submitted = lastEvent<ControlTextSubmitted>(canvas, path);
    return submitted ? std::optional{ submitted->text } : std::nullopt;
}

auto itemActivated(Entity canvas, std::string_view path) -> std::optional<std::int32_t>
{
    const auto* activated = lastEvent<ControlItemActivated>(canvas, path);
    return activated ? std::optional{ activated->index } : std::nullopt;
}

auto cancelled(Entity canvas) -> bool
{
    return canvas && std::ranges::contains(canvas.registry().events().readCurrent<CanvasCancelled>(), canvas.id(), &CanvasCancelled::canvas);
}
}
