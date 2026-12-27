module;

#include <cassert>

module aegis.scripting;

import std;
import aegis.assets.data;
import aegis.core;
import aegis.platform;
import aegis.reflect;
import aegis.world;

namespace aegis::scripting
{
namespace
{
void requestBindings(world::Registry& registry, InputBindingRequests::Request request)
{
    auto* requests = registry.context<InputBindingRequests>();
    if (!requests)
    {
        log::warn("Cannot change the input's bindings: the world has no engine that changes them");
        return;
    }
    requests->request(std::move(request));
}
}

auto ScriptContext::spawn(assets::AssetId scene, world::Entity parent, const Transform& transform) const -> StableId
{
    auto* owner = m_registry.context<world::World>();
    if (!owner || !m_registry.context<Spawner>())
    {
        log::warn("Cannot spawn scene {}: the world has no spawner", scene);
        return StableId{};
    }
    if (parent && !m_registry.valid(parent))
    {
        log::warn("Cannot spawn scene {}: its parent is not alive", scene);
        return StableId{};
    }

    const std::uint64_t holderId = m_registry.unusedId();
    owner->defer([owner, scene, parent, transform, holderId](world::Registry& registry) {
        if (parent && !registry.valid(parent))
        {
            log::warn("Spawning scene {} skipped: its parent was destroyed", scene);
            return;
        }
        auto* spawner = registry.context<Spawner>();
        if (!spawner)
        {
            log::warn("Spawning scene {} skipped: the world has no spawner", scene);
            return;
        }
        auto holder = spawner->spawn(*owner, scene, parent, holderId);
        if (!holder)
        {
            log::warn("Spawning scene {} failed: {}", scene, holder.error());
            return;
        }
        registry.get<Transform>(*holder) = transform;
        registry.markStaticDirty(*holder);
    });
    return StableId{ holderId };
}

auto ScriptContext::saveGame(std::string_view slot) const -> void
{
    auto refuse = [&](std::string message) {
        m_registry.events().emit(SaveGameFinished{ .slot = std::string{ slot }, .load = false, .ok = false, .message = std::move(message) });
    };
    if (auto checked = checkSlotName(slot); !checked)
        return refuse(std::move(checked.error()));
    auto* owner = m_registry.context<world::World>();
    auto* saves = m_registry.context<SaveGames>();
    if (!owner || !saves)
        return refuse("the world cannot save games");
    saves->queueSave(*owner, std::string{ slot });
}

auto ScriptContext::loadGame(std::string_view slot) const -> void
{
    auto refuse = [&](std::string message) {
        m_registry.events().emit(SaveGameFinished{ .slot = std::string{ slot }, .load = true, .ok = false, .message = std::move(message) });
    };
    if (auto checked = checkSlotName(slot); !checked)
        return refuse(std::move(checked.error()));
    auto* owner = m_registry.context<world::World>();
    auto* saves = m_registry.context<SaveGames>();
    if (!owner || !saves)
        return refuse("the world cannot load games");
    saves->requestLoad(*owner, std::string{ slot });
}

auto ScriptContext::savePlayerData(const reflect::TypeInfo& type) const -> void
{
    auto* owner = m_registry.context<world::World>();
    auto* saves = m_registry.context<PlayerDataSaves>();
    if (!owner || !saves)
    {
        m_registry.events().emit(PlayerDataSaved{ .type = type.name, .ok = false, .message = "the world cannot save player data" });
        return;
    }
    saves->request(*owner, type);
}

auto ScriptContext::applyPlayerSettings() const -> void
{
    auto* requests = m_registry.context<PlayerSettingsRequests>();
    if (!requests)
    {
        log::warn("Cannot apply the player's settings: the world has no engine that applies them");
        return;
    }
    requests->request();
}

auto ScriptContext::setActionBindings(std::string_view name, std::vector<platform::InputSource> sources) const -> void
{
    requestBindings(m_registry, InputBindingRequests::SetAction{ .name = std::string{ name }, .sources = std::move(sources) });
}

auto ScriptContext::setAxisBindings(std::string_view name, std::vector<platform::AxisBinding> bindings) const -> void
{
    requestBindings(m_registry, InputBindingRequests::SetAxis{ .name = std::string{ name }, .bindings = std::move(bindings) });
}

auto ScriptContext::resetInputBindings() const -> void
{
    requestBindings(m_registry, InputBindingRequests::Reset{});
}

auto ScriptContext::loadScene(assets::AssetId scene) const -> void
{
    auto* owner = m_registry.context<world::World>();
    auto* changes = m_registry.context<SceneChanges>();
    if (!owner || !changes)
    {
        log::warn("Cannot load scene {}: the world cannot change its scene", scene);
        return;
    }
    changes->requestScene(*owner, scene);
}

auto ScriptContext::scene() const -> std::optional<assets::AssetId>
{
    const auto* owner = m_registry.context<world::World>();
    const auto* changes = m_registry.context<SceneChanges>();
    return owner && changes ? changes->scene(*owner) : std::nullopt;
}

auto ScriptContext::quit() const -> void
{
    auto* owner = m_registry.context<world::World>();
    auto* changes = m_registry.context<SceneChanges>();
    if (!owner || !changes)
    {
        log::warn("Cannot quit: the world cannot end the game");
        return;
    }
    changes->requestQuit(*owner);
}

auto ScriptContext::setTimeScale(float scale) const -> void
{
    auto* owner = m_registry.context<world::World>();
    if (!owner)
    {
        log::warn("Cannot set the time scale: the registry belongs to no world");
        return;
    }
    owner->setTimeScale(scale);
}

auto ScriptContext::destroy(world::Entity entity) const -> void
{
    auto* owner = m_registry.context<world::World>();
    if (!owner)
    {
        log::warn("Cannot destroy an entity: the registry belongs to no world");
        return;
    }
    owner->defer([entity](world::Registry& registry) {
        if (registry.valid(entity))
            registry.destroySubtree(entity);
    });
}

auto attachScript(world::Registry& registry, const reflect::TypeRegistry& types, world::Entity entity, std::string_view name)
    -> std::expected<Script*, reflect::Error>
{
    assert(registry.valid(entity) && "Cannot attach a script: Entity is not valid");

    const reflect::TypeInfo* info = types.find(name);
    if (!info)
        return reflect::makeError(reflect::ErrorCode::UnknownType, std::format("no script named '{}' is registered", name));
    if (info->category != reflect::TypeCategory::Script)
        return reflect::makeError(reflect::ErrorCode::WrongCategory, std::format("'{}' is not a script", name));

    auto created = info->create();
    if (!created)
        return std::unexpected{ created.error() };

    Script* base = info->as<Script>(created->get());
    if (!base)
        return reflect::makeError(reflect::ErrorCode::WrongCategory, std::format("'{}' was not registered with registerScript", name));
    auto script = std::shared_ptr<Script>{ *created, base };
    Script* result = script.get();
    registry.getOrAdd<Scripts>(entity).entries.push_back({ .name = info->name, .script = std::move(script), .object = created->get() });
    return result;
}
}
