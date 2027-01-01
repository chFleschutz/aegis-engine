module aegis.test;

import std;
import aegis.engine;
import aegis.math;
import aegis.render_bridge;
import aegis.world;

namespace aegis::test
{
namespace
{
// How far the wall and the middle of the cube that reaches through it are from the main camera, in meters: at the default
// depth scale even the cube's near end, about 0.45 m away, is drawn beyond the camera's near plane of 0.1.
constexpr float viewModelWallDistance{ 0.7f };

class ViewModelCheck final : public SceneCheck
{
public:
    // Added in the second frame, as the camera has its global transform then
    auto beforeUpdate(FrameContext& context, std::uint32_t frame) -> std::expected<void, std::string> override
    {
        if (frame == 1)
            return addViewModel(context);
        return isLastFrame(frame) ? verifyViewModel(context) : std::expected<void, std::string>{};
    }

private:
    // A grey wall viewModelWallDistance ahead of the main camera, and below the camera in the hierarchy an orange cube with
    // a ViewModel, turned, that reaches through the wall. Drawn where it is, the wall would cut it. Both are static, as the
    // camera is.
    auto addViewModel(FrameContext& context) -> std::expected<void, std::string>
    {
        auto& registry = context.world.registry();
        const auto camera = context.world.mainCamera();
        if (!camera)
            return std::unexpected{ "the scene has no main camera" };

        const auto add = [&](const Transform& transform, const math::Float3& albedo) -> std::expected<world::Entity, std::string> {
            const auto material = context.assets.createMaterial();
            if (!material)
                return std::unexpected{ describe(material.error()) };
            if (auto set = (*material)->setParameter("albedo", albedo); !set)
                return std::unexpected{ assets::describe(set.error()) };
            if (auto set = (*material)->setParameter("roughness", 0.6f); !set)
                return std::unexpected{ assets::describe(set.error()) };
            const auto cube = instantiateLoaded(context.assets, context.world, assets::engine::cube);
            if (!cube)
                return std::unexpected{ describe(cube.error()) };
            if (auto attached = registry.setParent(*cube, camera); !attached)
                return std::unexpected{ std::string{ world::describe(attached.error()) } };
            registry.get<Transform>(*cube) = transform;
            for (const auto entity : subtree(registry, *cube))
            {
                if (registry.has<MeshRenderer>(entity))
                    registry.get<MeshRenderer>(entity).material = *material;
                registry.markStaticDirty(entity);
            }
            return *cube;
        };

        // The camera's forward is +Y, its up +Z
        const auto wall = add({ .location = { 0.1f, viewModelWallDistance, 0.0f }, .scale = { 0.6f, 0.02f, 0.5f } }, math::Float3{ 0.4f });
        if (!wall)
            return std::unexpected{ wall.error() };
        const auto turned = math::Quat::fromEuler(math::Float3{ math::radians(20.0f), 0.0f, math::radians(30.0f) });
        const auto held = add({ .location = { 0.1f, viewModelWallDistance, -0.06f }, .rotation = turned, .scale = { 0.1f, 0.45f, 0.1f } },
            math::Float3{ 1.0f, 0.25f, 0.02f });
        if (!held)
            return std::unexpected{ held.error() };
        registry.add<ViewModel>(*held);
        m_viewModel = *held;
        return {};
    }

    // The cube's instance is a dynamic one, drawn nearer to the camera than the wall.
    auto verifyViewModel(const FrameContext& context) const -> std::expected<void, std::string>
    {
        if (!m_viewModel)
            return std::unexpected{ "no view model was added" };
        auto& registry = context.world.registry();
        const auto& store = context.instances(context.world);
        const auto camera = registry.get<GlobalTransform>(context.world.mainCamera());
        std::size_t checked{ 0 };
        for (const auto entity : subtree(registry, m_viewModel))
        {
            if (!registry.has<RenderInstance>(entity))
                continue;
            const auto id = registry.get<RenderInstance>(entity).id;
            if (!id)
                return std::unexpected{ "the cube has no instance" };
            if (!store.isDynamic(*id))
                return std::unexpected{ "the cube's instance is static, so it would not follow the camera" };
            const math::Float3 drawn{ store.get(*id).model.column(3) };
            const float distance = math::dot(drawn - camera.location(), camera.forward());
            const float expected = ViewModel{}.depthScale * viewModelWallDistance;
            if (std::abs(distance - expected) > 1e-4f)
                return std::unexpected{ std::format("the cube is drawn {} m from the camera, not {} m", distance, expected) };
            ++checked;
        }
        if (checked == 0)
            return std::unexpected{ "the cube has no mesh renderer" };
        std::println("View model verified: drawn as a dynamic instance at {} times its distance, in front of the wall", ViewModel{}.depthScale);
        return {};
    }

    world::Entity m_viewModel; // The cube with a ViewModel
};

const RegisterSceneCheck<ViewModelCheck> registered{ {
    .name = "view-model",
    .summary = "a cube with a ViewModel shows whole in front of the wall it reaches through",
    .frames = 60,
    .reference = "scene-view-model.png",
} };
}
}
