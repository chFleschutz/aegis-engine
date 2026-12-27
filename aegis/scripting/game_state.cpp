module;

#include <cassert>

module aegis.scripting;

import std;
import aegis.reflect;

namespace aegis::scripting
{
namespace
{
auto createInstance(const reflect::TypeInfo& type) -> std::shared_ptr<void>
{
    auto created = type.create();
    assert(created && "Cannot create game state: TypeRegistry::gameState takes default-constructible types only");
    return std::move(*created);
}
}

auto isPlayerData(const reflect::TypeInfo& type) -> bool
{
    return type.attachment<KeptInFile>() != nullptr;
}

auto checkPlayerDataName(std::string_view name) -> std::expected<void, reflect::Error>
{
    if (const auto checked = checkSlotName(name); !checked)
        return reflect::makeError(reflect::ErrorCode::InvalidName, std::format("player data is kept in a file of its name, as a save slot is: {}", checked.error()));
    const auto lower = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; };
    if (std::ranges::equal(name, inputBindingsFileName, {}, lower))
        return reflect::makeError(reflect::ErrorCode::InvalidName, std::format("player data can't be named '{}': the file '{}.json' keeps the player's input bindings", name, inputBindingsFileName));
    return {};
}

GameState::GameState(const reflect::TypeRegistry& types)
{
    for (const auto* type : types.types())
    {
        if (type->category == reflect::TypeCategory::GameState)
            m_instances.push_back({ .type = type, .object = nullptr });
    }
    reset();
}

auto GameState::findInstance(std::type_index type) const -> const Instance*
{
    const auto found = std::ranges::find(m_instances, type, [](const Instance& instance) { return instance.type->type; });
    return found != m_instances.end() ? &*found : nullptr;
}

auto GameState::find(std::type_index type) -> void*
{
    const auto* instance = findInstance(type);
    return instance ? instance->object.get() : nullptr;
}

auto GameState::playerDataType(std::type_index type) const -> const reflect::TypeInfo*
{
    const auto* instance = findInstance(type);
    return instance && isPlayerData(*instance->type) ? instance->type : nullptr;
}

auto GameState::playerDataRead(std::type_index type) const -> bool
{
    const auto* instance = findInstance(type);
    return instance && instance->read;
}

void GameState::readPlayerData(const PlayerDataReader& read)
{
    for (auto& instance : m_instances)
    {
        if (!isPlayerData(*instance.type))
            continue;
        instance.object = createInstance(*instance.type);
        instance.read = read(*instance.type, instance.object.get());
        if (!instance.read)
            instance.object = createInstance(*instance.type); // The reader may have set some fields before it failed
    }
}

void GameState::reset()
{
    for (auto& instance : m_instances)
    {
        instance.object = createInstance(*instance.type);
        instance.read = false;
    }
}

void GameState::forEach(const std::function<void(const reflect::TypeInfo& type, void* object)>& visit)
{
    for (const auto& instance : m_instances)
        visit(*instance.type, instance.object.get());
}
}
