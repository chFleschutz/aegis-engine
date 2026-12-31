module aegis.engine;

import std;
import aegis.assets;
import aegis.math;
import aegis.render_passes;
import aegis.rhi;
import aegis.ui;
import aegis.ui.render;
import aegis.world;
import :canvas_frames;

namespace aegis
{
auto canvasLayoutOrder(const render_passes::ViewPlan& views, std::string_view gameView) -> std::vector<std::uint32_t>
{
    std::vector<std::uint32_t> order;
    const auto all = views.views();
    for (std::uint32_t index = 0; index < all.size(); ++index)
    {
        if (all[index].kind == render_passes::ViewKind::Main && !all[index].ownWorld)
            order.push_back(index);
    }
    const auto game = std::ranges::find_if(order, [&](std::uint32_t index) { return all[index].name == gameView; });
    if (game != order.end())
        std::ranges::rotate(game, game + 1, order.end());
    return order;
}

auto CanvasFrameBuilder::build(world::Registry& registry, const CanvasFilter& filter, const render_passes::ViewPlan& views, std::string_view gameView,
    rhi::Extent2D output, float contentScale, std::span<const OtherView> others) -> const ui::CanvasFrame&
{
    m_frame.views.clear();
    m_frame.textures.clear();
    m_used = 0;

    auto order = canvasLayoutOrder(views, gameView);
    std::erase_if(order, [&](std::uint32_t index) { return std::ranges::contains(others, index, &OtherView::view); });
    add(registry, filter, views, order, output, contentScale);
    for (const auto& other : others)
    {
        if (other.registry)
            add(*other.registry, {}, views, std::array{ other.view }, output, contentScale);
    }
    return m_frame;
}

void CanvasFrameBuilder::add(world::Registry& registry, const CanvasFilter& filter, const render_passes::ViewPlan& views,
    std::span<const std::uint32_t> order, rhi::Extent2D output, float contentScale)
{
    struct Shown
    {
        std::int32_t sortOrder;
        std::underlying_type_t<entt::entity> entity;
        ui::ControlTree* tree;
    };
    std::vector<Shown> shown;
    for (auto&& [entity, canvas] : registry.view<UiCanvas>().each())
    {
        if (filter.shows(world::Entity{ entity }, canvas.visible) && canvas.tree())
            shown.push_back({ .sortOrder = canvas.sortOrder, .entity = std::to_underlying(entity), .tree = canvas.tree() });
    }
    if (shown.empty())
        return;
    std::ranges::sort(shown, {}, [](const Shown& each) { return std::pair{ each.sortOrder, each.entity }; });

    for (const auto index : order)
    {
        const auto extent = views.view(index).extent.value_or(output);
        const math::Float2 size{ static_cast<float>(extent.x), static_cast<float>(extent.y) };
        auto& lists = m_frame.views[index];
        for (const auto& canvas : shown)
        {
            // Laid out per view, so each view draws the tree at its own extent; the game view's layout stays for input
            canvas.tree->layout(size, contentScale);
            auto& list = nextList();
            canvas.tree->draw(list);
            if (list.commands().empty())
                continue;
            addTextures(list);
            lists.push_back(&list);
        }
    }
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
