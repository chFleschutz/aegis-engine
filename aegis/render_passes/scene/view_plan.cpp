module aegis.render_passes.scene;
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
    // 0: spot and point shadow views, 1: cascades, 2: main views.
    const auto rank = [this](std::uint32_t index) {
        const auto& view = m_views[index];
        if (view.kind == ViewKind::Main)
            return 2;
        return view.tile ? 0 : 1;
    };
    m_order.reserve(m_views.size());
    for (const int wanted : { 0, 1, 2 })
    {
        for (std::uint32_t index = 0; index < m_views.size(); ++index)
        {
            if (rank(index) == wanted)
                m_order.push_back(index);
        }
    }
}

auto ViewPlan::cascadeOf(std::uint32_t index) const -> std::optional<Cascade>
{
    for (std::uint32_t main = 0; main < m_views.size(); ++main)
    {
        const auto first = m_views[main].shadow;
        if (first && index >= *first && index < *first + maxShadowCascades)
            return Cascade{ .view = main, .cascade = index - *first };
    }
    return std::nullopt;
}

auto ViewPlan::create(const Desc& desc) -> ViewPlan
{
    std::vector<View> views;
    for (const auto& main : desc.views)
        views.push_back({ .name = main.name, .extent = main.extent, .ownWorld = main.ownWorld });
    if (views.empty())
        views.push_back({ .name = std::string{ names::mainView } });
    if (!desc.shadows)
        return ViewPlan{ std::move(views) };

    const auto mainViews = static_cast<std::uint32_t>(views.size());
    for (std::uint32_t main = 0; main < mainViews; ++main)
    {
        if (views[main].ownWorld)
            continue;
        views[main].shadow = static_cast<std::uint32_t>(views.size());
        for (std::uint32_t cascade = 0; cascade < maxShadowCascades; ++cascade)
            views.push_back({ .name = shadowViewName(views[main].name, cascade), .extent = shadowMapExtent, .kind = ViewKind::Shadow });
    }
    for (std::uint32_t index = 0; index < maxShadowedSpotLights; ++index)
        views.push_back({ .name = spotShadowViewName(index), .extent = shadowTileExtent, .kind = ViewKind::Shadow, .tile = spotShadowTile(index) });
    for (std::uint32_t light = 0; light < maxShadowedPointLights; ++light)
    {
        for (std::uint32_t face = 0; face < pointShadowFaces; ++face)
            views.push_back({ .name = pointShadowViewName(light, face), .extent = shadowTileExtent, .kind = ViewKind::Shadow, .tile = pointShadowTile(light, face) });
    }
    return ViewPlan{ std::move(views) };
}

auto ViewPlan::drawsShadowAtlas() const noexcept -> bool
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
