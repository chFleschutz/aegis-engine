export module aegis.world:view_model;

import std;
import aegis.math;
import :components;
import :entity;
import :registry;
import :render_components;

// Where an entity under a ViewModel is drawn. The instance bridge and the frame scene draw with it, and a script asks it
// where something held is on screen.

export namespace aegis
{
/// @brief 'model' as it is drawn through 'viewModel' by a camera of the matrices 'camera' (a math::perspective
///        projection): scaled in the camera's view space so that it covers the screen as a camera of ViewModel::fov
///        would show it, at ViewModel::depthScale times its distance.
/// @note The scale is not uniform unless the two fields of view are equal, so the result can have shear.
[[nodiscard]] auto viewModelMatrix(const math::Float4x4& model, const CameraMatrices& camera, const ViewModel& viewModel) -> math::Float4x4;

/// @brief The scale viewModelTransform applies to the entity in the main camera's view space: x and y across the view, z
///        along it. 1 on every axis where viewModelTransform changes nothing.
/// @note For what turns to the camera, whose size across the view must not depend on how its entity is turned.
[[nodiscard]] auto viewModelScale(const world::Registry& registry, world::Entity entity) -> math::Float3;

/// @brief The entity's global transform as it is drawn: through the nearest ViewModel on it or above it and the main
///        camera. It is the GlobalTransform as it is without a ViewModel, without a main camera (one with a Camera),
///        before a new main camera's first LateUpdate and in a world that did not begin in Play (world::Time::beganIn).
/// @note A tracer that starts at a held weapon's muzzle starts at its location. The camera's matrices are written in
///       LateUpdate, so before it, as in a script's update, this is through last frame's camera.
/// @note The matrix has shear unless the two fields of view are equal: use its location and its single axes (forward()),
///       not rotation().
[[nodiscard]] auto viewModelTransform(const world::Registry& registry, world::Entity entity) -> GlobalTransform;

/// @brief Like viewModelTransform(registry, entity), for 'transform' in place of the entity's own global transform: what
///        the entity draws elsewhere, as a skinned renderer does at its Pose entity.
[[nodiscard]] auto viewModelTransform(const world::Registry& registry, world::Entity entity, const GlobalTransform& transform) -> GlobalTransform;
}
