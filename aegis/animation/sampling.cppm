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

/// @brief What one step of a playing clip did (advanceClip)
/// @note The stretch of the clip it covered goes from 'from' to 'time' in the direction the clip plays, over the end and
///       on from the other one when 'wrapped'. Forwards it passed each t with from < t <= time, or with t > from or
///       t <= time when wrapped; backwards the comparisons turn around. 'from' is the time the step before ended at, so
///       the steps of a clip pass each t once per loop.
struct ClipStep
{
    /// @brief The time it ended at, as clipTime gives it
    float time{ 0.0f };
    /// @brief Whether it reached the end the clip plays towards (the start, backwards); never for a looping clip
    bool ended{ false };
    /// @brief The time the stretch it covered starts at. A step as long as a looping clip or longer covers it once, so
    ///        that is 'time', wrapped; one that doesn't move, or a looping clip of no duration, covers nothing ('time' too)
    float from{ 0.0f };
    /// @brief Whether a looping clip went over the end it plays towards
    bool wrapped{ false };
};

/// @brief Plays a clip of 'duration' seconds on from 'seconds' for 'deltaSeconds' at 'speed' (negative backwards):
///        wrapped when looping, else stopped at the end it plays towards
/// @note The speed is apart from the delta because it says which end that is, in a step of 0 seconds too.
[[nodiscard]] auto advanceClip(float seconds, float deltaSeconds, float speed, float duration, bool loop) -> ClipStep;
}
