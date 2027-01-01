module aegis.animation;

import std;
import aegis.assets.data;
import aegis.core;
import aegis.math;
import aegis.world;
import :animation_system_impl;

namespace aegis::animation
{
namespace
{
using assets::AnimationChannel;
using assets::AnimationClip;
using assets::AnimationProperty;

// Starts the Animator over when its time is at the end it plays towards: a forwards one at or past the clip's
// duration goes to 0, a backwards one at or before 0 to the duration. Any other time is left alone.
void restart(Animator& animator, float duration)
{
    if (animator.speed >= 0.0f && animator.time >= duration)
        animator.time = 0.0f;
    else if (animator.speed < 0.0f && animator.time <= 0.0f)
        animator.time = duration;
}

// Starts the Animator as a playing world does at begin: a state restored from a save game is kept (and the flag
// cleared), else it plays by playOnBegin, its start waiting for the clip
void startOnBegin(Animator& animator)
{
    if (animator.stateSet)
        animator.stateSet = false;
    else if (animator.playOnBegin)
    {
        animator.playing = true;
        animator.startPending = true;
    }
    else
        animator.playing = false;
}

// Whether the Pose names a skeleton still loading
auto loading(const Pose& pose) -> bool
{
    return pose.skeleton.id().valid() && pose.skeleton.state() == assets::AssetState::Pending;
}

auto blend(const math::Float3& from, const math::Float3& to, float weight) -> math::Float3
{
    return weight >= 1.0f ? to : math::lerp(from, to, weight);
}

auto blend(const math::Quat& from, const math::Quat& to, float weight) -> math::Quat
{
    return weight >= 1.0f ? to : math::normalize(math::slerp(from, to, weight));
}

// Blends the channel's value at 'seconds' into a translation, rotation and scale by 'weight' (1 replaces them)
void apply(const AnimationChannel& channel, float seconds, float weight, math::Float3& translation, math::Quat& rotation, math::Float3& scale)
{
    switch (channel.property)
    {
    case AnimationProperty::Translation: translation = blend(translation, sampleVector(channel, seconds), weight); break;
    case AnimationProperty::Rotation: rotation = blend(rotation, sampleRotation(channel, seconds), weight); break;
    case AnimationProperty::Scale: scale = blend(scale, sampleVector(channel, seconds), weight); break;
    }
}

// Sets each of the Pose's joints to its skeleton's bind pose (Pose::builtFor's)
void bindPose(Pose& pose)
{
    const auto& joints = pose.builtFor->joints;
    pose.joints.resize(joints.size());
    for (std::size_t index = 0; index < joints.size(); ++index)
        pose.joints[index] = JointTransform{ .translation = joints[index].translation, .rotation = joints[index].rotation, .scale = joints[index].scale };
}

// Blends one property of a joint towards its bind value by 'weight'
void blendToBind(JointTransform& joint, const assets::Joint& bind, AnimationProperty property, float weight)
{
    switch (property)
    {
    case AnimationProperty::Translation: joint.translation = blend(joint.translation, bind.translation, weight); break;
    case AnimationProperty::Rotation: joint.rotation = blend(joint.rotation, bind.rotation, weight); break;
    case AnimationProperty::Scale: joint.scale = blend(joint.scale, bind.scale, weight); break;
    }
}
}

void moved(world::Registry& registry, world::Entity entity, const Transform& before, bool edit)
{
    if (!edit)
    {
        if (!registry.has<DynamicTag>(entity))
        {
            for (const auto below : registry.subtree(entity))
            {
                if (!registry.has<DynamicTag>(below))
                    registry.add<DynamicTag>(below);
            }
        }
        return;
    }
    const auto& transform = registry.get<Transform>(entity);
    const bool changed = before.location != transform.location || before.rotation != transform.rotation || before.scale != transform.scale;
    if (changed && !registry.has<DynamicTag>(entity))
        registry.markStaticDirty(entity);
}

auto waitsForLoading(const world::Registry& registry, world::Entity root) -> bool
{
    return std::ranges::any_of(registry.subtree(root), [&](world::Entity entity) {
        return registry.has<PendingInstance>(entity) || (registry.has<Pose>(entity) && loading(registry.get<Pose>(entity)));
    });
}

void AnimationSystem::Impl::warnOnce(const AnimationClip& clip, const AnimationChannel& channel, std::string_view why)
{
    if (warned.emplace(&clip, channel.target).second)
        log::warn("AnimationSystem: the channel of '{}' in the clip '{}' {}; it is left out", channel.target, clip.name, why);
}

void AnimationSystem::Impl::ensureBuilt(Pose& pose)
{
    auto skeleton = pose.skeleton.shared();
    if (skeleton == pose.builtFor)
        return;
    pose.builtFor = skeleton;
    pose.joints.clear();
    pose.matrices.clear();
    ++poseVersion;
    if (!skeleton)
    {
        pose.previousMatrices.clear();
        return;
    }
    bindPose(pose);
    computeMatrices(pose);
    pose.previousMatrices = pose.matrices;
}

void AnimationSystem::Impl::computeMatrices(Pose& pose)
{
    const auto& joints = pose.builtFor->joints;
    pose.matrices.resize(pose.joints.size(), math::Float4x4::identity());
    for (std::size_t index = 0; index < pose.joints.size(); ++index)
    {
        const auto& local = pose.joints[index];
        const auto matrix = math::transformMatrix(local.translation, local.rotation, local.scale);
        const auto parent = joints[index].parent;
        pose.matrices[index] = parent && *parent < index ? pose.matrices[*parent] * joints[index].parentOffset * matrix : matrix;
    }
}

auto AnimationSystem::Impl::bind(world::Registry& registry, world::Entity animator, std::shared_ptr<AnimationClip> clip, bool warnMissing) -> Binding
{
    Binding binding{ .clip = std::move(clip), .targets = {} };
    if (!binding.clip)
        return binding;

    std::vector<world::Entity> poses;
    std::vector<world::Entity> below;
    for (const auto entity : registry.subtree(animator))
    {
        if (registry.has<Pose>(entity) && registry.get<Pose>(entity).builtFor)
            poses.push_back(entity);
        if (entity != animator)
            below.push_back(entity);
    }

    const auto& channels = binding.clip->channels;
    for (std::uint32_t index = 0; index < channels.size(); ++index)
    {
        const auto& channel = channels[index];
        if (!isValid(channel))
        {
            warnOnce(*binding.clip, channel, "has keys that don't fit it");
            continue;
        }
        bool bound = false;
        for (const auto entity : poses)
        {
            const auto& joints = registry.get<Pose>(entity).builtFor->joints;
            const auto joint = std::ranges::find(joints, channel.target, &assets::Joint::name);
            if (joint == joints.end())
                continue;
            binding.targets.push_back(Target{ .channel = index, .entity = entity.id(), .joint = static_cast<std::uint32_t>(joint - joints.begin()) });
            bound = true;
        }
        if (bound)
            continue;
        const auto node = std::ranges::find_if(below, [&](world::Entity entity) { return registry.get<Name>(entity).name == channel.target; });
        if (node == below.end())
        {
            if (warnMissing)
                warnOnce(*binding.clip, channel, "names no joint or entity below its Animator");
            continue;
        }
        // Its JointAttachment rewrites its Transform after sampling, in the same update
        if (registry.has<JointAttachment>(*node))
        {
            warnOnce(*binding.clip, channel, "drives an entity that follows a joint, which overrides it");
            continue;
        }
        binding.targets.push_back(Target{ .channel = index, .entity = node->id(), .joint = NODE });
    }
    return binding;
}

void AnimationSystem::Impl::sample(world::Registry& registry, const Binding& binding, float seconds, float weight, bool edit)
{
    if (!binding.clip)
        return;
    const auto& channels = binding.clip->channels;
    for (const auto& target : binding.targets)
    {
        const world::Entity entity{ target.entity };
        if (!registry.valid(entity))
            continue;
        const auto& channel = channels[target.channel];
        if (target.joint != NODE)
        {
            if (!registry.has<Pose>(entity))
                continue;
            auto& pose = registry.get<Pose>(entity);
            if (target.joint >= pose.joints.size())
                continue;
            auto& joint = pose.joints[target.joint];
            apply(channel, seconds, weight, joint.translation, joint.rotation, joint.scale);
            continue;
        }
        auto& transform = registry.get<Transform>(entity);
        const auto before = transform;
        apply(channel, seconds, weight, transform.location, transform.rotation, transform.scale);
        moved(registry, entity, before, edit);
    }
}

void AnimationSystem::Impl::fadeToBind(world::Registry& registry, const Binding& from, const Binding& to, float weight)
{
    if (!from.clip)
        return;
    const auto property = [](const Binding& binding, const Target& target) { return binding.clip->channels[target.channel].property; };
    for (const auto& target : from.targets)
    {
        const world::Entity entity{ target.entity };
        if (target.joint == NODE || !registry.valid(entity) || !registry.has<Pose>(entity))
            continue;
        auto& pose = registry.get<Pose>(entity);
        if (target.joint >= pose.joints.size())
            continue;
        const bool driven = to.clip && std::ranges::any_of(to.targets, [&](const Target& other) {
            return other.entity == target.entity && other.joint == target.joint && property(to, other) == property(from, target);
        });
        if (!driven)
            blendToBind(pose.joints[target.joint], pose.builtFor->joints[target.joint], property(from, target), weight);
    }
}

AnimationSystem::AnimationSystem() :
    m_impl{ std::make_unique<Impl>() }
{
}

AnimationSystem::~AnimationSystem() = default;

void AnimationSystem::onAttach(world::Registry& registry)
{
    registry.onConstruct<Pose>().connect<&AnimationSystem::onPoseChanged>(this);
    registry.onDestroy<Pose>().connect<&AnimationSystem::onPoseChanged>(this);
    registry.onConstruct<Animator>().connect<&AnimationSystem::onAnimatorAdded>(this);
}

void AnimationSystem::onDetach(world::Registry& registry)
{
    registry.onConstruct<Pose>().disconnect(this);
    registry.onDestroy<Pose>().disconnect(this);
    registry.onConstruct<Animator>().disconnect(this);
    m_impl->bound.clear();
    m_impl->attachments.clear();
}

void AnimationSystem::onPoseChanged(entt::registry&, entt::entity)
{
    ++m_impl->poseVersion;
}

void AnimationSystem::onAnimatorAdded(entt::registry& registry, entt::entity entity)
{
    if (m_impl->begunInPlay)
        startOnBegin(registry.get<Animator>(entity));
}

void AnimationSystem::onBegin(world::Registry& registry)
{
    m_impl->begunInPlay = registry.time().mode == world::UpdateMode::Play;
    if (!m_impl->begunInPlay)
        return;
    for (auto&& [entity, animator] : registry.view<Animator>().each())
        startOnBegin(animator);
}

void AnimationSystem::onUpdate(world::Registry& registry, float deltaSeconds)
{
    auto& impl = *m_impl;
    const bool edit = registry.time().mode == world::UpdateMode::Edit;

    // Each update starts from the bind pose, so a joint no clip drives shows it
    for (auto&& [entity, pose] : registry.view<Pose>().each())
    {
        impl.ensureBuilt(pose);
        if (pose.builtFor)
            bindPose(pose);
    }

    // Bindings of Animators that are gone
    std::erase_if(impl.bound, [&](const auto& entry) {
        const world::Entity entity{ entry.first };
        return !registry.valid(entity) || !registry.has<Animator>(entity);
    });

    for (auto&& [id, animator] : registry.view<Animator>().each())
    {
        const world::Entity entity{ id };
        auto clip = animator.clip.shared();
        auto fadeFrom = animator.fadeFrom.shared();
        // Neither clip loaded: its Poses show the bind pose
        if (!clip && !fadeFrom)
            continue;

        auto& bound = impl.bound[id];
        const bool stale = bound.hierarchyVersion != registry.hierarchyVersion() || bound.poseVersion != impl.poseVersion;
        const bool rebindCurrent = stale || bound.current.clip != clip;
        const bool rebindFadeFrom = stale || bound.fadeFrom.clip != fadeFrom;
        if (rebindCurrent || rebindFadeFrom)
        {
            // While a scene instance or a Pose's skeleton below it loads, it binds the targets that exist without
            // warning about the rest, and binds again next update (the registry's hierarchy version is never 0 once an
            // entity exists), so the instance's targets and the skeleton's joints join once they are there
            const bool waiting = waitsForLoading(registry, entity);
            if (rebindCurrent)
                bound.current = impl.bind(registry, entity, clip, !waiting);
            if (rebindFadeFrom)
                bound.fadeFrom = impl.bind(registry, entity, fadeFrom, !waiting);
            bound.hierarchyVersion = waiting ? 0 : registry.hierarchyVersion();
        }
        bound.poseVersion = impl.poseVersion;

        if (!clip)
        {
            // A fade to a clip still loading holds the clip it fades from, where it is; the fade starts once the new
            // clip has loaded
            Impl::sample(registry, bound.fadeFrom, clipTime(animator.fadeFromTime, fadeFrom->duration, animator.loop), 1.0f, edit);
            continue;
        }

        // A start waited for the clip's duration (in edit mode too, so a paused play world shows the clip's start)
        if (animator.startPending)
        {
            restart(animator, clip->duration);
            animator.startPending = false;
        }

        if (!edit && animator.playing)
        {
            const float step = deltaSeconds * animator.speed;
            animator.time += step;
            if (animator.loop)
                animator.time = clipTime(animator.time, clip->duration, true);
            else
            {
                // Stops at the end it plays towards (the start, backwards)
                const bool ended = animator.speed >= 0.0f ? animator.time >= clip->duration : animator.time <= 0.0f;
                animator.time = std::clamp(animator.time, 0.0f, clip->duration);
                if (ended)
                {
                    // A fade longer than what was left of the clip ends with it, rather than hold half-way
                    animator.playing = false;
                    animator.fadeElapsed = animator.fadeDuration;
                }
            }
            if (fadeFrom)
            {
                animator.fadeFromTime = clipTime(animator.fadeFromTime + step, fadeFrom->duration, animator.loop);
                animator.fadeElapsed += std::abs(deltaSeconds);
            }
        }

        if (fadeFrom && animator.fadeElapsed >= animator.fadeDuration)
        {
            animator.fadeFrom = {};
            fadeFrom = nullptr;
            bound.fadeFrom = {};
        }

        if (fadeFrom)
        {
            const float weight = animator.fadeElapsed / animator.fadeDuration;
            Impl::sample(registry, bound.fadeFrom, clipTime(animator.fadeFromTime, fadeFrom->duration, animator.loop), 1.0f, edit);
            Impl::sample(registry, bound.current, clipTime(animator.time, clip->duration, animator.loop), weight, edit);
            Impl::fadeToBind(registry, bound.fadeFrom, bound.current, weight);
        }
        else
            Impl::sample(registry, bound.current, clipTime(animator.time, clip->duration, animator.loop), 1.0f, edit);
    }

    for (auto&& [entity, pose] : registry.view<Pose>().each())
    {
        if (!pose.builtFor)
            continue;
        pose.previousMatrices = pose.matrices;
        Impl::computeMatrices(pose);
    }

    impl.attach(registry, edit);
}

void AnimationSystem::onSnapshot(world::Registry& registry)
{
    for (auto&& [entity, animator] : registry.view<Animator>().each())
        animator.stateSet = true;
}

auto play(world::Registry& registry, world::Entity entity) -> bool
{
    if (!registry.valid(entity) || !registry.has<Animator>(entity))
        return false;
    auto& animator = registry.get<Animator>(entity);
    if (!animator.playing && !animator.loop)
    {
        // One that stopped at the end it plays towards starts over; a clip still loading has no duration yet, so the
        // AnimationSystem does that once it has loaded
        if (animator.clip)
            restart(animator, animator.clip->duration);
        else
            animator.startPending = true;
    }
    animator.playing = true;
    return true;
}

auto stop(world::Registry& registry, world::Entity entity) -> bool
{
    if (!registry.valid(entity) || !registry.has<Animator>(entity))
        return false;
    registry.get<Animator>(entity).playing = false;
    return true;
}

auto setClip(world::Registry& registry, world::Entity entity, assets::AssetRef<AnimationClip> clip) -> bool
{
    if (!registry.valid(entity) || !registry.has<Animator>(entity))
        return false;
    auto& animator = registry.get<Animator>(entity);
    animator.clip = std::move(clip);
    animator.time = 0.0f;
    animator.startPending = true;
    animator.fadeFrom = {};
    animator.fadeFromTime = 0.0f;
    animator.fadeElapsed = 0.0f;
    animator.fadeDuration = 0.0f;
    return true;
}

auto crossFade(world::Registry& registry, world::Entity entity, assets::AssetRef<AnimationClip> clip, float seconds) -> bool
{
    if (!registry.valid(entity) || !registry.has<Animator>(entity))
        return false;
    auto& animator = registry.get<Animator>(entity);
    if (!animator.clip || !(seconds > 0.0f))
    {
        setClip(registry, entity, std::move(clip));
        return play(registry, entity);
    }
    animator.fadeFrom = std::move(animator.clip);
    animator.fadeFromTime = animator.time;
    animator.fadeElapsed = 0.0f;
    animator.fadeDuration = seconds;
    animator.clip = std::move(clip);
    animator.time = 0.0f;
    animator.startPending = true;
    animator.playing = true;
    return true;
}

auto jointMatrix(const world::Registry& registry, world::Entity entity, std::string_view joint) -> std::optional<math::Float4x4>
{
    if (!registry.valid(entity) || !registry.has<Pose>(entity))
        return std::nullopt;
    const auto& pose = registry.get<Pose>(entity);
    if (!pose.builtFor)
        return std::nullopt;
    const auto& joints = pose.builtFor->joints;
    const auto found = std::ranges::find(joints, joint, &assets::Joint::name);
    const auto index = static_cast<std::size_t>(found - joints.begin());
    if (found == joints.end() || index >= pose.matrices.size())
        return std::nullopt;
    return pose.matrices[index];
}
}
