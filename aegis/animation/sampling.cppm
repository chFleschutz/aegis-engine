export module aegis.animation:sampling;

import std;
import aegis.assets.data;
import aegis.math;

// Sampling an AnimationClip's channels as glTF defines it: step, linear (slerp for rotations) and cubic spline (Hermite
// with the stored tangents, rotations normalized). Before a channel's first key it holds the first value, after its last
// key the last value.
export namespace aegis::animation
{
/// @brief Whether the channel's keys fit its property and interpolation: at least one time, and one value per key (three
///        for a cubic spline) in the field of its property (vectors for a translation or a scale, rotations for a
///        rotation). The AnimationSystem leaves a channel out that isn't (with a warning).
[[nodiscard]] auto isValid(const assets::AnimationChannel& channel) -> bool;

/// @brief The value of a translation or scale channel at 'seconds'
/// @note The channel must be valid (isValid) and not a rotation.
[[nodiscard]] auto sampleVector(const assets::AnimationChannel& channel, float seconds) -> math::Float3;

/// @brief The value of a rotation channel at 'seconds', a unit quaternion
/// @note The channel must be valid (isValid) and a rotation.
[[nodiscard]] auto sampleRotation(const assets::AnimationChannel& channel, float seconds) -> math::Quat;

/// @brief The time in a clip of 'duration' seconds that 'seconds' plays: wrapped into [0, duration) when looping, else
///        clamped to [0, duration]. A clip of no duration plays time 0.
[[nodiscard]] auto clipTime(float seconds, float duration, bool loop) -> float;
}
