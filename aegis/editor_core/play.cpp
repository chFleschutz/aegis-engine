module aegis.editor.core;
import std;
import aegis.reflect;
import aegis.serialize;
import aegis.world;

namespace aegis::editor
{
auto copyWorld(world::Registry& from, world::Registry& to, const reflect::TypeRegistry& types, const PrepareField& prepare)
    -> std::expected<void, Error>
{
    // The copy is never written: its ID names no file.
    auto scene = serialize::saveScene(from, types, 0);
    if (!scene)
        return makeError(scene.error(), "cannot capture the world");

    // The scene lists its entities by ID, and instantiate creates them in that order. The roots go first in the edit
    // world's order instead, so the play world creates and lists them in that order too; children keep theirs through
    // `children`.
    std::unordered_map<std::uint64_t, std::size_t> rootRank;
    for (const world::Entity root : rootsOf(from))
        rootRank.emplace(from.get<StableId>(root).value, rootRank.size());
    std::ranges::stable_sort(scene->entities, {}, [&](const serialize::SceneEntity& entity) {
        const auto rank = rootRank.find(entity.id);
        return rank != rootRank.end() ? rank->second : rootRank.size();
    });

    if (auto created = serialize::instantiate(to, types, *scene, prepare); !created)
        return makeError(created.error(), "cannot copy the world");
    return {};
}

void PlaySession::play()
{
    m_state = State::Playing;
    m_step = false;
}

void PlaySession::pause()
{
    if (m_state == State::Playing)
        m_state = State::Paused;
}

void PlaySession::step()
{
    if (m_state == State::Paused)
        m_step = true;
}

void PlaySession::stop()
{
    m_state = State::Stopped;
    m_step = false;
}

auto PlaySession::shouldUpdate() -> bool
{
    if (m_state == State::Playing)
        return true;
    return std::exchange(m_step, false);
}
}
