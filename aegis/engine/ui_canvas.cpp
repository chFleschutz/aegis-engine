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

// Requests the fonts and textures 'theme' names by an ID without a slot
void requestThemeAssets(AssetLibrary& assets, ui::Theme& theme)
{
    for (auto& [name, entry] : theme.entries)
    {
        for (auto& properties : entry.properties.states)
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
}

// Requests what 'control' and its subtree name by an ID without a slot (a theme, a texture), through each control's
// registered type
void requestControlAssets(AssetLibrary& assets, const reflect::TypeRegistry& types, ui::Control& control)
{
    if (const auto* type = types.find(std::type_index{ typeid(control) }))
        assets.resolve(*type, dynamic_cast<void*>(&control), types); // The fields take the most derived object
    for (const auto& child : control.children())
        requestControlAssets(assets, types, *child);
}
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
