// aegis.animation: animation clips played on skeleton poses and entities. An Animator plays a clip on the Poses at or
// below its entity (joints as data, not entities) and on the entities below it that the clip's channels name; one
// AnimationSystem per world advances and samples them.
//
// Partitions:
//   :sampling          Sampling a clip's channels as glTF defines it (step, linear, cubic spline) and wrapping a clip's time.
//   :components        Pose and Animator, and registerComponents.
//   :animation_system  AnimationSystem: binds, advances and samples the Animators and computes the Poses' matrices.
export module aegis.animation;

export import :sampling;
export import :components;
export import :animation_system;
