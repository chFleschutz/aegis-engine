module aegis.editor.core;
import std;

namespace aegis::editor
{
auto nextSelectionStamp() -> std::uint64_t
{
    static std::uint64_t s_clock{ 0 };
    return ++s_clock;
}

void Selection::select(StableId id)
{
    m_ids.assign(1, id);
    m_stamp = nextSelectionStamp();
}

void Selection::add(StableId id)
{
    std::erase(m_ids, id);
    m_ids.push_back(id);
    m_stamp = nextSelectionStamp();
}

void Selection::remove(StableId id)
{
    std::erase(m_ids, id);
    m_stamp = nextSelectionStamp();
}

void Selection::toggle(StableId id)
{
    if (contains(id))
        std::erase(m_ids, id);
    else
        m_ids.push_back(id);
    m_stamp = nextSelectionStamp();
}

void Selection::assign(std::span<const StableId> ids)
{
    m_ids.clear();
    for (const auto id : ids)
    {
        std::erase(m_ids, id);
        m_ids.push_back(id);
    }
    m_stamp = nextSelectionStamp();
}

void Selection::clear()
{
    m_ids.clear();
    m_stamp = nextSelectionStamp();
}

auto Selection::contains(StableId id) const -> bool
{
    return std::ranges::contains(m_ids, id);
}

auto Selection::active() const -> std::optional<StableId>
{
    if (m_ids.empty())
        return std::nullopt;
    return m_ids.back();
}

void Selection::prune(const world::Registry& registry)
{
    std::erase_if(m_ids, [&registry](StableId id) { return !registry.find(id); });
}
}
