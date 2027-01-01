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

auto ScriptContext::spawn(assets::AssetId scene, world::Entity parent, const Transform& transform) const -> Entity
{
    const Entity none{ m_registry, {} };
    auto* owner = m_registry.context<world::World>();
    auto* spawner = m_registry.context<Spawner>();
    if (!owner || !spawner)
    {
        log::warn("Cannot spawn scene {}: the world has no spawner", scene);
        return none;
    }
    if (parent && !m_registry.valid(parent))
    {
        log::warn("Cannot spawn scene {}: its parent is not alive", scene);
        return none;
    }

    const auto holder = spawner->spawn(*owner, scene, parent);
    if (!holder)
    {
        log::warn("Cannot spawn scene {}: {}", scene, holder.error());
        return none;
    }
    m_registry.get<Transform>(*holder) = transform;
    m_registry.markStaticDirty(*holder);
    return Entity{ m_registry, *holder };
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
    Entity{ m_registry, entity }.destroy();
}

auto Script::makeContext() const -> ScriptContext
{
    static const platform::InputState nothingDown;
    auto& registry = world();
    const auto* system = registry.context<ScriptSystem>();
    return ScriptContext{ registry, m_entity, system ? system->currentInput() : nothingDown, system ? system->cursor() : nullptr };
}

auto Script::input() const -> const platform::InputState&
{
    return makeContext().input();
}

void Script::setCursorMode(platform::CursorMode mode) const
{
    makeContext().setCursorMode(mode);
}

void Script::setTimeScale(float scale) const
{
    makeContext().setTimeScale(scale);
}

auto Script::create(std::string_view name, const Transform& transform) const -> Entity
{
    auto& registry = world();
    return Entity{ registry, registry.create(std::string{ name }, transform.location, transform.rotation, transform.scale) };
}

auto Script::spawn(assets::AssetId scene, Entity parent, const Transform& transform) const -> Entity
{
    return makeContext().spawn(scene, parent, transform);
}

void Script::saveGame(std::string_view slot) const
{
    makeContext().saveGame(slot);
}

void Script::loadGame(std::string_view slot) const
{
    makeContext().loadGame(slot);
}

void Script::loadScene(assets::AssetId scene) const
{
    makeContext().loadScene(scene);
}

auto Script::scene() const -> std::optional<assets::AssetId>
{
    return makeContext().scene();
}

void Script::quit() const
{
    makeContext().quit();
}

void Script::applyPlayerSettings() const
{
    makeContext().applyPlayerSettings();
}

void Script::setActionBindings(std::string_view name, std::vector<platform::InputSource> sources) const
{
    makeContext().setActionBindings(name, std::move(sources));
}

void Script::setAxisBindings(std::string_view name, std::vector<platform::AxisBinding> bindings) const
{
    makeContext().setAxisBindings(name, std::move(bindings));
}

void Script::resetInputBindings() const
{
    makeContext().resetInputBindings();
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

    const auto needed = types.neededComponents(*info);
    if (!needed)
        return std::unexpected{ needed.error() };

    auto created = info->create();
    if (!created)
        return std::unexpected{ created.error() };

    Script* base = info->as<Script>(created->get());
    if (!base)
        return reflect::makeError(reflect::ErrorCode::WrongCategory, std::format("'{}' was not registered with registerScript", name));
    auto script = std::shared_ptr<Script>{ *created, base };
    Script* result = script.get();
    result->m_entity = Entity{ registry, entity };
    ScriptEntry entry{ .name = info->name, .script = std::move(script), .object = created->get() };
    for (const auto* component : *needed)
        entry.needs.push_back({ .component = component->name, .find = component->attachment<world::ComponentStorage>()->find });
    registry.getOrAdd<Scripts>(entity).entries.push_back(std::move(entry));
    return result;
}
}
