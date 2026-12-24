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

// The view-space scale of 'viewModel' for a camera of the matrices 'camera'
auto viewSpaceScale(const CameraMatrices& camera, const ViewModel& viewModel) -> math::Float3
{
    // Sideways also by what the two fields of view differ in: a wider camera shows the same width smaller. The camera's
    // comes from its projection (math::perspective), not Camera::fov, which a script may have changed since.
    const float cameraTan = 1.0f / std::abs(camera.projection[1, 1]);
    const float sideways = cameraTan / std::tan(viewModel.fov * 0.5f) * viewModel.depthScale;
    return { sideways, sideways, viewModel.depthScale };
}

// What an entity is drawn through
struct Through
{
    const ViewModel& viewModel;
    const CameraMatrices& camera;
};

// None where viewModelTransform changes nothing
auto drawnThrough(const world::Registry& registry, world::Entity entity) -> std::optional<Through>
{
    // Most worlds have no ViewModel: only one that has looks through the entity's parents
    if (registry.time().beganIn != world::UpdateMode::Play || !registry.first<ViewModel>())
        return std::nullopt;
    const auto* viewModel = nearestViewModel(registry, entity);
    const auto camera = registry.first<MainCamera>();
    if (!viewModel || !camera || !registry.has<CameraMatrices>(camera))
        return std::nullopt;
    // A new camera's matrices are the identity until its first LateUpdate: scaling by them would be about the world's origin
    const auto& matrices = registry.get<CameraMatrices>(camera);
    if (matrices.projection == math::Float4x4::identity())
        return std::nullopt;
    return Through{ *viewModel, matrices };
}
}

auto viewModelMatrix(const math::Float4x4& model, const CameraMatrices& camera, const ViewModel& viewModel) -> math::Float4x4
{
    const auto scale = math::transformMatrix(math::Float3{ 0.0f }, math::Quat::identity(), viewSpaceScale(camera, viewModel));
    return camera.inverseView * scale * camera.view * model;
}

auto viewModelScale(const world::Registry& registry, world::Entity entity) -> math::Float3
{
    const auto through = drawnThrough(registry, entity);
    return through ? viewSpaceScale(through->camera, through->viewModel) : math::Float3{ 1.0f };
}

auto viewModelTransform(const world::Registry& registry, world::Entity entity) -> GlobalTransform
{
    return viewModelTransform(registry, entity, registry.get<GlobalTransform>(entity));
}

auto viewModelTransform(const world::Registry& registry, world::Entity entity, const GlobalTransform& transform) -> GlobalTransform
{
    const auto through = drawnThrough(registry, entity);
    return through ? GlobalTransform{ viewModelMatrix(transform.matrix, through->camera, through->viewModel) } : transform;
}
}
