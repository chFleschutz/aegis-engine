module;

#include <cassert>

module aegis.scripting;

import std;
import aegis.reflect;

namespace aegis::scripting
{
GameState::GameState(const reflect::TypeRegistry& types)
{
    for (const auto* type : types.types())
    {
        if (type->category == reflect::TypeCategory::GameState)
            m_instances.push_back({ .type = type, .object = nullptr });
    }
    reset();
}

auto GameState::find(std::type_index type) -> void*
{
    const auto found = std::ranges::find(m_instances, type, [](const Instance& instance) { return instance.type->type; });
    return found != m_instances.end() ? found->object.get() : nullptr;
}

void GameState::reset()
{
    for (auto& instance : m_instances)
    {
        auto created = instance.type->create();
        assert(created && "Cannot create game state: TypeRegistry::gameState takes default-constructible types only");
        instance.object = std::move(*created);
    }
}

void GameState::forEach(const std::function<void(const reflect::TypeInfo& type, void* object)>& visit)
{
    for (const auto& instance : m_instances)
        visit(*instance.type, instance.object.get());
}
}
