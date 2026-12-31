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
class UnlitCheck final : public SceneCheck
{
public:
    // In the second frame, as the camera has its global transform then
    auto beforeUpdate(FrameContext& context, std::uint32_t frame) -> std::expected<void, std::string> override
    {
        return frame == 1 ? addUnlitCubes(context) : std::expected<void, std::string>{};
    }

    // The unlit cube shows its color as it is, over a good part of the frame.
    auto verify(std::span<const std::byte> pixels, rhi::Extent2D /*extent*/) -> std::expected<void, std::string> override
    {
        const auto count = unlitPixels(pixels);
        constexpr std::size_t minimum{ 1000 };
        if (count < minimum)
            return std::unexpected{ std::format("{} pixels show the unlit cube's colour unlit, fewer than {}", count, minimum) };
        std::println("Unlit material verified: {} pixels show the unlit cube's colour unlit", count);
        return {};
    }

private:
    // An unlit cube to the right of a PBR one, side by side in front of the main camera, both instances of the engine's
    // cube.
    auto addUnlitCubes(FrameContext& context) -> std::expected<void, std::string>
    {
        auto& registry = context.world.registry();
        std::optional<GlobalTransform> camera;
        for (auto&& [entity, cameraComponent, transform] : registry.view<Camera, GlobalTransform>().each())
            camera = transform;
        if (!camera)
            return std::unexpected{ "the scene has no camera" };

        auto unlitCreated = context.assets.createMaterial(context.assets.templates().unlit);
        if (!unlitCreated)
            return std::unexpected{ describe(unlitCreated.error()) };
        auto& unlit = *unlitCreated;
        if (auto set = unlit->setParameter("color", unlitColor); !set)
            return std::unexpected{ assets::describe(set.error()) };
        const auto pbrCreated = context.assets.createMaterial();
        if (!pbrCreated)
            return std::unexpected{ describe(pbrCreated.error()) };
        const auto& pbr = *pbrCreated;

        for (const auto& [material, side] : { std::pair{ unlit, 1.0f }, std::pair{ pbr, -1.0f } })
        {
            auto cube = instantiateLoaded(context.assets, context.world, assets::engine::cube);
            if (!cube)
                return std::unexpected{ describe(cube.error()) };
            auto& transform = registry.get<Transform>(*cube);
            transform.location = camera->location() + camera->forward() * 1.5f + camera->right() * (0.6f * side);
            transform.rotation = camera->rotation();
            transform.scale = math::Float3{ 0.2f };
            for (const auto entity : subtree(registry, *cube))
            {
                if (registry.has<MeshRenderer>(entity))
                    registry.get<MeshRenderer>(entity).material = material;
                registry.markStaticDirty(entity);
            }
        }

        return showUnlitColor(context.world);
    }
};

const RegisterSceneCheck<UnlitCheck> registered{ {
    .name = "unlit",
    .summary = "an unlit cube beside a PBR one shows its color unlit",
} };
}
}
