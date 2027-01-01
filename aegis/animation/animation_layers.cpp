module aegis.animation;

import std;
import aegis.assets.data;
import aegis.core;
import aegis.math;
import aegis.world;
import :animation_system_impl;

// The AnimationLayers: AnimationSystem::Impl's part of them and the functions scripts call
namespace aegis::animation
{
namespace
{
// Whether the joint is the one of that name or below it
auto isAtOrBelow(const assets::Skeleton& skeleton, std::uint32_t joint, std::string_view name) -> bool
{
    for (std::optional<std::uint32_t> at = joint; at; at = skeleton.joints[*at].parent)
    {
        if (skeleton.joints[*at].name == name)
            return true;
    }
    return false;
}

// The seconds until the layer's clip ends: none left at the end it plays towards, endless for one that loops or stands
auto secondsLeft(const AnimationLayer& layer, float duration) -> float
{
    if (layer.loop || layer.speed == 0.0f)
        return std::numeric_limits<float>::infinity();
    return (layer.speed > 0.0f ? duration - layer.time : layer.time) / std::abs(layer.speed);
}

// The layer's level after a step of 'seconds' (more than 0) that left 'left' seconds of its clip
auto levelAfter(const AnimationLayer& layer, float seconds, float left) -> float
{
    float level = 0.0f;
    if (layer.playing)
        level = layer.fadeIn > 0.0f ? std::min(layer.level + seconds / layer.fadeIn, 1.0f) : 1.0f;
    else if (layer.fadeOut > 0.0f)
        level = std::max(layer.level - seconds / layer.fadeOut, 0.0f);
    if (!(left < layer.fadeOut))
        return level;
    // Near the clip's end it follows the line that reaches 0 there over fadeOut. One above that line, whose clip was
    // replaced by a shorter one, falls evenly from where it is instead of jumping down to it.
    return std::min(level, std::max(left / layer.fadeOut, layer.level * left / (left + seconds)));
}
}

void AnimationSystem::Impl::applyLayers(world::Registry& registry, float deltaSeconds, bool edit)
{
    // Bindings of layers that are gone
    std::erase_if(boundLayers, [&](const auto& entry) {
        const world::Entity entity{ entry.first };
        return !registry.valid(entity) || !registry.has<AnimationLayer>(entity);
    });

    std::vector<world::Entity> layers;
    for (auto&& [id, layer] : registry.view<AnimationLayer>().each())
    {
        if (layer.playing || layer.level > 0.0f)
            layers.emplace_back(id);
    }
    sortParentsFirst(registry, layers);

    for (const auto entity : layers)
    {
        auto& layer = registry.get<AnimationLayer>(entity);
        const auto clip = layer.clip.shared();
        if (!clip)
            continue;

        // A start waited for the clip's duration
        if (layer.startPending)
        {
            layer.time = startTime(layer.time, layer.speed, clip->duration);
            layer.startPending = false;
        }

        // One that was stopped plays on until it has faded out
        if (!edit && deltaSeconds > 0.0f)
        {
            const auto step = advance(layer, deltaSeconds, 1.0f, clip->duration);
            layer.level = step.clip.ended ? 0.0f : levelAfter(layer, deltaSeconds, secondsLeft(layer, clip->duration));
            // One stopped without a fade-out was gone at once
            if (layer.playing || layer.fadeOut > 0.0f)
                emitMarkers(registry, entity, layer.clip, step);
            if (step.finished && layer.playing)
                registry.events().emit(ClipFinished{ .entity = entity, .clip = layer.clip });
            if (step.clip.ended)
                layer.playing = false;
        }

        const float share = layer.level * math::saturate(layer.weight);
        if (!(share > 0.0f))
            continue;

        auto& bound = boundLayers[entity.id()];
        bindLayer(registry, entity, layer, clip, bound);
        shown.pose.startFromPoses(registry, bound.poses);
        fadedTo.pose.startFromPoses(registry, bound.poses);
        fadedTo.pose.sample(bound.binding, layer.time);
        shown.pose.blend(fadedTo.pose, share);
        shown.pose.write(registry);
    }
}

void AnimationSystem::Impl::bindLayer(const world::Registry& registry, world::Entity entity, const AnimationLayer& layer, const std::shared_ptr<assets::AnimationClip>& clip, BoundLayer& bound)
{
    if (bound.binding.clip == clip && bound.joint == layer.joint && bound.hierarchyVersion == registry.hierarchyVersion() && bound.poseVersion == poseVersion)
        return;

    const bool waiting = waitsForLoading(registry, entity);
    bound.poses = builtPoses(registry, entity);
    bound.binding = Binding{ .clip = clip, .joints = {}, .nodes = {} };
    bound.joint = layer.joint;
    // The registry's hierarchy version is never 0 once an entity exists
    bound.hierarchyVersion = waiting ? 0 : registry.hierarchyVersion();
    bound.poseVersion = poseVersion;

    const auto skeletonOf = [&](world::Entity pose) -> const assets::Skeleton& { return *registry.get<Pose>(pose).builtFor; };
    if (!layer.joint.empty() && std::ranges::none_of(bound.poses, [&](world::Entity pose) { return std::ranges::contains(skeletonOf(pose).joints, layer.joint, &assets::Joint::name); }))
    {
        if (!waiting && warnedLayers.emplace(entity.id(), layer.joint).second)
            log::warn("AnimationSystem: the AnimationLayer of '{}' plays on the joint '{}', which no Pose at or below it has; it moves nothing", registry.get<Name>(entity).name, layer.joint);
        return;
    }

    for (std::uint32_t index = 0; index < clip->channels.size(); ++index)
    {
        const auto& channel = clip->channels[index];
        if (!isValid(channel))
            warnOnce(*clip, channel, "has keys that don't fit it");
        else if (!bindJoints(registry, bound.poses, bound.binding, index) && !waiting)
            warnOnce(*clip, channel, "names no joint below its AnimationLayer, which moves no entities");
    }
    if (!layer.joint.empty())
        std::erase_if(bound.binding.joints, [&](const JointTarget& target) { return !isAtOrBelow(skeletonOf(bound.poses[target.pose]), target.joint, layer.joint); });
}

namespace
{
// The AnimationLayer of an entity a script calls 'call' on ("play"), or null after a warning that says why there is none
auto layerOrWarn(Entity entity, std::string_view call) -> AnimationLayer*
{
    auto* layer = entity.tryGet<AnimationLayer>();
    if (!layer)
        entity.warnOnce(std::format("Cannot {} the animation layer: {}", call, entity ? "it has no AnimationLayer" : "the entity is null or gone"));
    return layer;
}
}

auto playLayer(Entity entity, assets::AssetRef<assets::AnimationClip> clip) -> bool
{
    auto* found = layerOrWarn(entity, "play");
    if (!found || !clipComesOrWarn(entity, "play", "animation layer", clip))
        return false;
    auto& layer = *found;
    layer.clip = std::move(clip);
    layer.time = 0.0f;
    layer.playing = true;
    layer.startPending = true;
    layer.startMarkersDue = true;
    // A clip still loading adds nothing, so it fades in from there once it has loaded
    if (!layer.clip.shared())
        layer.level = 0.0f;
    return true;
}

auto stopLayer(Entity entity) -> bool
{
    auto* layer = layerOrWarn(entity, "stop");
    if (!layer)
        return false;
    layer->playing = false;
    return true;
}
}
