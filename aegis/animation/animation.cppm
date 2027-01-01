// aegis.animation: animation clips played on skeleton poses and entities. An Animator plays a clip on the Poses at or
// below its entity (joints as data, not entities) and on the entities below it that the clip's channels name; one
// AnimationSystem per world advances and samples them. An AnimationLayer plays a clip over part of those Poses. A
// JointAttachment makes an entity follow one joint of a Pose.
//
// Partitions:
//   :sampling               Sampling a clip's channels as glTF defines it (step, linear, cubic spline) and advancing a clip's time.
//   :components             Pose, Animator, AnimationLayer and JointAttachment, and registerComponents (which registers SkinnedMeshRenderer too).
//   :skinned_mesh_renderer  SkinnedMeshRenderer, a mesh drawn by a Pose on another entity.
//   :animation_system       AnimationSystem: binds, advances and samples the Animators and AnimationLayers, computes
//                           the Poses' matrices and moves the attached entities. Emits ClipMarkerReached and ClipFinished.
//
// Implementation partitions, aegis.animation's own and not exported:
//   :animation_system_impl  AnimationSystem::Impl: an AnimationSystem's state and how it binds and samples the Animators
//                           and AnimationLayers and moves the attached entities.
export module aegis.animation;

export import :sampling;
export import :components;
export import :skinned_mesh_renderer;
export import :animation_system;
