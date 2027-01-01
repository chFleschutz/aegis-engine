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

// A joint's local transform in its skeleton's bind pose
auto bindTransform(const assets::Joint& joint) -> JointTransform
{
    return JointTransform{ .translation = joint.translation, .rotation = joint.rotation, .scale = joint.scale };
}

// Sets each of the Pose's joints to its skeleton's bind pose (Pose::builtFor's)
void bindPose(Pose& pose)
{
    const auto& joints = pose.builtFor->joints;
    pose.joints.resize(joints.size());
    std::ranges::transform(joints, pose.joints.begin(), bindTransform);
}

// The Poses at or below the entity whose skeleton is built
auto builtPoses(const world::Registry& registry, world::Entity root) -> std::vector<world::Entity>
{
    auto poses = registry.subtree(root);
    std::erase_if(poses, [&](world::Entity entity) { return !registry.has<Pose>(entity) || !registry.get<Pose>(entity).builtFor; });
    return poses;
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

void ScratchPose::startFromPoses(const world::Registry& registry, std::span<const world::Entity> poses)
{
    m_poses.clear();
    m_joints.clear();
    for (const auto entity : poses)
    {
        const auto& joints = registry.get<Pose>(entity).joints;
        m_poses.push_back(Range{ .pose = entity, .first = m_joints.size(), .count = joints.size() });
        for (const auto& joint : joints)
            m_joints.push_back(Joint{ .transform = joint, .driven = {} });
    }
}

void ScratchPose::startFromBind(const world::Registry& registry, std::span<const world::Entity> poses)
{
    m_poses.clear();
    m_joints.clear();
    for (const auto entity : poses)
    {
        const auto& joints = registry.get<Pose>(entity).builtFor->joints;
        m_poses.push_back(Range{ .pose = entity, .first = m_joints.size(), .count = joints.size() });
        for (const auto& joint : joints)
            m_joints.push_back(Joint{ .transform = bindTransform(joint), .driven = {} });
    }
}

void ScratchPose::sample(const Binding& binding, float seconds)
{
    for (const auto& target : binding.joints)
    {
        const auto& pose = m_poses[target.pose];
        if (target.joint >= pose.count)
            continue;
        const auto& channel = binding.clip->channels[target.channel];
        auto& [transform, driven] = m_joints[pose.first + target.joint];
        apply(channel, seconds, 1.0f, transform.translation, transform.rotation, transform.scale);
        driven.set(std::to_underlying(channel.property));
    }
}

void ScratchPose::blend(const ScratchPose& other, float weight)
{
    for (auto&& [joint, to] : std::views::zip(m_joints, other.m_joints))
    {
        joint.driven |= to.driven;
        blendDriven(joint.transform, to.transform, joint.driven, weight);
    }
}

void ScratchPose::write(world::Registry& registry) const
{
    for (const auto& pose : m_poses)
    {
        auto& joints = registry.get<Pose>(pose.pose).joints;
        for (std::size_t index = 0; index < pose.count; ++index)
        {
            const auto& joint = m_joints[pose.first + index];
            blendDriven(joints[index], joint.transform, joint.driven, 1.0f);
        }
    }
}

void ScratchPose::blendDriven(JointTransform& joint, const JointTransform& to, std::bitset<3> driven, float weight)
{
    if (driven.test(std::to_underlying(AnimationProperty::Translation)))
        joint.translation = animation::blend(joint.translation, to.translation, weight);
    if (driven.test(std::to_underlying(AnimationProperty::Rotation)))
        joint.rotation = animation::blend(joint.rotation, to.rotation, weight);
    if (driven.test(std::to_underlying(AnimationProperty::Scale)))
        joint.scale = animation::blend(joint.scale, to.scale, weight);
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

auto AnimationSystem::Impl::bind(world::Registry& registry, world::Entity animator, std::span<const world::Entity> poses, std::shared_ptr<AnimationClip> clip, bool warnMissing) -> Binding
{
    Binding binding{ .clip = std::move(clip), .joints = {}, .nodes = {} };
    if (!binding.clip)
        return binding;

    auto below = registry.subtree(animator);
    std::erase(below, animator);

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
        for (std::uint32_t pose = 0; pose < poses.size(); ++pose)
        {
            const auto& joints = registry.get<Pose>(poses[pose]).builtFor->joints;
            const auto joint = std::ranges::find(joints, channel.target, &assets::Joint::name);
            if (joint == joints.end())
                continue;
            binding.joints.push_back(JointTarget{ .channel = index, .pose = pose, .joint = static_cast<std::uint32_t>(joint - joints.begin()) });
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
        binding.nodes.push_back(NodeTarget{ .channel = index, .entity = *node });
    }
    return binding;
}

void AnimationSystem::Impl::sample(world::Registry& registry, const Bound& bound, const Binding& binding, float seconds, bool edit)
{
    sampled.startFromPoses(registry, bound.poses);
    sampled.sample(binding, seconds);
    sampled.write(registry);
    sampleNodes(registry, binding, seconds, 1.0f, edit);
}

void AnimationSystem::Impl::sampleNodes(world::Registry& registry, const Binding& binding, float seconds, float weight, bool edit)
{
    for (const auto& [channel, entity] : binding.nodes)
    {
        if (!registry.valid(entity))
            continue;
        auto& transform = registry.get<Transform>(entity);
        const auto before = transform;
        apply(binding.clip->channels[channel], seconds, weight, transform.location, transform.rotation, transform.scale);
        moved(registry, entity, before, edit);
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
            bound.poses = builtPoses(registry, entity);
            if (rebindCurrent)
                bound.current = impl.bind(registry, entity, bound.poses, clip, !waiting);
            if (rebindFadeFrom)
                bound.fadeFrom = impl.bind(registry, entity, bound.poses, fadeFrom, !waiting);
            bound.hierarchyVersion = waiting ? 0 : registry.hierarchyVersion();
        }
        bound.poseVersion = impl.poseVersion;

        if (!clip)
        {
            // A fade to a clip still loading holds the clip it fades from, where it is; the fade starts once the new
            // clip has loaded
            impl.sample(registry, bound, bound.fadeFrom, clipTime(animator.fadeFromTime, fadeFrom->duration, animator.loop), edit);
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
            const auto step = advanceClip(animator.time, deltaSeconds, animator.speed, clip->duration, animator.loop);
            animator.time = step.time;
            if (step.ended)
            {
                // A fade longer than what was left of the clip ends with it, rather than hold half-way
                animator.playing = false;
                animator.fadeElapsed = animator.fadeDuration;
            }
            if (fadeFrom)
            {
                animator.fadeFromTime = advanceClip(animator.fadeFromTime, deltaSeconds, animator.speed, fadeFrom->duration, animator.loop).time;
                animator.fadeElapsed += std::abs(deltaSeconds);
            }
        }

        if (fadeFrom && animator.fadeElapsed >= animator.fadeDuration)
        {
            animator.fadeFrom = {};
            fadeFrom = nullptr;
            bound.fadeFrom = {};
        }

        const float seconds = clipTime(animator.time, clip->duration, animator.loop);
        if (!fadeFrom)
        {
            impl.sample(registry, bound, bound.current, seconds, edit);
            continue;
        }

        // The clip faded from starts at what the Poses hold, the one faded to at the bind pose: so a joint property only
        // the old one drives fades to its bind value, and one only the new one drives fades in from what it held
        const float weight = animator.fadeElapsed / animator.fadeDuration;
        const float fadeFromSeconds = clipTime(animator.fadeFromTime, fadeFrom->duration, animator.loop);
        impl.sampled.startFromPoses(registry, bound.poses);
        impl.sampled.sample(bound.fadeFrom, fadeFromSeconds);
        impl.fadedTo.startFromBind(registry, bound.poses);
        impl.fadedTo.sample(bound.current, seconds);
        impl.sampled.blend(impl.fadedTo, weight);
        impl.sampled.write(registry);
        Impl::sampleNodes(registry, bound.fadeFrom, fadeFromSeconds, 1.0f, edit);
        Impl::sampleNodes(registry, bound.current, seconds, weight, edit);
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
