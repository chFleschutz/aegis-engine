module aegis.world;

import std;

namespace aegis::world
{
namespace
{
// Bit by bit, so a NaN equals itself: an entity with one isn't recomputed in every update. Every entity is compared in
// each update, and this takes half the time of a std::memcmp call.
auto sameBits(const Transform& a, const Transform& b) -> bool
{
    using Bits = std::array<std::uint64_t, 5>; // As large as the 10 floats, so there is no padding to compare
    const auto left = std::bit_cast<Bits>(a);
    const auto right = std::bit_cast<Bits>(b);
    return ((left[0] ^ right[0]) | (left[1] ^ right[1]) | (left[2] ^ right[2]) | (left[3] ^ right[3]) | (left[4] ^ right[4])) == 0;
}

// Fills 'marked' with the entities that have a StaticDirtyTag and removes the tags
void takeMarks(Registry& registry, std::vector<Entity>& marked)
{
    marked.clear();
    for (const auto entity : registry.view<StaticDirtyTag>())
        marked.emplace_back(entity);
    for (const auto entity : marked)
        registry.remove<StaticDirtyTag>(entity);
}
}

auto compose(const GlobalTransform& parentGlobal, const Transform& local) -> GlobalTransform
{
    return { parentGlobal.matrix * local.matrix() };
}

auto toLocal(const GlobalTransform& parentGlobal, const math::Float4x4& world) -> Transform
{
    const auto [location, rotation, scale] = math::decomposeTRS(math::inverse(parentGlobal.matrix) * world);
    return { location, rotation, scale };
}

auto globalFromTransforms(const Registry& registry, Entity entity) -> GlobalTransform
{
    const auto parent = registry.parent(entity);
    return compose(parent ? globalFromTransforms(registry, parent) : GlobalTransform{}, registry.get<Transform>(entity));
}

void TransformSystem::onBegin(Registry& registry)
{
    // Calculate initial global transforms for all entities
    for (auto&& [entity, transform, globalTransform, computed] : registry.view<Transform, GlobalTransform, ComputedTransform>().each())
    {
        globalTransform = globalFromTransforms(registry, Entity{ entity });
        computed.transform = transform;
    }
    takeMarks(registry, m_changed);
    registry.invalidateStatic(); // Every global transform may have moved
}

void TransformSystem::onUpdate(Registry& registry, float deltaSeconds)
{
    collectChanged(registry);

    // Those with a changed entity above them are computed with its subtree
    std::erase_if(m_changed, [&registry](Entity entity) {
        for (Entity ancestor = registry.parent(entity); ancestor; ancestor = registry.parent(ancestor))
        {
            if (registry.get<ComputedTransform>(ancestor).changed)
                return true;
        }
        return false;
    });
    for (const auto entity : m_changed)
    {
        const Entity parent = registry.parent(entity);
        updateSubtree(registry, entity, parent ? registry.get<GlobalTransform>(parent) : GlobalTransform{});
    }
}

void TransformSystem::collectChanged(Registry& registry)
{
    takeMarks(registry, m_changed);
    for (const auto entity : m_changed)
        registry.get<ComputedTransform>(entity).changed = true;

    for (auto&& [entity, transform, computed] : registry.view<Transform, ComputedTransform>().each())
    {
        if (computed.changed || sameBits(transform, computed.transform))
            continue;
        computed.changed = true;
        m_changed.emplace_back(entity);
    }
}

void TransformSystem::updateSubtree(Registry& registry, Entity entity, const GlobalTransform& parentGlobal)
{
    const auto& transform = registry.get<Transform>(entity);
    auto& globalTransform = registry.get<GlobalTransform>(entity);
    globalTransform = compose(parentGlobal, transform);
    registry.get<ComputedTransform>(entity) = { .transform = transform, .changed = false };

    // The instance bridge reads the dynamic ones in every sync
    if (!registry.has<DynamicTag>(entity) && !registry.has<RenderDirtyTag>(entity))
        registry.add<RenderDirtyTag>(entity);

    for (const auto child : registry.children(entity))
        updateSubtree(registry, child, globalTransform);
}
}
