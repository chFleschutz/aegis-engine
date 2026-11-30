module aegis.render_passes;
import std;

namespace aegis::render_passes
{
ViewPlan::ViewPlan() :
    ViewPlan{ create({}) }
{
}

ViewPlan::ViewPlan(std::vector<View> views) :
    m_views{ std::move(views) }
{
    m_order.reserve(m_views.size());
    for (const bool tiled : { true, false })
    {
        for (std::uint32_t index = 0; index < m_views.size(); ++index)
        {
            if (m_views[index].tile.has_value() == tiled)
                m_order.push_back(index);
        }
    }
}

auto ViewPlan::create(const Desc& desc) -> ViewPlan
{
    std::vector<View> views;
    for (const auto& main : desc.views)
        views.push_back({ .name = main.name, .extent = main.extent });
    if (views.empty())
        views.push_back({ .name = std::string{ names::mainView } });
    if (!desc.shadows)
        return ViewPlan{ std::move(views) };

    const auto mainViews = static_cast<std::uint32_t>(views.size());
    for (std::uint32_t main = 0; main < mainViews; ++main)
    {
        views[main].shadow = static_cast<std::uint32_t>(views.size());
        for (std::uint32_t cascade = 0; cascade < maxShadowCascades; ++cascade)
            views.push_back({ .name = shadowViewName(views[main].name, cascade), .extent = shadowMapExtent, .kind = ViewKind::Shadow });
    }
    for (std::uint32_t index = 0; index < maxShadowedSpotLights; ++index)
        views.push_back({ .name = spotShadowViewName(index), .extent = spotShadowTileExtent, .kind = ViewKind::Shadow, .tile = spotShadowTile(index) });
    return ViewPlan{ std::move(views) };
}

auto ViewPlan::drawsSpotShadows() const noexcept -> bool
{
    return std::ranges::any_of(m_views, [](const View& view) { return view.tile.has_value(); });
}

auto ViewPlan::sceneViews() const -> std::vector<FrameScene::View>
{
    std::vector<FrameScene::View> sceneViews;
    sceneViews.reserve(m_views.size());
    for (const auto& view : m_views)
        sceneViews.push_back({ .name = view.name, .extent = view.extent, .kind = view.kind, .shadow = view.shadow, .tile = view.tile });
    return sceneViews;
}
}
