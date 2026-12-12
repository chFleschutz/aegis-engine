module aegis.engine;

import std;
import aegis.asset_library;
import aegis.assets.data;
import aegis.assets;
import aegis.core;
import aegis.math;
import aegis.reflect;
import aegis.render_passes;
import aegis.rhi;
import aegis.serialize;
import aegis.ui;
import aegis.ui.render;
import aegis.world;

namespace aegis
{
namespace
{
// The file of the asset 'id' as bytes, or why it can't be read
auto readAsset(const AssetLibrary& assets, assets::AssetId id) -> std::expected<std::string, std::string>
{
    const auto* entry = assets.database().find(id);
    if (!entry)
        return std::unexpected{ std::format("asset {} is not in the asset database", id) };
    const auto path = assets.database().absolutePath(*entry);
    std::ifstream file{ path, std::ios::binary };
    if (!file)
        return std::unexpected{ std::format("cannot open '{}'", path.generic_string()) };
    return std::string{ std::istreambuf_iterator<char>{ file }, std::istreambuf_iterator<char>{} };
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
auto canvasEvent(const CanvasInputTarget& canvas, const ui::ControlEvent& event) -> CanvasEvent
{
    const auto* control = canvas.tree->find(event.control);
    auto path = control ? controlPath(*control) : std::string{};
    switch (event.kind)
    {
    case ui::ControlEventKind::Pressed: return ControlPressed{ .canvas = canvas.entity, .control = event.control, .path = std::move(path) };
    case ui::ControlEventKind::ValueChanged:
        return ControlValueChanged{ .canvas = canvas.entity, .control = event.control, .path = std::move(path), .value = event.value };
    case ui::ControlEventKind::Cancel: return CanvasCancelled{ .canvas = canvas.entity };
    }
    std::unreachable();
}

// Requests what 'control' and its subtree name by an ID without a slot: what their fields name (a theme, a texture),
// through each control's registered type, and the fonts and textures of their theme overrides
void requestControlAssets(AssetLibrary& assets, const reflect::TypeRegistry& types, ui::Control& control)
{
    if (const auto* type = types.find(std::type_index{ typeid(control) }))
        assets.resolve(*type, dynamic_cast<void*>(&control), types); // The fields take the most derived object
    requestStateAssets(assets, control.themeOverrides());
    for (const auto& child : control.children())
        requestControlAssets(assets, types, *child);
}
}

auto controlPath(const ui::Control& control) -> std::string
{
    std::vector<const std::string*> names;
    for (const auto* each = &control; each->parent(); each = each->parent())
        names.push_back(&each->name());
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
        ui::InputFrame own = frame;
        own.cursor = treeCursor(frame.cursor, *canvas->tree, viewSize);
        if (result.pointerConsumed)
        {
            own.cursor.reset();
            own.primaryDown = false;
            own.primaryPressed = false;
            own.primaryReleased = false;
        }
        if (result.keyboardConsumed)
        {
            own.keysPressed = ui::InputKey::None;
            own.shiftDown = false;
        }
        const auto handled = canvas->tree->handleInput(own);
        result.pointerConsumed = result.pointerConsumed || handled.pointerConsumed;
        result.keyboardConsumed = result.keyboardConsumed || handled.keyboardConsumed;
        for (const auto& event : handled.events)
            result.events.push_back(canvasEvent(*canvas, event));
    }
    return result;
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
            auto text = readAsset(assets, id);
            if (!text)
                return std::unexpected{ std::move(text.error()) };
            auto document = serialize::parseUiDocument(*text, types);
            if (!document)
                return std::unexpected{ std::format("cannot read UI document {}: {}", id, serialize::describe(document.error())) };
            return std::make_shared<serialize::UiDocument>(std::move(*document));
        },
    });
    if (!documents)
        return documents;

    auto themes = assets.registerLoader<ui::Theme>({
        .load = [&assets](assets::AssetId id) -> Loaded<ui::Theme> {
            auto text = readAsset(assets, id);
            if (!text)
                return std::unexpected{ std::move(text.error()) };
            auto file = serialize::parseTheme(*text);
            if (!file)
                return std::unexpected{ std::format("cannot read theme {}: {}", id, serialize::describe(file.error())) };
            auto theme = std::make_shared<ui::Theme>(std::move(file->theme));
            requestThemeAssets(assets, *theme);
            return theme;
        },
    });
    if (!themes)
        return themes;

    return assets.registerLoader<ui::Font>({
        .load = [&assets](assets::AssetId id) -> Loaded<ui::Font> {
            auto bytes = readAsset(assets, id);
            if (!bytes)
                return std::unexpected{ std::move(bytes.error()) };
            std::vector<std::byte> ttf(bytes->size());
            std::ranges::transform(*bytes, ttf.begin(), [](char c) { return static_cast<std::byte>(c); });
            auto font = ui::Font::create(std::move(ttf));
            if (!font)
                return std::unexpected{ std::format("cannot read font {}: {}", id, ui::describe(font.error())) };
            return *std::move(font);
        },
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
    m_input->consumed = { .pointerConsumed = routed.pointerConsumed, .keyboardConsumed = routed.keyboardConsumed };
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
    requestControlAssets(m_assets, m_types, tree->root());
    canvas.m_instance.tree = std::make_unique<ui::ControlTree>(std::move(*tree));
}

auto CanvasFrameBuilder::build(world::Registry& registry, const render_passes::ViewPlan& views, rhi::Extent2D output, float contentScale)
    -> const ui::CanvasFrame&
{
    m_frame.views.clear();
    m_frame.textures.clear();
    m_used = 0;

    struct Shown
    {
        std::int32_t sortOrder;
        std::underlying_type_t<entt::entity> entity;
        ui::ControlTree* tree;
    };
    std::vector<Shown> shown;
    for (auto&& [entity, canvas] : registry.view<UiCanvas>().each())
    {
        if (canvas.visible && canvas.tree())
            shown.push_back({ .sortOrder = canvas.sortOrder, .entity = std::to_underlying(entity), .tree = canvas.tree() });
    }
    if (shown.empty())
        return m_frame;
    std::ranges::sort(shown, {}, [](const Shown& each) { return std::pair{ each.sortOrder, each.entity }; });

    const auto all = views.views();
    for (std::uint32_t index = 0; index < all.size(); ++index)
    {
        if (all[index].kind != render_passes::ViewKind::Main)
            continue;
        const auto extent = all[index].extent.value_or(output);
        const math::Float2 size{ static_cast<float>(extent.x), static_cast<float>(extent.y) };
        auto& lists = m_frame.views[index];
        for (const auto& canvas : shown)
        {
            // Laid out per view, so each view draws the tree at its own extent
            canvas.tree->layout(size, contentScale);
            auto& list = nextList();
            canvas.tree->draw(list);
            if (list.commands().empty())
                continue;
            addTextures(list);
            lists.push_back(&list);
        }
    }
    return m_frame;
}

auto CanvasFrameBuilder::nextList() -> ui::DrawList&
{
    if (m_used == m_lists.size())
    {
        // KeepAspect and Center texture rects need the texture's size, which only the device knows
        m_lists.push_back(std::make_unique<ui::DrawList>([device = m_device](const assets::AssetRef<assets::Texture>& texture) -> std::optional<math::Float2> {
            const auto* loaded = texture.get();
            if (!loaded)
                return std::nullopt;
            const auto extent = device->get(loaded->image()).extent();
            return math::Float2{ static_cast<float>(extent.x), static_cast<float>(extent.y) };
        }));
    }
    auto& list = *m_lists[m_used++];
    list.clear();
    return list;
}

void CanvasFrameBuilder::addTextures(const ui::DrawList& list)
{
    for (const auto& command : list.commands())
    {
        const assets::Texture* texture = nullptr;
        if (const auto* drawn = std::get_if<ui::DrawTexture>(&command))
            texture = drawn->texture.get();
        else if (const auto* box = std::get_if<ui::DrawStyleBox>(&command))
        {
            if (const auto* textured = std::get_if<ui::TextureStyleBox>(&box->box))
                texture = textured->texture.get();
        }
        if (!texture || m_frame.textures.contains(texture))
            continue;
        const auto extent = m_device->get(texture->image()).extent();
        m_frame.textures.emplace(texture, ui::CanvasTexture{
                                              .descriptor = texture->sampledDescriptor(),
                                              .size = { static_cast<float>(extent.x), static_cast<float>(extent.y) },
                                          });
    }
}
}
