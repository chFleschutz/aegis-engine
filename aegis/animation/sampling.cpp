module aegis.animation;

import std;
import aegis.assets.data;
import aegis.math;

namespace aegis::animation
{
namespace
{
using assets::AnimationChannel;
using assets::AnimationInterpolation;
using assets::AnimationProperty;

// Where 'seconds' falls among the keys: the key at or before it and the weight towards the next one. A time before the
// first key or past the last gives that key with weight 0 (so the next key is the same one).
struct Segment
{
    std::size_t key{ 0 };
    std::size_t next{ 0 };
    float weight{ 0.0f };
    float length{ 0.0f }; // Seconds between the two keys
};

auto findSegment(const std::vector<float>& times, float seconds) -> Segment
{
    if (seconds <= times.front())
        return {};
    const auto last = times.size() - 1;
    if (seconds >= times.back())
        return Segment{ .key = last, .next = last };
    // The first key after 'seconds', which exists and isn't the first: 'seconds' lies between the first and the last
    const auto after = static_cast<std::size_t>(std::ranges::upper_bound(times, seconds) - times.begin());
    const auto key = after - 1;
    const float length = times[after] - times[key];
    const float weight = length > 0.0f ? (seconds - times[key]) / length : 1.0f;
    return Segment{ .key = key, .next = after, .weight = weight, .length = length };
}

// The weights of a cubic Hermite spline at 's' in [0, 1]: of the start value, its out-tangent, the end value and its
// in-tangent (glTF's appendix C; the tangents are scaled by the segment's length).
struct HermiteWeights
{
    float start;
    float startTangent;
    float end;
    float endTangent;
};

auto hermite(float s) -> HermiteWeights
{
    const float s2 = s * s;
    const float s3 = s2 * s;
    return HermiteWeights{
        .start = 2.0f * s3 - 3.0f * s2 + 1.0f,
        .startTangent = s3 - 2.0f * s2 + s,
        .end = -2.0f * s3 + 3.0f * s2,
        .endTangent = s3 - s2,
    };
}

// A key's value in a channel's values: a cubic spline stores in-tangent, value and out-tangent per key
template<typename T>
auto keyValue(const std::vector<T>& values, AnimationInterpolation interpolation, std::size_t key) -> const T&
{
    return interpolation == AnimationInterpolation::CubicSpline ? values[key * 3 + 1] : values[key];
}

auto toVector(const math::Quat& q) -> math::Float4
{
    return math::Float4{ q.x, q.y, q.z, q.w };
}

auto toQuat(const math::Float4& v) -> math::Quat
{
    return math::Quat::fromXyzw(v.x, v.y, v.z, v.w);
}

}

auto isValid(const AnimationChannel& channel) -> bool
{
    if (channel.times.empty())
        return false;
    const std::size_t perKey = channel.interpolation == AnimationInterpolation::CubicSpline ? 3 : 1;
    const std::size_t expected = channel.times.size() * perKey;
    if (channel.property == AnimationProperty::Rotation)
        return channel.rotations.size() == expected;
    return channel.vectors.size() == expected;
}

auto sampleVector(const AnimationChannel& channel, float seconds) -> math::Float3
{
    const auto& values = channel.vectors;
    const auto segment = findSegment(channel.times, seconds);
    const auto& start = keyValue(values, channel.interpolation, segment.key);
    if (segment.key == segment.next || channel.interpolation == AnimationInterpolation::Step)
        return start;
    const auto& end = keyValue(values, channel.interpolation, segment.next);
    if (channel.interpolation == AnimationInterpolation::Linear)
        return math::lerp(start, end, segment.weight);
    const auto weights = hermite(segment.weight);
    return start * weights.start + values[segment.key * 3 + 2] * (weights.startTangent * segment.length) + end * weights.end +
           values[segment.next * 3] * (weights.endTangent * segment.length);
}

auto sampleRotation(const AnimationChannel& channel, float seconds) -> math::Quat
{
    const auto& values = channel.rotations;
    const auto segment = findSegment(channel.times, seconds);
    const auto& start = keyValue(values, channel.interpolation, segment.key);
    if (segment.key == segment.next || channel.interpolation == AnimationInterpolation::Step)
        return math::normalize(start);
    const auto& end = keyValue(values, channel.interpolation, segment.next);
    if (channel.interpolation == AnimationInterpolation::Linear)
        return math::normalize(math::slerp(start, end, segment.weight));
    // Hermite on the quaternions' components (glTF's tangents are not unit quaternions), then normalized
    const auto weights = hermite(segment.weight);
    const auto value = toVector(start) * weights.start + toVector(values[segment.key * 3 + 2]) * (weights.startTangent * segment.length) +
                       toVector(end) * weights.end + toVector(values[segment.next * 3]) * (weights.endTangent * segment.length);
    return math::normalize(toQuat(value));
}

auto clipTime(float seconds, float duration, bool loop) -> float
{
    if (!(duration > 0.0f))
        return 0.0f;
    if (!loop)
        return std::clamp(seconds, 0.0f, duration);
    const float wrapped = std::fmod(seconds, duration);
    return wrapped < 0.0f ? wrapped + duration : wrapped;
}

auto advanceClip(float seconds, float deltaSeconds, float speed, float duration, bool loop) -> ClipStep
{
    const bool forwards = speed >= 0.0f;
    const float step = deltaSeconds * speed;
    if (!loop)
    {
        const float end = seconds + step;
        return ClipStep{ .time = clipTime(end, duration, false), .ended = forwards ? end >= duration : end <= 0.0f, .from = clipTime(seconds, duration, false) };
    }

    // The duration itself is kept, not wrapped to 0: a clip played backwards starts there
    const float start = seconds >= 0.0f && seconds <= duration ? seconds : clipTime(seconds, duration, true);
    const float end = start + step;
    const float time = clipTime(end, duration, true);
    if (end == start || !(duration > 0.0f))
        return ClipStep{ .time = time, .from = time };
    if (std::abs(step) >= duration)
        return ClipStep{ .time = time, .from = time, .wrapped = true };
    return ClipStep{ .time = time, .from = start, .wrapped = forwards ? end >= duration : end < 0.0f };
}
}
