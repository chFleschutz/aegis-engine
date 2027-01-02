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

auto Script::input() const -> const platform::InputState&
{
    static const platform::InputState nothingDown;
    const auto* system = world().context<ScriptSystem>();
    return system ? system->currentInput() : nothingDown;
}

void Script::setCursorMode(platform::CursorMode mode) const
{
    const auto* system = world().context<ScriptSystem>();
    if (auto* cursor = system ? system->cursor() : nullptr)
        cursor->setCursorMode(mode);
}

void Script::setTimeScale(float scale) const
{
    auto* owner = world().context<world::World>();
    if (!owner)
    {
        log::warn("Cannot set the time scale: the registry belongs to no world");
        return;
    }
    owner->setTimeScale(scale);
}

auto Script::create(std::string_view name, const Transform& transform) const -> Entity
{
    auto& registry = world();
    return Entity{ registry, registry.create(std::string{ name }, transform.location, transform.rotation, transform.scale) };
}

auto Script::spawn(assets::AssetId scene, Entity parent, const Transform& transform) const -> Entity
{
    auto& registry = world();
    const Entity none{ registry, {} };
    auto* owner = registry.context<world::World>();
    auto* spawner = registry.context<Spawner>();
    if (!owner || !spawner)
    {
        log::warn("Cannot spawn scene {}: the world has no spawner", scene);
        return none;
    }
    if (parent.id() && !registry.valid(parent)) // A parent that is gone is no null one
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
    registry.get<Transform>(*holder) = transform;
    registry.markStaticDirty(*holder);
    return Entity{ registry, *holder };
}

void Script::saveGame(std::string_view slot) const
{
    auto& registry = world();
    auto refuse = [&](std::string message) {
        registry.events().emit(SaveGameFinished{ .slot = std::string{ slot }, .load = false, .ok = false, .message = std::move(message) });
    };
    if (auto checked = checkSlotName(slot); !checked)
        return refuse(std::move(checked.error()));
    auto* owner = registry.context<world::World>();
    auto* saves = registry.context<SaveGames>();
    if (!owner || !saves)
        return refuse("the world cannot save games");
    saves->queueSave(*owner, std::string{ slot });
}

void Script::loadGame(std::string_view slot) const
{
    auto& registry = world();
    auto refuse = [&](std::string message) {
        registry.events().emit(SaveGameFinished{ .slot = std::string{ slot }, .load = true, .ok = false, .message = std::move(message) });
    };
    if (auto checked = checkSlotName(slot); !checked)
        return refuse(std::move(checked.error()));
    auto* owner = registry.context<world::World>();
    auto* saves = registry.context<SaveGames>();
    if (!owner || !saves)
        return refuse("the world cannot load games");
    saves->requestLoad(*owner, std::string{ slot });
}

void Script::loadScene(assets::AssetId scene) const
{
    auto& registry = world();
    auto* owner = registry.context<world::World>();
    auto* changes = registry.context<SceneChanges>();
    if (!owner || !changes)
    {
        log::warn("Cannot load scene {}: the world cannot change its scene", scene);
        return;
    }
    changes->requestScene(*owner, scene);
}

auto Script::scene() const -> std::optional<assets::AssetId>
{
    auto& registry = world();
    const auto* owner = registry.context<world::World>();
    const auto* changes = registry.context<SceneChanges>();
    return owner && changes ? changes->scene(*owner) : std::nullopt;
}

void Script::quit() const
{
    auto& registry = world();
    auto* owner = registry.context<world::World>();
    auto* changes = registry.context<SceneChanges>();
    if (!owner || !changes)
    {
        log::warn("Cannot quit: the world cannot end the game");
        return;
    }
    changes->requestQuit(*owner);
}

void Script::requestSave(const reflect::TypeInfo& type) const
{
    auto& registry = world();
    auto* owner = registry.context<world::World>();
    auto* saves = registry.context<PlayerDataSaves>();
    if (!owner || !saves)
    {
        registry.events().emit(PlayerDataSaved{ .type = type.name, .ok = false, .message = "the world cannot save player data" });
        return;
    }
    saves->request(*owner, type);
}

void Script::applyPlayerSettings() const
{
    auto* requests = world().context<PlayerSettingsRequests>();
    if (!requests)
    {
        log::warn("Cannot apply the player's settings: the world has no engine that applies them");
        return;
    }
    requests->request();
}

void Script::setActionBindings(std::string_view name, std::vector<platform::InputSource> sources) const
{
    requestBindings(world(), InputBindingRequests::SetAction{ .name = std::string{ name }, .sources = std::move(sources) });
}

void Script::setAxisBindings(std::string_view name, std::vector<platform::AxisBinding> bindings) const
{
    requestBindings(world(), InputBindingRequests::SetAxis{ .name = std::string{ name }, .bindings = std::move(bindings) });
}

void Script::resetInputBindings() const
{
    requestBindings(world(), InputBindingRequests::Reset{});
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

auto attachScriptOfType(const Entity& entity, std::type_index type) -> Script*
{
    if (!entity)
    {
        entity.warnOnce("Cannot add a script: the entity is null or gone");
        return nullptr;
    }
    // The ScriptSystem ends all scripts of an entity in one go, so one that has ended means that the entity goes
    const auto* scripts = entity.tryGet<Scripts>();
    if (scripts && std::ranges::contains(scripts->entries, ScriptEntry::State::Destroyed, &ScriptEntry::state))
    {
        entity.warnOnce("Cannot add a script: the entity is being destroyed");
        return nullptr;
    }
    auto& registry = entity.registry();
    const auto* types = registry.context<const reflect::TypeRegistry>();
    if (!types)
    {
        world::warnOnce(registry, {}, "Cannot add a script: the world has no type registry");
        return nullptr;
    }
    const auto* info = types->find(type);
    if (!info)
    {
        entity.warnOnce(std::format("Cannot add the script {}: its type is not registered", type.name()));
        return nullptr;
    }
    const auto attached = attachScript(registry, *types, entity, info->name);
    if (!attached)
    {
        entity.warnOnce(std::format("Cannot add the script {}: {}", info->name, reflect::describe(attached.error())));
        return nullptr;
    }
    return *attached;
}
}
