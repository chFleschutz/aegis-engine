module;

#include <cassert>

module aegis.engine;

import std;
import aegis.core;
import aegis.platform;
import aegis.project_file;
import aegis.reflect;
import aegis.scripting;
import aegis.serialize;
import aegis.world;
import :input_router;
import :player_store;
import :save_folder;

namespace aegis
{
auto applyInputRequests(platform::InputMap& map, const platform::InputMap& project, std::span<const scripting::InputBindingRequests::Request> requests)
    -> bool
{
    using Requests = scripting::InputBindingRequests;
    // Checked as the file that would hold it, so what plays now also reads back in the next run
    const auto replace = [&map](std::string_view what, std::string_view name, const platform::InputMap& change) {
        const auto refuse = [&](std::string_view why) {
            log::warn("Cannot change the bindings of the input {} '{}': {}", what, name, why);
            return false;
        };
        if (const auto written = writeInputBindings(change); !written)
            return refuse(serialize::describe(written.error()));
        if (!layInputBindings(map, change).empty())
            return refuse(std::format("the project has no {} of this name", what));
        return true;
    };

    bool applied = false;
    for (const auto& request : requests)
    {
        const bool done = core::match(
            request,
            [&](const Requests::SetAction& action) {
                platform::InputMap change;
                change.addAction(action.name, action.sources);
                return replace("action", action.name, change);
            },
            [&](const Requests::SetAxis& axis) {
                platform::InputMap change;
                change.addAxis(axis.name, axis.bindings);
                return replace("axis", axis.name, change);
            },
            [&](const Requests::Reset&) {
                map = project;
                return true;
            });
        applied = applied || done;
    }
    return applied;
}

PlayerStore::PlayerStore(const Desc& desc) :
    m_types{ desc.types },
    m_assets{ desc.assets },
    m_input{ desc.input },
    m_projectInput{ desc.projectInput },
    m_saveFolder{ desc.saveFolder }
{
}

void PlayerStore::begin(bool appliesSettings)
{
    m_appliesSettings = appliesSettings;
    m_gameState.emplace(m_types);
    readPlayerData();
    if (m_appliesSettings)
        readInputBindings();
}

auto PlayerStore::gameState() -> scripting::GameState&
{
    assert(m_gameState && "Engine::gameState: start() creates it");
    return *m_gameState;
}

auto PlayerStore::appliesSettings() const -> bool
{
    return m_appliesSettings;
}

void PlayerStore::attach(world::Registry& registry)
{
    registry.setContext<scripting::PlayerDataSaves>(m_playerDataSaves);
    registry.setContext<scripting::PlayerSettingsRequests>(m_playerSettingsRequests);
    registry.setContext<scripting::InputBindingRequests>(m_inputRequests);
    if (m_gameState) // None before begin()
        registry.setContext<scripting::GameState>(*m_gameState);
}

void PlayerStore::forget(const world::World& world)
{
    m_playerDataSaves.forget(world);
}

auto PlayerStore::savePlayerData(const reflect::TypeInfo& type) -> std::expected<void, EngineError>
{
    const auto* object = gameState().find(type.type);
    assert(object && scripting::isPlayerData(type) && "Engine::savePlayerData: not a type registered with registerPlayerData before start()");
    const auto failed = [&type](std::string why) {
        return std::unexpected{ makeError(EngineErrorCode::PlayerDataFailed, std::format("Failed to save the player data '{}': {}", type.name, why)) };
    };
    if (m_saveFolder.empty())
        return failed("no user data folder was found");
    if (auto written = writeSaveFile(playerDataFile(m_saveFolder, type.name), serialize::writePlayerData(type, object)); !written)
        return failed(std::move(written.error()));
    return {};
}

void PlayerStore::runSaveRequests()
{
    runPlayerDataSaves();
    runInputRequests();
}

auto PlayerStore::takeSettingsRequest() -> bool
{
    return m_playerSettingsRequests.take();
}

void PlayerStore::beginPlay()
{
    runSaveRequests(); // What the last play still asked for, as the end of a run writes it
    gameState().reset();
    readPlayerData();
    if (!m_appliesSettings)
        m_input.setMap(m_projectInput); // Else its bindings are in their file, and stay
}

void PlayerStore::readPlayerData()
{
    if (m_saveFolder.empty())
        return; // No save folder (AppDesc::saveFolder): nothing to read
    gameState().readPlayerData([this](const reflect::TypeInfo& type, void* object) {
        const auto file = findPlayerDataFile(m_saveFolder, type);
        if (!file)
            return false;
        const auto failed = [&type](std::string_view why) {
            log::warn("The player data '{}' starts with its defaults: {}", type.name, why);
            return false;
        };
        const auto text = core::readText(*file);
        if (!text)
            return failed(text.error());
        const auto skipped = serialize::readPlayerData(*text, type, object);
        if (!skipped)
            return failed(std::format("'{}': {}", file->string(), serialize::describe(skipped.error())));
        if (!skipped->empty())
        {
            std::string names;
            for (const auto& [name, line] : *skipped)
                names += std::format("{}'{}' (line {})", names.empty() ? "" : ", ", name, line);
            log::warn("The player data '{}' skips fields it doesn't have in '{}': {}", type.name, file->string(), names);
        }
        m_assets.resolve(type, object);
        return true;
    });
}

void PlayerStore::runPlayerDataSaves()
{
    for (const auto& [type, worlds] : m_playerDataSaves.take())
    {
        const auto saved = savePlayerData(*type);
        if (!saved)
            log::warn("{}", describe(saved.error()));
        for (auto* world : worlds)
        {
            world->registry().events().emit(scripting::PlayerDataSaved{
                .type = type->name,
                .ok = saved.has_value(),
                .message = saved ? std::string{} : describe(saved.error()),
            });
        }
    }
}

void PlayerStore::runInputRequests()
{
    const auto requests = m_inputRequests.take();
    if (requests.empty())
        return;
    auto map = m_input.state().map();
    if (!applyInputRequests(map, m_projectInput, requests))
        return;
    m_input.setMap(std::move(map));
    if (m_appliesSettings)
        saveInputBindings();
}

void PlayerStore::readInputBindings()
{
    if (m_saveFolder.empty())
        return; // No save folder (AppDesc::saveFolder): nothing to read
    const auto file = inputBindingsFile(m_saveFolder);
    if (!fileExists(file))
        return;
    const auto ignored = [](std::string_view why) { log::warn("The player's input bindings are ignored: {}", why); };
    const auto text = core::readText(file);
    if (!text)
        return ignored(text.error());
    std::vector<SkippedBindings> skipped;
    const auto bindings = serialize::parseJson(*text).and_then([&skipped](const reflect::Node& input) { return readInput(input, &skipped); });
    if (!bindings)
        return ignored(std::format("'{}': {}", file.string(), serialize::describe(bindings.error())));
    auto map = m_projectInput;
    skipped.append_range(layInputBindings(map, *bindings));
    for (const auto& [name, reason, line] : skipped)
        log::warn("The player's input bindings of '{}' in '{}' are skipped: {}{}", name, file.string(), line != 0 ? std::format("line {}: ", line) : "", reason);
    m_input.setMap(std::move(map));
}

void PlayerStore::saveInputBindings()
{
    const auto failed = [](std::string_view why) { log::warn("Failed to save the player's input bindings: {}", why); };
    if (m_saveFolder.empty())
        return failed("no user data folder was found");
    const auto file = inputBindingsFile(m_saveFolder);
    const auto changed = changedInputBindings(m_input.state().map(), m_projectInput);
    if (changed.empty())
    {
        std::error_code error;
        std::filesystem::remove(file, error);
        if (error)
            failed(std::format("cannot remove '{}': {}", file.string(), error.message()));
        return;
    }
    if (const auto written = writeSaveFile(file, writeInputBindings(changed)); !written)
        failed(written.error());
}
}
