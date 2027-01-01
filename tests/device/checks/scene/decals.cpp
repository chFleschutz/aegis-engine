module aegis.test;

import std;
import aegis.assets;
import aegis.engine;
import aegis.math;
import aegis.render_graph;
import aegis.render_passes;
import aegis.world;

namespace aegis::test
{
namespace
{
// A cube with two decals: a painting that ends at the cube's edge, none of it on the face beside, over a turned metal
// plate, whose box the camera is in and whose studs catch the light.
class DecalsCheck final : public SceneCheck
{
public:
    auto setUp(world::World& world, AssetLibrary& /*assets*/) -> std::expected<void, std::string> override
    {
        addSpriteSettings(world);
        return {};
    }

    // In the second frame, as the camera has its global transform then
    auto beforeUpdate(FrameContext& context, std::uint32_t frame) -> std::expected<void, std::string> override
    {
        if (frame == 1)
            return addDecals(context);
        if (isLastFrame(frame))
            return verifyDrawn(context.frameGraph);
        return {};
    }

private:
    // A grey cube left of the helmet, turned so that its front and its left face show, with two decals. A painting is
    // centered on the edge between the two faces and projected straight onto the front one: it must end at the edge, the
    // left face showing none of it although the box reaches along it. The other, a metal plate with a normal map of studs,
    // is turned about its projection, from behind the camera through it onto the front face, so the camera is in its box.
    // The painting covers it where they overlap.
    static auto addDecals(FrameContext& context) -> std::expected<void, std::string>
    {
        auto& registry = context.world.registry();
        const auto camera = context.world.mainCamera();
        if (!camera)
            return std::unexpected{ "the scene has no main camera" };

        struct Parameter
        {
            std::string_view name;
            assets::MaterialValue value;
        };
        const auto materialOf = [&](std::span<const Parameter> parameters) -> std::expected<assets::AssetRef<assets::Material>, std::string> {
            const auto material = context.assets.createMaterial();
            if (!material)
                return std::unexpected{ describe(material.error()) };
            for (const auto& [name, value] : parameters)
            {
                if (auto set = (*material)->setParameter(std::string{ name }, value); !set)
                    return std::unexpected{ assets::describe(set.error()) };
            }
            return *material;
        };
        const auto textureAt = [&](std::string_view path) -> std::expected<std::shared_ptr<assets::Texture>, std::string> {
            const auto id = context.assets.store().find(assets::AssetStore::projectRoot, path);
            if (!id)
                return std::unexpected{ std::format("no asset at {} in the project's content", path) };
            auto texture = context.assets.load<assets::Texture>(*id).shared();
            if (!texture)
                return std::unexpected{ std::format("{} did not load", path) };
            return texture;
        };
        const auto painting = textureAt("materials/textures/painting.png");
        if (!painting)
            return std::unexpected{ painting.error() };
        const auto studs = textureAt("models/normal_tangent_mirror_test/NormalTangentMirrorTest_Normal.png");
        if (!studs)
            return std::unexpected{ studs.error() };

        const auto grey = materialOf(std::array{ Parameter{ "albedo", math::Float3{ 0.25f } }, Parameter{ "roughness", 0.8f } });
        const auto paint = materialOf(std::array{ Parameter{ "albedoMap", *painting }, Parameter{ "roughness", 0.8f } });
        const auto plate = materialOf(std::array{
            Parameter{ "albedo", math::Float3{ 0.9f, 0.6f, 0.25f } },
            Parameter{ "metallic", 1.0f },
            Parameter{ "roughness", 0.35f },
            Parameter{ "normalMap", *studs },
        });
        for (const auto* material : { &grey, &paint, &plate })
        {
            if (!*material)
                return std::unexpected{ material->error() };
        }

        constexpr float size{ 0.6f };
        const math::Float3 location{ -0.68f, -1.3f, 0.0f };
        const auto turned = math::Quat::fromAxisAngle(math::world::up<float>, math::radians(50.0f)); // The front in the point light
        const auto cube = instantiateLoaded(context.assets, context.world, assets::engine::cube);
        if (!cube)
            return std::unexpected{ describe(cube.error()) };
        auto& transform = registry.get<Transform>(*cube);
        transform.location = location;
        transform.rotation = turned;
        transform.scale = math::Float3{ size };
        for (const auto entity : subtree(registry, *cube))
        {
            if (registry.has<MeshRenderer>(entity))
                registry.get<MeshRenderer>(entity).material = *grey;
            registry.markStaticDirty(entity);
        }

        const auto add = [&](std::string_view name, const Transform& placed, Decal decal) {
            const auto entity = registry.create(std::string{ name }, placed.location, placed.rotation, placed.scale);
            registry.add<Decal>(entity, std::move(decal));
            registry.markStaticDirty(entity); // Once the world has begun, a new static entity needs it for its global transform
        };
        // A point of the front face, from its middle in the cube's size
        const auto onFront = [&](float right, float up) { return location + turned * (math::Float3{ right, -0.5f, up } * size); };
        add("Painting", { .location = onFront(-0.5f, 0.15f), .rotation = turned, .scale = { 0.36f, 0.4f, 0.36f } },
            { .material = *paint, .order = 1 });

        const auto eye = registry.get<GlobalTransform>(camera).location();
        const auto target = onFront(0.1f, -0.1f);
        const auto along = math::normalize(target - eye);
        const auto aimed = math::Quat::fromAxisAngle(math::world::up<float>, std::atan2(-along.x, along.y)) *
                           math::Quat::fromAxisAngle(math::world::right<float>, std::asin(along.z)) *
                           math::Quat::fromAxisAngle(math::world::forward<float>, math::radians(25.0f));
        add("Plate", { .location = eye + along * 1.0f, .rotation = aimed, .scale = { 0.4f, 3.0f, 0.4f } }, { .material = *plate });
        return {};
    }

    // The decal pass drew both in the frame before.
    static auto verifyDrawn(const render_graph::FrameGraph& frameGraph) -> std::expected<void, std::string>
    {
        for (const auto* pass : frameGraph.passes())
        {
            if (const auto* decals = dynamic_cast<const render_passes::DecalPass*>(pass))
            {
                if (decals->drawnCount() != 2)
                    return std::unexpected{ std::format("{} decals are drawn, not 2", decals->drawnCount()) };
                std::println("Decals verified: 2 drawn by the decal pass");
                return {};
            }
        }
        return std::unexpected{ "no pass draws decals" };
    }
};

const RegisterSceneCheck<DecalsCheck> registered{ {
    .name = "decals",
    .summary = "a painting ends at a cube's edge, over a metal plate whose box holds the camera",
    .frames = 60,
    .reference = "scene-decals.png",
} };
}
}
