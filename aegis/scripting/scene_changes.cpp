module aegis.scripting;

import std;
import aegis.assets.data;
import aegis.world;

namespace aegis::scripting
{
void SceneChanges::requestScene(world::World& world, assets::AssetId scene)
{
    if (const auto found = std::ranges::find(m_requests, &world, &SceneRequest::world); found != m_requests.end())
        found->scene = scene;
    else
        m_requests.push_back({ .world = &world, .scene = scene });
}

auto SceneChanges::takeSceneRequests() -> std::vector<SceneRequest>
{
    return std::exchange(m_requests, {});
}

void SceneChanges::requestQuit(world::World& world)
{
    if (!std::ranges::contains(m_quits, &world))
        m_quits.push_back(&world);
}

auto SceneChanges::takeQuits() -> std::vector<world::World*>
{
    return std::exchange(m_quits, {});
}

void SceneChanges::setScene(const world::World& world, std::optional<assets::AssetId> scene)
{
    if (scene)
        m_scenes.insert_or_assign(&world, *scene);
    else
        m_scenes.erase(&world);
}

auto SceneChanges::scene(const world::World& world) const -> std::optional<assets::AssetId>
{
    const auto found = m_scenes.find(&world);
    return found != m_scenes.end() ? std::optional{ found->second } : std::nullopt;
}

void SceneChanges::forget(const world::World& world)
{
    std::erase_if(m_requests, [&world](const SceneRequest& request) { return request.world == &world; });
    std::erase_if(m_quits, [&world](const world::World* asked) { return asked == &world; });
    m_scenes.erase(&world);
}
}
