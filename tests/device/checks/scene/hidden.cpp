module aegis.test;

import std;
import aegis.assets;
import aegis.engine;
import aegis.math;
import aegis.particles;
import aegis.render_bridge;
import aegis.render_graph;
import aegis.render_passes;
import aegis.world;

namespace aegis::test
{
namespace
{
// A grey floor below the helmet, and, unless the check is "hidden-never", one entity with one of each kind a Hidden covers
// below it: they show for some frames and are then hidden with it, so the last frame must be that of a run that never had
// them.
class HiddenCheck : public SceneCheck
{
public:
    explicit HiddenCheck(bool addsProps = true) :
        m_addsProps{ addsProps }
    {
    }

    auto setUp(world::World& world, AssetLibrary& assets) -> std::expected<void, std::string> override
    {
        addSpriteSettings(world);
        const auto sun = world.directionalLight();
        if (!sun)
            return std::unexpected{ "the scene has no directional light" };
        world.registry().get<DirectionalLight>(sun).intensity = 12.0f; // Over the scene's lamps, so that a shadow shows
        if (auto floor = addCube(world, assets, {}, { .location = { 0.0f, -0.9f, -0.75f }, .scale = { 4.0f, 2.4f, 0.1f } }, math::Float3{ 0.12f }); !floor)
            return floor;
        return m_addsProps ? addProps(world, assets) : std::expected<void, std::string>{};
    }

    auto beforeUpdate(FrameContext& context, std::uint32_t frame) -> std::expected<void, std::string> override
    {
        // Its history can settle on another color than in a run that never had the props, as it does when they are destroyed
        if (frame == 0)
            return disableTemporalAa(context.frameGraph);
        if (!m_addsProps || (frame != hiddenFrom && !isLastFrame(frame)))
            return {};
        const bool shown = frame == hiddenFrom; // In the frame before
        if (auto drawn = verifyDrawn(context, shown); !drawn)
            return drawn;
        if (shown)
            Entity{ context.world.registry(), m_props }.setHidden(true);
        return {};
    }

private:
    // The first frame without the props: enough with them for their particles to be born and their shadows drawn
    static constexpr std::uint32_t hiddenFrom{ 15 };

    // An instance of the engine's cube below 'parent' (null: a root), of a PBR material of 'color'
    static auto addCube(world::World& world, AssetLibrary& assets, world::Entity parent, const Transform& placed, const math::Float3& color)
        -> std::expected<void, std::string>
    {
        auto& registry = world.registry();
        const auto material = assets.createMaterial();
        if (!material)
            return std::unexpected{ describe(material.error()) };
        if (auto set = (*material)->setParameter("albedo", color); !set)
            return std::unexpected{ assets::describe(set.error()) };
        const auto cube = instantiateLoaded(assets, world, assets::engine::cube);
        if (!cube)
            return std::unexpected{ describe(cube.error()) };
        registry.get<Transform>(*cube) = placed;
        for (const auto entity : subtree(registry, *cube))
        {
            if (registry.has<MeshRenderer>(entity))
                registry.get<MeshRenderer>(entity).material = *material;
        }
        if (parent && !registry.setParent(*cube, parent))
            return std::unexpected{ "a cube can't be placed below its parent" };
        return {};
    }

    // On the floor in front of the helmet, from left to right: a green point light, a decal under a billboard, and a cube,
    // which casts a shadow, with an emitter above it
    auto addProps(world::World& world, AssetLibrary& assets) -> std::expected<void, std::string>
    {
        auto& registry = world.registry();
        m_props = registry.create("Props");
        const auto add = [&]<typename T>(std::string_view name, const Transform& placed, T component) {
            const auto entity = registry.create(std::string{ name }, placed.location, placed.rotation, placed.scale);
            registry.add<T>(entity, std::move(component));
            return registry.setParent(entity, m_props).has_value();
        };
        const auto paint = assets.createMaterial();
        if (!paint)
            return std::unexpected{ describe(paint.error()) };
        if (auto set = (*paint)->setParameter("albedo", math::Float3{ 0.9f, 0.1f, 0.1f }); !set)
            return std::unexpected{ assets::describe(set.error()) };

        const auto down = math::Quat::fromAxisAngle(math::worldRight, math::radians(-90.0f));
        const auto up = math::Quat::fromAxisAngle(math::worldRight, math::radians(90.0f));
        const bool added = add("Light", { .location = { -0.7f, -1.4f, -0.4f } },
                               PointLight{ .color = { 0.1f, 1.0f, 0.2f }, .intensity = 20.0f, .range = 3.0f, .castsShadows = true }) &&
                           add("Decal", { .location = { 0.0f, -1.6f, -0.7f }, .rotation = down, .scale = { 0.5f, 0.3f, 0.5f } }, Decal{ .material = *paint }) &&
                           add("Billboard", { .location = { 0.0f, -1.5f, 0.3f } },
                               Billboard{ .color = { 1.0f, 0.5f, 0.1f, 1.0f }, .intensity = 4.0f, .size = { 0.25f, 0.25f } }) &&
                           add("Sparks", { .location = { 0.6f, -1.3f, -0.1f }, .rotation = up },
                               particles::ParticleEmitter{
                                   .rate = 60.0f,
                                   .burst = 20,
                                   .lifetime = 2.0f,
                                   .speed = 0.6f,
                                   .startColor = { 0.2f, 0.5f, 1.0f, 1.0f },
                                   .endColor = { 0.2f, 0.5f, 1.0f, 1.0f },
                                   .startSize = 0.04f,
                                   .endSize = 0.04f,
                                   .seed = 1,
                               });
        if (!added)
            return std::unexpected{ "a prop can't be placed below its parent" };
        return addCube(world, assets, m_props, { .location = { 0.6f, -1.3f, -0.3f }, .scale = math::Float3{ 0.3f } }, { 0.8f, 0.7f, 0.2f });
    }

    // What the passes drew in the frame before: the props while they are 'shown', none of them once they are hidden, when
    // their particles live on
    auto verifyDrawn(const FrameContext& context, bool shown) const -> std::expected<void, std::string>
    {
        auto& registry = context.world.registry();
        const auto sprites = drawnSprites(context.frameGraph);
        if (!sprites)
            return std::unexpected{ sprites.error() };
        std::uint32_t decals{ 0 };
        for (const auto* pass : context.frameGraph.passes())
        {
            if (const auto* decalPass = dynamic_cast<const render_passes::DecalPass*>(pass))
                decals = decalPass->drawnCount();
        }
        std::size_t instances{ 0 };
        std::size_t live{ 0 };
        for (const auto entity : subtree(registry, m_props))
        {
            if (registry.has<RenderInstance>(entity) && registry.get<RenderInstance>(entity).id)
                ++instances;
            if (registry.has<particles::EmitterState>(entity))
                live += registry.get<particles::EmitterState>(entity).simulation.particles().size();
        }
        if (live < 20)
            return std::unexpected{ std::format("{} particles live, not at least the burst of 20", live) };
        const bool right = shown ? sprites->size() > 20 && decals == 1 && instances > 0 : sprites->empty() && decals == 0 && instances == 0;
        if (!right)
        {
            return std::unexpected{ std::format("{} sprites, {} decals and {} instances of the props are drawn while they are {}",
                sprites->size(), decals, instances, shown ? "shown" : "hidden") };
        }
        std::println("{} props verified: {} sprites, {} decals and {} instances drawn", shown ? "Shown" : "Hidden", sprites->size(), decals, instances);
        return {};
    }

    bool m_addsProps;
    world::Entity m_props;
};

class HiddenNeverCheck final : public HiddenCheck
{
public:
    HiddenNeverCheck() :
        HiddenCheck{ false }
    {
    }
};

const RegisterSceneCheck<HiddenCheck> registered{ {
    .name = "hidden",
    .summary = "a cube and its shadow, a light, a billboard, a decal and particles leave nothing in the frame once hidden",
    .sameFrameAs = "hidden-never",
} };

const RegisterSceneCheck<HiddenNeverCheck> registeredNever{ {
    .name = "hidden-never",
    .summary = "the scene of hidden without what it hides",
} };
}
}
