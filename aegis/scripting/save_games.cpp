module aegis.scripting;

import std;
import aegis.world;

namespace aegis::scripting
{
auto checkSlotName(std::string_view slot) -> std::expected<void, std::string>
{
    if (slot.empty() || slot.size() > maxSlotNameLength)
        return std::unexpected{ std::format("a save slot name has 1 to {} characters, '{}' has {}", maxSlotNameLength, slot, slot.size()) };
    const auto allowed = [](char c) {
        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
    };
    if (!std::ranges::all_of(slot, allowed))
        return std::unexpected{ std::format("a save slot name has only the characters A-Z, a-z, 0-9, _ and -, '{}' has others", slot) };
    return {};
}

void SaveGames::queueSave(world::World& world, std::string slot)
{
    const std::uint64_t id = m_nextId++;
    m_saves.push_back({ .world = &world, .id = id, .slot = slot });
    world.defer([this, owner = &world, id, slot = std::move(slot)](world::Registry& registry) {
        std::erase_if(m_saves, [id](const QueuedSave& queued) { return queued.id == id; });
        auto saved = save(*owner, slot);
        registry.events().emit(SaveGameFinished{
            .slot = slot,
            .load = false,
            .ok = saved.has_value(),
            .message = saved ? std::string{} : std::move(saved.error()),
        });
    });
}

auto SaveGames::queuedSaves(const world::World& world) const -> std::size_t
{
    return static_cast<std::size_t>(std::ranges::count(m_saves, &world, &QueuedSave::world));
}

void SaveGames::dropQueuedSaves(world::World& world)
{
    for (const auto& queued : m_saves)
    {
        if (queued.world == &world)
            world.registry().events().emit(SaveGameFinished{ .slot = queued.slot, .load = false, .ok = false, .message = "dropped by a load" });
    }
    std::erase_if(m_saves, [&world](const QueuedSave& queued) { return queued.world == &world; });
}

void SaveGames::requestLoad(world::World& world, std::string slot)
{
    if (const auto found = std::ranges::find(m_loads, &world, &LoadRequest::world); found != m_loads.end())
        found->slot = std::move(slot);
    else
        m_loads.push_back({ .world = &world, .slot = std::move(slot) });
}

auto SaveGames::takeLoads() -> std::vector<LoadRequest>
{
    return std::exchange(m_loads, {});
}

void SaveGames::forget(const world::World& world)
{
    std::erase_if(m_saves, [&world](const QueuedSave& queued) { return queued.world == &world; });
    std::erase_if(m_loads, [&world](const LoadRequest& load) { return load.world == &world; });
}
}
