module aegis.physics;

import std;

namespace aegis::physics
{
CollisionLayers::CollisionLayers() :
    m_names{ std::string{ DEFAULT_NAME } }
{
    m_collides.fill(LayerMask::all());
}

auto CollisionLayers::add(std::string_view name) -> bool
{
    if (name.empty() || count() == MAX_LAYERS || index(name))
        return false;
    m_names.emplace_back(name);
    return true;
}

auto CollisionLayers::ignore(std::string_view a, std::string_view b) -> bool
{
    const auto first = index(a);
    const auto second = index(b);
    if (!first || !second)
        return false;
    m_collides[*first] = m_collides[*first] & ~LayerMask::of(*second);
    m_collides[*second] = m_collides[*second] & ~LayerMask::of(*first);
    return true;
}

auto CollisionLayers::index(std::string_view name) const -> std::optional<std::uint32_t>
{
    if (name.empty())
        return 0;
    const auto found = std::ranges::find_if(m_names, [name](const std::string& layer) { return layer.compare(name) == 0; });
    if (found == m_names.end())
        return std::nullopt;
    return static_cast<std::uint32_t>(found - m_names.begin());
}

auto CollisionLayers::collides(std::uint32_t a, std::uint32_t b) const -> bool
{
    return a < count() && b < count() && m_collides[a].contains(b);
}

auto CollisionLayers::mask(std::initializer_list<std::string_view> names) const -> std::optional<LayerMask>
{
    LayerMask result;
    for (const auto name : names)
    {
        const auto layer = index(name);
        if (!layer)
            return std::nullopt;
        result = result | LayerMask::of(*layer);
    }
    return result;
}
}
