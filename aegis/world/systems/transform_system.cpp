module aegis.world;

import std;

namespace aegis::world
{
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

void TransformSystem::onAttach(Registry& registry)
{
    registry.onDestroy<DynamicTag>().connect<&TransformSystem::onDynamicDestroy>(this);
}

void TransformSystem::onDetach(Registry& registry)
{
    registry.onDestroy<DynamicTag>().disconnect(this);
    m_lostDynamic.clear();
}

void TransformSystem::onDynamicDestroy(entt::registry&, entt::entity entity)
{
    // Also when the entity is destroyed: onUpdate skips it then.
    m_lostDynamic.emplace_back(entity);
}

void TransformSystem::onBegin(Registry& registry)
{
    m_lostDynamic.clear(); // begin computes them all

    // Calculate initial global transforms for all entities
    for (auto&& [entity, globalTransform] : registry.view<GlobalTransform>().each())
        globalTransform = globalFromTransforms(registry, Entity{ entity });
    std::ignore = takeStaticDirty(registry);
    registry.invalidateStatic(); // Every global transform may have moved
}

void TransformSystem::onUpdate(Registry& registry, float deltaSeconds)
{
    // An entity that became static is where its Transform puts it now, which may be past its last global transform
    for (const auto entity : m_lostDynamic)
    {
        if (registry.valid(entity) && !registry.has<DynamicTag>(entity))
            registry.markStaticDirty(entity);
    }
    m_lostDynamic.clear();

    updateStaticDirty(registry);
    updateDynamic(registry);
}

void TransformSystem::updateDynamic(Registry& registry)
{
    m_dynamic.clear();
    for (auto&& [entity, transform, globalTransform, parent] : registry.view<Transform, GlobalTransform, Parent, DynamicTag>().each())
    {
        std::uint32_t depth = 0;
        for (Entity ancestor = parent.entity; ancestor; ancestor = registry.parent(ancestor))
            ++depth;
        m_dynamic.push_back({ depth, Entity{ entity } });
    }
    std::ranges::sort(m_dynamic, {}, &Ranked::depth);

    for (const auto& [depth, entity] : m_dynamic)
    {
        const Entity parent = registry.parent(entity);
        auto& globalTransform = registry.get<GlobalTransform>(entity);
        if (!parent || !registry.has<GlobalTransform>(parent))
            globalTransform.matrix = registry.get<Transform>(entity).matrix();
        else
            globalTransform = compose(registry.get<GlobalTransform>(parent), registry.get<Transform>(entity));
    }
}

void TransformSystem::updateStaticDirty(Registry& registry)
{
    for (const auto entity : takeStaticDirty(registry))
        updateSubtree(registry, entity);
}

auto TransformSystem::takeStaticDirty(Registry& registry) -> std::vector<Entity>
{
    const auto belowMarked = [&registry](Entity entity) {
        for (Entity ancestor = registry.parent(entity); ancestor; ancestor = registry.parent(ancestor))
        {
            if (registry.has<StaticDirtyTag>(ancestor))
                return true;
        }
        return false;
    };

    std::vector<Entity> marked;
    std::vector<Entity> topmost;
    for (auto&& [entity] : registry.view<StaticDirtyTag>().each())
    {
        marked.emplace_back(Entity{ entity });
        if (!belowMarked(marked.back()))
            topmost.push_back(marked.back());
    }
    for (const auto entity : marked)
        registry.remove<StaticDirtyTag>(entity);
    return topmost;
}

void TransformSystem::updateSubtree(Registry& registry, Entity entity)
{
    if (!registry.has<Transform, GlobalTransform, Parent, Children>(entity))
        return;

    const Entity parent = registry.parent(entity);
    const GlobalTransform parentGlobal =
        parent && registry.has<GlobalTransform>(parent) ? registry.get<GlobalTransform>(parent) : GlobalTransform{};
    registry.get<GlobalTransform>(entity) = compose(parentGlobal, registry.get<Transform>(entity));
    if (!registry.has<RenderDirtyTag>(entity))
        registry.add<RenderDirtyTag>(entity);

    for (const auto child : registry.children(entity))
        updateSubtree(registry, child);
}
}
