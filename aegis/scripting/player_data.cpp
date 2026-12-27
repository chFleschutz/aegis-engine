module;

#include <cassert>

module aegis.scripting;

import std;
import aegis.reflect;
import aegis.world;

namespace aegis::scripting
{
void PlayerDataSaves::request(world::World& world, const reflect::TypeInfo& type)
{
    assert(isPlayerData(type) && "Cannot save player data: The type is not registered with registerPlayerData");
    auto found = std::ranges::find(m_requests, &type, &Request::type);
    if (found == m_requests.end())
        found = m_requests.insert(found, { .type = &type, .worlds = {} });
    if (!std::ranges::contains(found->worlds, &world))
        found->worlds.push_back(&world);
}

auto PlayerDataSaves::take() -> std::vector<Request>
{
    return std::exchange(m_requests, {});
}

void PlayerDataSaves::forget(const world::World& world)
{
    for (auto& request : m_requests)
        std::erase_if(request.worlds, [&world](const world::World* asked) { return asked == &world; });
}
}
