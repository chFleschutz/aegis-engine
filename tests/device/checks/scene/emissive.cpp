module aegis.test;

import std;
import aegis.assets;
import aegis.engine;
import aegis.math;
import aegis.rhi;
import aegis.world;

namespace aegis::test
{
namespace
{
// An opaque orange cube over the helmet's dark visor whose emissive is far brighter than white (#1093), so that it blooms:
// its glow spreads past its edges (verifyGlow).
class EmissiveCheck final : public SceneCheck
{
public:
    auto setUp(world::World& world, AssetLibrary& /*assets*/) -> std::expected<void, std::string> override
    {
        addSpriteSettings(world);
        return {};
    }

    auto beforeUpdate(FrameContext& context, std::uint32_t frame) -> std::expected<void, std::string> override
    {
        return frame == 1 ? addCube(context) : std::expected<void, std::string>{};
    }

    auto verify(std::span<const std::byte> pixels, rhi::Extent2D extent) -> std::expected<void, std::string> override
    {
        return verifyGlow(pixels, extent, "emissive cube");
    }

private:
    // The emissive is 8 times its color, so it reaches the bloom only through a G-buffer that holds more than 1: at a
    // strength of 1 it stays at the threshold of addSpriteSettings. The front face is where --billboards has its orange
    // square, which verifyGlow looks at.
    static auto addCube(FrameContext& context) -> std::expected<void, std::string>
    {
        const auto material = context.assets.createMaterial();
        if (!material)
            return std::unexpected{ describe(material.error()) };
        const std::array<std::pair<std::string_view, assets::MaterialValue>, 3> parameters{ {
            { assets::pbr::albedo, math::Float3{ 0.0f } },
            { assets::pbr::emissive, math::Float3{ 1.0f, 0.1f, 0.01f } },
            { assets::pbr::emissiveStrength, 8.0f },
        } };
        for (const auto& [name, value] : parameters)
        {
            if (auto set = (*material)->setParameter(std::string{ name }, value); !set)
                return std::unexpected{ assets::describe(set.error()) };
        }

        const auto cube = instantiateLoaded(context.assets, context.world, assets::engine::cube);
        if (!cube)
            return std::unexpected{ describe(cube.error()) };
        auto& registry = context.world.registry();
        auto& transform = registry.get<Transform>(*cube);
        transform.location = { 0.0f, -1.3f, 0.22f };
        transform.scale = math::Float3{ 0.2f };
        for (const auto entity : subtree(registry, *cube))
        {
            if (registry.has<MeshRenderer>(entity))
                registry.get<MeshRenderer>(entity).material = *material;
            registry.markStaticDirty(entity);
        }
        return {};
    }
};

const RegisterSceneCheck<EmissiveCheck> registered{ {
    .name = "emissive",
    .summary = "a cube whose emissive is far brighter than white glows past its edges",
    .frames = 60,
    .reference = "scene-emissive.png",
} };
}
}
