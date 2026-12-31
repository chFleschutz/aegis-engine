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
// A plane of an unlit, double-sided material in front of the main camera, with its back to it. Its meshlets all face away
// from the camera, so the GPU-driven path's normal cone test would drop them; drawn, the plane shows its color over a good
// part of the last frame.
class DoubleSidedCheck final : public SceneCheck
{
public:
    // In the second frame, as the camera has its global transform then
    auto beforeUpdate(FrameContext& context, std::uint32_t frame) -> std::expected<void, std::string> override
    {
        return frame == 1 ? addPlane(context) : std::expected<void, std::string>{};
    }

    auto verify(std::span<const std::byte> pixels, rhi::Extent2D /*extent*/) -> std::expected<void, std::string> override
    {
        const auto count = unlitPixels(pixels);
        constexpr std::size_t minimum{ 10000 };
        if (count < minimum)
            return std::unexpected{ std::format("{} pixels show the double-sided plane's back, fewer than {}", count, minimum) };
        std::println("Double-sided material verified: {} pixels show the plane's back", count);
        return {};
    }

private:
    static auto addPlane(FrameContext& context) -> std::expected<void, std::string>
    {
        auto& registry = context.world.registry();
        const auto mainCamera = context.world.mainCamera();
        if (!mainCamera)
            return std::unexpected{ "the scene has no main camera" };
        const auto camera = registry.get<GlobalTransform>(mainCamera);

        auto created = context.assets.createMaterial(context.assets.templates().unlit);
        if (!created)
            return std::unexpected{ describe(created.error()) };
        auto& material = *created;
        if (auto set = material->setParameter("color", unlitColor); !set)
            return std::unexpected{ assets::describe(set.error()) };
        material->setCullMode(rhi::CullMode::None);

        // plane.obj is 10 units square in its xy plane, its front facing +z.
        auto plane = instantiateModel(context.assets, context.world, "models/basic/plane.obj");
        if (!plane)
            return std::unexpected{ plane.error() };
        auto& transform = registry.get<Transform>(*plane);
        transform.location = camera.location() + camera.forward() * 1.5f;
        // Turns the plane's front (+z) to the camera's forward (+y), away from the camera.
        transform.rotation = camera.rotation() * math::Quat::fromAxisAngle(math::Float3{ 1.0f, 0.0f, 0.0f }, math::radians(-90.0f));
        transform.scale = math::Float3{ 0.05f };
        for (const auto entity : subtree(registry, *plane))
        {
            if (registry.has<MeshRenderer>(entity))
                registry.get<MeshRenderer>(entity).material = material;
            registry.markStaticDirty(entity);
        }
        return showUnlitColor(context.world);
    }
};

const RegisterSceneCheck<DoubleSidedCheck> registered{ {
    .name = "double-sided",
    .summary = "the back of a plane with a double-sided material is drawn",
} };
}
}
