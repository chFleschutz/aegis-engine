module aegis.world;

import std;
import aegis.math;

namespace aegis
{
namespace
{
// The ViewModel on 'entity' or on the nearest of its ancestors that has one; null without
auto nearestViewModel(const world::Registry& registry, world::Entity entity) -> const ViewModel*
{
    for (auto at = entity; at; at = registry.parent(at))
    {
        if (registry.has<ViewModel>(at))
            return &registry.get<ViewModel>(at);
    }
    return nullptr;
}

// The view-space scale of 'viewModel' for a camera of the field of view 'cameraFov'
auto viewSpaceScale(float cameraFov, const ViewModel& viewModel) -> math::Float3
{
    // Sideways also by what the two fields of view differ in: a wider camera shows the same width smaller
    const float sideways = std::tan(cameraFov * 0.5f) / std::tan(viewModel.fov * 0.5f) * viewModel.depthScale;
    return { sideways, sideways, viewModel.depthScale };
}

// What an entity is drawn through
struct Through
{
    const ViewModel& viewModel;
    const Camera& camera;
    const CameraMatrices& matrices;
};

// None where viewModelTransform changes nothing
auto drawnThrough(const world::Registry& registry, world::Entity entity) -> std::optional<Through>
{
    // Most worlds have no ViewModel: only one that has looks through the entity's parents
    if (registry.time().beganIn != world::UpdateMode::Play || !registry.first<ViewModel>())
        return std::nullopt;
    const auto* viewModel = nearestViewModel(registry, entity);
    const auto camera = registry.first<MainCamera>();
    if (!viewModel || !camera || !registry.has<Camera, CameraMatrices>(camera))
        return std::nullopt;
    return Through{ *viewModel, registry.get<Camera>(camera), registry.get<CameraMatrices>(camera) };
}
}

auto viewModelMatrix(const math::Float4x4& model, const CameraMatrices& camera, float cameraFov, const ViewModel& viewModel) -> math::Float4x4
{
    const auto scale = math::transformMatrix(math::Float3{ 0.0f }, math::Quat::identity(), viewSpaceScale(cameraFov, viewModel));
    return camera.inverseView * scale * camera.view * model;
}

auto viewModelScale(const world::Registry& registry, world::Entity entity) -> math::Float3
{
    const auto through = drawnThrough(registry, entity);
    return through ? viewSpaceScale(through->camera.fov, through->viewModel) : math::Float3{ 1.0f };
}

auto viewModelTransform(const world::Registry& registry, world::Entity entity) -> GlobalTransform
{
    return viewModelTransform(registry, entity, registry.get<GlobalTransform>(entity));
}

auto viewModelTransform(const world::Registry& registry, world::Entity entity, const GlobalTransform& transform) -> GlobalTransform
{
    const auto through = drawnThrough(registry, entity);
    return through ? GlobalTransform{ viewModelMatrix(transform.matrix, through->matrices, through->camera.fov, through->viewModel) } : transform;
}
}
