import std;
import aegis.game;
import aegis.serialize; // The prefabs are scene assets

namespace math = aegis::math;
namespace physics = aegis::physics;

namespace
{
// How long the muzzle flash shows, in seconds
constexpr float flashSeconds{ 0.05f };

// The rotation that faces along 'forward' (unit length), its up side towards the world's up where it can
auto facing(const math::Float3& forward) -> math::Quat
{
    const bool steep = std::abs(math::dot(forward, math::world::up<float>)) > 0.99f;
    const auto right = math::normalize(math::cross(forward, steep ? math::world::forward<float> : math::world::up<float>));
    return math::normalize(math::Quat::fromMatrix(math::Float3x3::fromColumns(right, forward, math::cross(right, forward))));
}

/// @brief Fires a ray from the main camera along its forward each time the input action 'action' is pressed: spawns
///        'impact' where it hits and 'tracer' from the muzzle as it is drawn to there, and shows 'flash' for a moment
/// @note The impact's forward points into the surface, the way a Decal projects. On an entity with a DynamicTag the impact
///       is that entity's child and moves with it, else it stays in the world. The tracer runs along its forward and is
///       scaled along it to its length, so its prefab is 1 m long.
class Weapon : public aegis::scripting::Script
{
public:
    std::string action{ "Fire" };                            // A registered field
    aegis::assets::AssetRef<aegis::serialize::Scene> impact; // A registered field
    aegis::assets::AssetRef<aegis::serialize::Scene> tracer; // A registered field
    aegis::EntityRef flash;                                  // The Billboard at the muzzle, a registered field
    float range{ 100.0f };                                   // Meters, a registered field
    float autoFire{ 0.0f };                                  // Seconds between shots without a press, 0 for none, a registered field
    std::int32_t shots{ 0 };                                 // How many it has fired: a state field

    void onCreate(aegis::scripting::ScriptContext& context) override { showFlash(context, false); }

    void onUpdate(aegis::scripting::ScriptContext& context, float deltaSeconds) override
    {
        finishImpacts(context);
        m_flashLeft -= deltaSeconds;
        m_untilAutoFire -= deltaSeconds;
        if (context.input().action(action).pressed() || (autoFire > 0.0f && m_untilAutoFire <= 0.0f))
        {
            shoot(context);
            m_flashLeft = flashSeconds;
            m_untilAutoFire = autoFire;
        }
        showFlash(context, m_flashLeft > 0.0f);
    }

private:
    // An impact asked for in the last update: its holder exists from the next one on
    struct SpawnedImpact
    {
        aegis::StableId holder;
        bool moves{ false }; // It is the child of an entity that moves
        std::int32_t order{ 0 };
    };

    void shoot(aegis::scripting::ScriptContext& context)
    {
        const auto& registry = context.registry();
        const auto camera = registry.first<aegis::MainCamera, aegis::GlobalTransform>();
        if (!camera)
        {
            aegis::log::warn("Weapon on '{}' can't fire: the world has no main camera", context.get<aegis::Name>().name);
            return;
        }
        ++shots;
        const auto& eye = registry.get<aegis::GlobalTransform>(camera);
        const auto hit = physics::raycast(registry, eye.location(), eye.forward(), range);
        if (hit)
            spawnImpact(context, *hit);
        spawnTracer(context, hit ? hit->point : eye.location() + eye.forward() * range);
    }

    void spawnImpact(aegis::scripting::ScriptContext& context, const physics::RayHit& hit)
    {
        const auto& registry = context.registry();
        aegis::Transform placed{ .location = hit.point, .rotation = facing(-hit.normal) };
        const bool moves = registry.has<aegis::DynamicTag>(hit.entity);
        // A child is placed in its parent's space. Composed from the Transforms: the GlobalTransform is last frame's, and
        // the body the ray hit is where this frame's fixed steps put it.
        if (moves)
            placed = aegis::world::toLocal(aegis::world::globalFromTransforms(registry, hit.entity), placed.matrix());
        const auto holder = context.spawn(impact, moves ? hit.entity : aegis::world::Entity{}, placed);
        if (holder != aegis::StableId{})
            m_spawned.push_back({ .holder = holder, .moves = moves, .order = shots });
    }

    void spawnTracer(aegis::scripting::ScriptContext& context, const math::Float3& end) const
    {
        const auto muzzle = context.find(flash);
        const auto start = aegis::viewModelTransform(context.registry(), muzzle ? muzzle : context.entity()).location();
        const float length = math::length(end - start);
        if (length > 0.0f)
            context.spawn(tracer, {}, { .location = (start + end) * 0.5f, .rotation = facing((end - start) / length), .scale = { 1.0f, length, 1.0f } });
    }

    // What the prefab can't bring along: the holder of an instance has no DynamicTag, without which it would stay where it
    // was placed, and where two marks overlap, the newer one is to cover the older.
    void finishImpacts(aegis::scripting::ScriptContext& context)
    {
        auto& registry = context.registry();
        for (const auto& spawned : std::exchange(m_spawned, {}))
        {
            const auto holder = context.find(spawned.holder);
            if (!holder)
                continue; // The spawn failed, which the log says
            if (spawned.moves)
                registry.add<aegis::DynamicTag>(holder);
            for (const auto entity : registry.subtree(holder))
            {
                if (registry.has<aegis::Decal>(entity))
                    registry.get<aegis::Decal>(entity).order = spawned.order;
            }
        }
    }

    void showFlash(aegis::scripting::ScriptContext& context, bool shown) const
    {
        auto& registry = context.registry();
        const auto entity = context.find(flash);
        if (entity && registry.has<aegis::Billboard>(entity))
            registry.get<aegis::Billboard>(entity).color.w = shown ? 1.0f : 0.0f;
    }

    float m_flashLeft{ 0.0f };     // Seconds
    float m_untilAutoFire{ 0.0f }; // Seconds
    std::vector<SpawnedImpact> m_spawned;
};
}

namespace examples
{
auto registerWeapon(aegis::reflect::TypeRegistry& types) -> std::expected<void, aegis::reflect::Error>
{
    return aegis::scripting::registerScript<Weapon>(types, "Weapon").and_then([](auto builder) {
        return builder.field("action", &Weapon::action)
            .field("impact", &Weapon::impact)
            .field("tracer", &Weapon::tracer)
            .field("flash", &Weapon::flash)
            .field("range", &Weapon::range, { .min = 0.0, .step = 1.0, .unit = "m" })
            .field("autoFire", &Weapon::autoFire, { .min = 0.0, .step = 0.1, .unit = "s", .tooltip = "Between shots without a press (0: it fires only on the action)" })
            .field("shots", &Weapon::shots)
            .state()
            .status();
    });
}
}
