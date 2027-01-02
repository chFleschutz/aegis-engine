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

// Starts the Animator or AnimationLayer as a playing world does at begin: a state restored from a save game is kept (and
// the flag cleared), else it plays by playOnBegin, its start waiting for the clip
template<typename T>
void startOnBegin(T& player)
{
    // A restored clip that loops may be back at its start, whose markers it passed on the way; one that doesn't is there
    // only before its first step
    player.startMarkersDue = !(player.stateSet && player.playing && player.loop);
    if (player.stateSet)
        player.stateSet = false;
    else if (player.playOnBegin)
    {
        player.playing = true;
        player.startPending = true;
    }
    else
        player.playing = false;
}

void startAnimatorOnBegin(Animator& animator)
{
    const bool restored = animator.stateSet;
    startOnBegin(animator);
    // A save game doesn't keep that a start still waits, but a backwards one-shot is at 0 and plays only while its start
    // waits. Not every one that plays, as for a layer: while only the blendClip is loaded, the start would compare a time
    // in seconds into the clip with the blendClip's length.
    if (restored && animator.playing && !animator.loop && animator.speed < 0.0f && animator.time <= 0.0f)
        animator.startPending = true;
}

void startLayerOnBegin(AnimationLayer& layer)
{
    const bool restored = layer.stateSet;
    startOnBegin(layer);
    // One that was stopped still moves until it has faded out
    if (restored && layer.loop && layer.level > 0.0f)
        layer.startMarkersDue = false;
    // A save game doesn't keep that a start still waits, but only such a layer plays while its time is at the end it plays
    // towards, which is all that a pending start moves
    layer.startPending = layer.playing;
}

// Whether the reference's asset still loads. One without a slot doesn't: it is pending too, but no load fills it.
template<typename T>
auto loading(const assets::AssetRef<T>& ref) -> bool
{
    return ref.slot() && ref.state() == assets::AssetState::Pending;
}

auto blend(const math::Float3& from, const math::Float3& to, float weight) -> math::Float3
{
    return weight >= 1.0f ? to : math::lerp(from, to, weight);
}

auto blend(const math::Quat& from, const math::Quat& to, float weight) -> math::Quat
{
    return weight >= 1.0f ? to : math::normalize(math::slerp(from, to, weight));
}

// Sets the property the channel drives to its value at 'seconds'
void sampleInto(DrivenTransform& target, const AnimationChannel& channel, float seconds)
{
    auto& transform = target.transform;
    switch (channel.property)
    {
    case AnimationProperty::Translation: transform.location = sampleVector(channel, seconds); break;
    case AnimationProperty::Rotation: transform.rotation = sampleRotation(channel, seconds); break;
    case AnimationProperty::Scale: transform.scale = sampleVector(channel, seconds); break;
    }
    target.driven.set(std::to_underlying(channel.property));
}

// Blends the driven properties towards those of 'to' by 'weight' (1 replaces them)
void blendDriven(JointTransform& transform, const JointTransform& to, std::bitset<3> driven, float weight)
{
    if (driven.test(std::to_underlying(AnimationProperty::Translation)))
        transform.location = blend(transform.location, to.location, weight);
    if (driven.test(std::to_underlying(AnimationProperty::Rotation)))
        transform.rotation = blend(transform.rotation, to.rotation, weight);
    if (driven.test(std::to_underlying(AnimationProperty::Scale)))
        transform.scale = blend(transform.scale, to.scale, weight);
}

// A joint's local transform in its skeleton's bind pose
auto bindTransform(const assets::Joint& joint) -> JointTransform
{
    return JointTransform{ .location = joint.translation, .rotation = joint.rotation, .scale = joint.scale };
}

// Sets each of the Pose's joints to its skeleton's bind pose (Pose::builtFor's)
void bindPose(Pose& pose)
{
    const auto& joints = pose.builtFor->joints;
    pose.joints.resize(joints.size());
    std::ranges::transform(joints, pose.joints.begin(), bindTransform);
}
}

auto PlayedClips::loaded(const assets::AssetRef<AnimationClip>& clip, const assets::AssetRef<AnimationClip>& blendClip, float blend) -> PlayedClips
{
    PlayedClips played{ .clip = clip.shared(), .blendClip = blendClip.shared() };
    if (played.clip && played.blendClip)
        played.blend = math::saturate(blend);
    else if (played.blendClip)
        played.blend = 1.0f;
    return played;
}

auto PlayedClips::countsBlendClip() const -> bool
{
    return blendClip && (!clip || (!(clip->duration > 0.0f) && blendClip->duration > 0.0f));
}

auto PlayedClips::duration() const -> float
{
    const auto& counted = countsBlendClip() ? blendClip : clip;
    return counted ? counted->duration : 0.0f;
}

auto PlayedClips::rate() const -> float
{
    // A clip of no length doesn't change the cycle's
    if (!clip || !blendClip || !(clip->duration > 0.0f) || !(blendClip->duration > 0.0f))
        return 1.0f;
    return clip->duration / math::lerp(clip->duration, blendClip->duration, blend);
}

auto PlayedClips::inStep(const AnimationClip& either, float seconds) const -> float
{
    if (&either == (countsBlendClip() ? blendClip : clip).get())
        return seconds;
    return duration() > 0.0f ? seconds / duration() * either.duration : 0.0f;
}

auto PlayedClips::secondsInto(const AnimationClip& either, float time, bool loop) const -> float
{
    return inStep(either, clipTime(time, duration(), loop));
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
        return registry.has<PendingInstance>(entity) || (registry.has<Pose>(entity) && loading(registry.get<Pose>(entity).skeleton));
    });
}

auto builtPoses(const world::Registry& registry, world::Entity root) -> std::vector<world::Entity>
{
    auto poses = registry.subtree(root);
    std::erase_if(poses, [&](world::Entity entity) { return !registry.has<Pose>(entity) || !registry.get<Pose>(entity).builtFor; });
    return poses;
}

auto bindJoints(const world::Registry& registry, std::span<const world::Entity> poses, Binding& binding, std::uint32_t index) -> bool
{
    bool found = false;
    for (std::uint32_t pose = 0; pose < poses.size(); ++pose)
    {
        const auto& joints = registry.get<Pose>(poses[pose]).builtFor->joints;
        const auto joint = std::ranges::find(joints, binding.clip->channels[index].target, &assets::Joint::name);
        if (joint == joints.end())
            continue;
        binding.joints.push_back(JointTarget{ .channel = index, .pose = pose, .joint = static_cast<std::uint32_t>(joint - joints.begin()) });
        found = true;
    }
    return found;
}

auto startTime(float time, float speed, float duration) -> float
{
    if (speed >= 0.0f)
        return time >= duration ? 0.0f : time;
    return time <= 0.0f ? duration : time;
}

auto clipComesOrWarn(Entity entity, std::string_view call, std::string_view played, const assets::AssetRef<AnimationClip>& clip) -> bool
{
    const auto failure = assets::loadFailure(clip);
    if (failure)
        entity.warnOnce(std::format("Cannot {} the {}: the clip {} is not loaded: {}", call, played, clip.id(), *failure));
    return !failure;
}

void sortParentsFirst(const world::Registry& registry, std::vector<world::Entity>& entities)
{
    std::vector<std::pair<std::size_t, world::Entity>> byDepth;
    byDepth.reserve(entities.size());
    for (const auto entity : entities)
    {
        std::size_t depth = 0;
        for (auto above = registry.parent(entity); above; above = registry.parent(above))
            ++depth;
        byDepth.emplace_back(depth, entity);
    }
    std::ranges::sort(byDepth, {}, [](const auto& entry) { return entry.first; });
    std::ranges::transform(byDepth, entities.begin(), [](const auto& entry) { return entry.second; });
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
            m_joints.push_back(DrivenTransform{ .transform = joint, .driven = {} });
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
            m_joints.push_back(DrivenTransform{ .transform = bindTransform(joint), .driven = {} });
    }
}

void ScratchPose::sample(const Binding& binding, float seconds)
{
    for (const auto& target : binding.joints)
    {
        const auto& pose = m_poses[target.pose];
        if (target.joint >= pose.count)
            continue;
        sampleInto(m_joints[pose.first + target.joint], binding.clip->channels[target.channel], seconds);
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

void ScratchNodes::start(std::size_t count)
{
    m_nodes.assign(count, DrivenTransform{});
}

void ScratchNodes::sample(const Binding& binding, float seconds)
{
    for (const auto& [channel, node] : binding.nodes)
        sampleInto(m_nodes[node], binding.clip->channels[channel], seconds);
}

void ScratchNodes::blend(const ScratchNodes& other, float weight)
{
    for (auto&& [node, to] : std::views::zip(m_nodes, other.m_nodes))
    {
        blendDriven(node.transform, to.transform, node.driven & to.driven, weight);
        blendDriven(node.transform, to.transform, to.driven & ~node.driven, 1.0f);
        node.driven |= to.driven;
    }
}

void ScratchNodes::write(world::Registry& registry, std::span<const world::Entity> nodes, float weight, bool edit) const
{
    for (const auto& [entity, node] : std::views::zip(nodes, m_nodes))
    {
        if (node.driven.none() || !registry.valid(entity))
            continue;
        auto& transform = registry.get<Transform>(entity);
        const auto before = transform;
        JointTransform blended{ .location = before.location, .rotation = before.rotation, .scale = before.scale };
        blendDriven(blended, node.transform, node.driven, weight);
        transform.location = blended.location;
        transform.rotation = blended.rotation;
        transform.scale = blended.scale;
        moved(registry, entity, before, edit);
    }
}

auto AnimationSystem::Impl::Bound::binding(const AnimationClip& clip) const -> const Binding&
{
    return *std::ranges::find(bindings, &clip, [](const Binding& binding) { return binding.clip.get(); });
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
        const auto matrix = math::transformMatrix(local.location, local.rotation, local.scale);
        const auto parent = joints[index].parent;
        pose.matrices[index] = parent && *parent < index ? pose.matrices[*parent] * joints[index].parentOffset * matrix : matrix;
    }
}

void AnimationSystem::Impl::bindClips(world::Registry& registry, world::Entity animator, Bound& bound, std::initializer_list<std::shared_ptr<AnimationClip>> clips)
{
    const bool stale = bound.hierarchyVersion != registry.hierarchyVersion() || bound.poseVersion != poseVersion;
    if (stale)
    {
        bound.bindings.clear();
        bound.nodes.clear();
    }
    else
        std::erase_if(bound.bindings, [&](const Binding& binding) { return !std::ranges::contains(clips, binding.clip); });

    const auto isBound = [&](const std::shared_ptr<AnimationClip>& clip) { return !clip || std::ranges::contains(bound.bindings, clip, &Binding::clip); };
    if (stale || !std::ranges::all_of(clips, isBound))
    {
        // While a scene instance or a Pose's skeleton below it loads, it binds the targets that exist without warning
        // about the rest, and binds again next update (the registry's hierarchy version is never 0 once an entity
        // exists), so the instance's targets and the skeleton's joints join once they are there
        const bool waiting = waitsForLoading(registry, animator);
        bound.poses = builtPoses(registry, animator);
        for (const auto& clip : clips)
        {
            if (!isBound(clip))
                bound.bindings.push_back(bind(registry, animator, bound, clip, !waiting));
        }
        bound.hierarchyVersion = waiting ? 0 : registry.hierarchyVersion();
    }
    bound.poseVersion = poseVersion;
}

auto AnimationSystem::Impl::bind(world::Registry& registry, world::Entity animator, Bound& bound, std::shared_ptr<AnimationClip> clip, bool warnMissing) -> Binding
{
    Binding binding{ .clip = std::move(clip), .joints = {}, .nodes = {} };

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
        if (bindJoints(registry, bound.poses, binding, index))
            continue;
        const auto entity = std::ranges::find_if(below, [&](world::Entity candidate) { return registry.get<Name>(candidate).name == channel.target; });
        if (entity == below.end())
        {
            if (warnMissing)
                warnOnce(*binding.clip, channel, "names no joint or entity below its Animator");
            continue;
        }
        // Its JointAttachment rewrites its Transform after sampling, in the same update
        if (registry.has<JointAttachment>(*entity))
        {
            warnOnce(*binding.clip, channel, "drives an entity that follows a joint, which overrides it");
            continue;
        }
        const auto node = std::ranges::find(bound.nodes, *entity);
        binding.nodes.push_back(NodeTarget{ .channel = index, .node = static_cast<std::uint32_t>(node - bound.nodes.begin()) });
        if (node == bound.nodes.end())
            bound.nodes.push_back(*entity);
    }
    return binding;
}

void AnimationSystem::Impl::carryTime(Animator& animator, const PlayedClips& played, Bound& bound)
{
    const bool countsBlendClip = played.countsBlendClip();
    const bool sameBlend = bound.clip == animator.clip && bound.blendClip == animator.blendClip;
    if (sameBlend && bound.countedBlendClip && !countsBlendClip && played.blendClip && played.blendClip->duration > 0.0f)
        animator.time = animator.time / played.blendClip->duration * played.duration(); // In this order the end stays the end
    bound.clip = animator.clip;
    bound.blendClip = animator.blendClip;
    bound.countedBlendClip = bound.countedBlendClip && sameBlend && countsBlendClip;
}

void AnimationSystem::Impl::sample(const Bound& bound, const AnimationClip& clip, float seconds, Scratch& scratch)
{
    const auto& binding = bound.binding(clip);
    scratch.pose.sample(binding, seconds);
    scratch.nodes.start(bound.nodes.size());
    scratch.nodes.sample(binding, seconds);
}

void AnimationSystem::Impl::sample(const world::Registry& registry, const Bound& bound, const PlayedClips& played, float time, bool loop, Scratch& scratch)
{
    const auto sampleClip = [&](const AnimationClip& clip, Scratch& into) { sample(bound, clip, played.secondsInto(clip, time, loop), into); };
    if (played.blend >= 1.0f)
    {
        sampleClip(*played.blendClip, scratch);
        return;
    }
    sampleClip(*played.clip, scratch);
    if (played.blend <= 0.0f)
        return;
    blendedIn.pose.startFromBind(registry, bound.poses);
    sampleClip(*played.blendClip, blendedIn);
    scratch.pose.blend(blendedIn.pose, played.blend);
    scratch.nodes.blend(blendedIn.nodes, played.blend);
}

void AnimationSystem::Impl::show(world::Registry& registry, const Bound& bound, bool edit) const
{
    shown.pose.write(registry);
    shown.nodes.write(registry, bound.nodes, 1.0f, edit);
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
    registry.onConstruct<AnimationLayer>().connect<&AnimationSystem::onLayerAdded>(this);
}

void AnimationSystem::onDetach(world::Registry& registry)
{
    registry.onConstruct<Pose>().disconnect(this);
    registry.onDestroy<Pose>().disconnect(this);
    registry.onConstruct<Animator>().disconnect(this);
    registry.onConstruct<AnimationLayer>().disconnect(this);
    m_impl->bound.clear();
    m_impl->boundLayers.clear();
    m_impl->attachments.clear();
}

void AnimationSystem::onPoseChanged(entt::registry&, entt::entity)
{
    ++m_impl->poseVersion;
}

void AnimationSystem::onAnimatorAdded(entt::registry& registry, entt::entity entity)
{
    if (m_impl->begunInPlay)
        startAnimatorOnBegin(registry.get<Animator>(entity));
}

void AnimationSystem::onLayerAdded(entt::registry& registry, entt::entity entity)
{
    if (m_impl->begunInPlay)
        startLayerOnBegin(registry.get<AnimationLayer>(entity));
}

void AnimationSystem::onBegin(world::Registry& registry)
{
    m_impl->begunInPlay = registry.time().mode == world::UpdateMode::Play;
    if (!m_impl->begunInPlay)
        return;
    for (auto&& [entity, animator] : registry.view<Animator>().each())
        startAnimatorOnBegin(animator);
    for (auto&& [entity, layer] : registry.view<AnimationLayer>().each())
        startLayerOnBegin(layer);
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
        const auto played = PlayedClips::loaded(animator.clip, animator.blendClip, animator.blend);
        auto fadeFrom = PlayedClips::loaded(animator.fadeFrom, animator.fadeFromBlendClip, animator.fadeFromBlend);
        // No clip loaded: its Poses show the bind pose
        if (!played && !fadeFrom)
            continue;

        auto& bound = impl.bound[id];
        impl.bindClips(registry, entity, bound, { played.clip, played.blendClip, fadeFrom.clip, fadeFrom.blendClip });
        impl.shown.pose.startFromPoses(registry, bound.poses);

        if (!played || (fadeFrom && (loading(animator.clip) || loading(animator.blendClip))))
        {
            // A fade to a clip still loading holds what it fades from, where it is; the fade starts once the new clip has
            // loaded, or both clips of a blend have
            impl.sample(registry, bound, fadeFrom, animator.fadeFromTime, animator.loop, impl.shown);
            impl.show(registry, bound, edit);
            continue;
        }

        Impl::carryTime(animator, played, bound);
        const float timeBefore = animator.time;

        // A start waited for the clip's duration (in edit mode too, so a paused play world shows the clip's start)
        if (animator.startPending)
        {
            animator.time = startTime(animator.time, animator.speed, played.duration());
            animator.startPending = false;
        }

        // A time scale of 0 moves and ends nothing
        if (!edit && animator.playing && deltaSeconds > 0.0f)
        {
            auto step = advance(animator, deltaSeconds, played.rate(), played.duration());
            if (step.clip.ended)
            {
                // A fade longer than what was left of the clip ends with it, rather than hold half-way
                animator.playing = false;
                animator.fadeElapsed = animator.fadeDuration;
            }
            if (fadeFrom)
            {
                animator.fadeFromTime = advanceClip(animator.fadeFromTime, deltaSeconds, animator.speed * fadeFrom.rate(), fadeFrom.duration(), animator.loop).time;
                animator.fadeElapsed += deltaSeconds;
            }

            // Of two clips in step only the one with the larger share is heard
            const bool blendClipHeard = played.blend >= 0.5f;
            const auto& heard = blendClipHeard ? animator.blendClip : animator.clip;
            const auto& heardClip = *(blendClipHeard ? played.blendClip : played.clip);
            step.clip.from = played.inStep(heardClip, step.clip.from);
            step.clip.time = played.inStep(heardClip, step.clip.time);
            emitMarkers(registry, entity, heard, step);
            if (step.finished)
                registry.events().emit(ClipFinished{ .entity = entity, .clip = heard });
        }

        // A time that nothing moved yet, such as a save game's, is still in seconds into 'clip'
        if (animator.time != timeBefore)
            bound.countedBlendClip = played.countsBlendClip();

        if (fadeFrom && animator.fadeElapsed >= animator.fadeDuration)
        {
            animator.fadeFrom = {};
            animator.fadeFromBlendClip = {};
            fadeFrom = {};
        }

        if (!fadeFrom)
        {
            impl.sample(registry, bound, played, animator.time, animator.loop, impl.shown);
            impl.show(registry, bound, edit);
            continue;
        }

        // The clip faded from starts at what the Poses hold, the one faded to at the bind pose: so a joint property only
        // the old one drives fades to its bind value, and one only the new one drives fades in from what it held
        const float weight = animator.fadeElapsed / animator.fadeDuration;
        impl.sample(registry, bound, fadeFrom, animator.fadeFromTime, animator.loop, impl.shown);
        impl.fadedTo.pose.startFromBind(registry, bound.poses);
        impl.sample(registry, bound, played, animator.time, animator.loop, impl.fadedTo);
        impl.shown.pose.blend(impl.fadedTo.pose, weight);
        impl.show(registry, bound, edit);
        // A Transform has no bind value, so the new clip's nodes are blended over what the old one wrote
        impl.fadedTo.nodes.write(registry, bound.nodes, weight, edit);
    }

    impl.applyLayers(registry, deltaSeconds, edit);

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
    for (auto&& [entity, layer] : registry.view<AnimationLayer>().each())
        layer.stateSet = true;
}

namespace
{
// The Animator of an entity a script calls 'call' on ("play"), or null after a warning that says why there is none
auto animatorOrWarn(Entity entity, std::string_view call) -> Animator*
{
    auto* animator = entity.tryGet<Animator>();
    if (!animator)
        entity.warnOnce(std::format("Cannot {} the animation: {}", call, entity ? "it has no Animator" : "the entity is null or gone"));
    return animator;
}

// The same for a call with a clip, which must be loaded or loading
auto animatorOrWarn(Entity entity, std::string_view call, const assets::AssetRef<AnimationClip>& clip) -> Animator*
{
    auto* animator = animatorOrWarn(entity, call);
    return animator && clipComesOrWarn(entity, call, "animation", clip) ? animator : nullptr;
}
}

auto play(Entity entity) -> bool
{
    auto* found = animatorOrWarn(entity, "play");
    if (!found)
        return false;
    auto& animator = *found;
    if (!animator.playing && !animator.loop)
    {
        // One that stopped at the end it plays towards starts over; a clip still loading has no duration yet, so the
        // AnimationSystem does that once it has loaded
        if (const auto played = PlayedClips::loaded(animator.clip, animator.blendClip, animator.blend))
            animator.time = startTime(animator.time, animator.speed, played.duration());
        else
            animator.startPending = true;
        animator.startMarkersDue = true;
    }
    animator.playing = true;
    return true;
}

auto stop(Entity entity) -> bool
{
    auto* animator = animatorOrWarn(entity, "stop");
    if (!animator)
        return false;
    animator->playing = false;
    return true;
}

auto play(Entity entity, assets::AssetRef<AnimationClip> clip) -> bool
{
    auto* found = animatorOrWarn(entity, "play", clip);
    if (!found)
        return false;
    auto& animator = *found;
    animator.clip = std::move(clip);
    animator.blendClip = {};
    animator.blend = 0.0f;
    animator.time = 0.0f;
    animator.startPending = true;
    animator.startMarkersDue = true;
    animator.fadeFrom = {};
    animator.fadeFromBlendClip = {};
    animator.fadeFromBlend = 0.0f;
    animator.fadeFromTime = 0.0f;
    animator.fadeElapsed = 0.0f;
    animator.fadeDuration = 0.0f;
    return play(entity);
}

auto crossFade(Entity entity, assets::AssetRef<AnimationClip> clip, float seconds) -> bool
{
    auto* found = animatorOrWarn(entity, "cross-fade", clip);
    if (!found)
        return false;
    auto& animator = *found;
    const auto played = PlayedClips::loaded(animator.clip, animator.blendClip, animator.blend);
    if (!played || !(seconds > 0.0f))
        return play(entity, std::move(clip));
    // The whole blend as it is, or the one of its clips that has loaded and so is what shows
    animator.fadeFrom = played.clip ? animator.clip : animator.blendClip;
    animator.fadeFromBlendClip = played.clip && played.blendClip ? animator.blendClip : assets::AssetRef<AnimationClip>{};
    animator.fadeFromBlend = animator.blend;
    animator.fadeFromTime = animator.time;
    animator.fadeElapsed = 0.0f;
    animator.fadeDuration = seconds;
    animator.clip = std::move(clip);
    animator.blendClip = {};
    animator.blend = 0.0f;
    animator.time = 0.0f;
    animator.startPending = true;
    animator.startMarkersDue = true;
    animator.playing = true;
    return true;
}

auto blendClips(Entity entity, std::span<const ClipPoint> points, float value, float fadeSeconds) -> bool
{
    auto* found = animatorOrWarn(entity, "blend");
    if (!found)
        return false;
    if (points.empty())
    {
        entity.warnOnce("Cannot blend the animation: there are no points to blend between");
        return false;
    }

    // The two points around the value, or the outer one alone
    const auto above = std::ranges::find_if(points, [&](const ClipPoint& point) { return point.at > value; });
    const bool alone = above == points.begin() || above == points.end();
    const auto& lower = above == points.begin() ? points.front() : *std::prev(above);
    const auto clip = lower.clip;
    const auto blendClip = alone ? assets::AssetRef<AnimationClip>{} : above->clip;
    const float blend = alone ? 0.0f : (value - lower.at) / (above->at - lower.at);
    if (!clipComesOrWarn(entity, "blend", "animation", clip) || (!alone && !clipComesOrWarn(entity, "blend", "animation", blendClip)))
        return false;

    auto& animator = *found;
    // How far the value is from the nearest point with a clip the Animator plays; none for a clip of no point
    const auto distanceTo = [&](const assets::AssetRef<AnimationClip>& played) {
        std::optional<float> nearest;
        for (const auto& point : points)
        {
            const float distance = std::abs(point.at - value);
            if ((played.id().valid() || played.slot()) && point.clip == played && (!nearest || distance < *nearest))
                nearest = distance;
        }
        return nearest;
    };
    const auto toClip = distanceTo(animator.clip);
    const auto toBlendClip = distanceTo(animator.blendClip);

    if (!toClip && !toBlendClip)
    {
        crossFade(entity, clip, fadeSeconds);
        animator.blendClip = blendClip;
        animator.blend = blend;
    }
    else if (animator.clip == clip && animator.blendClip == blendClip)
        animator.blend = blend;
    else if (clip && (alone || blendClip))
    {
        const auto before = PlayedClips::loaded(animator.clip, animator.blendClip, animator.blend);
        const auto after = PlayedClips::loaded(clip, blendClip, blend);
        if (before.duration() > 0.0f)
            animator.time = animator.time / before.duration() * after.duration(); // In this order the end stays the end
        else
        {
            // No cycle to go on with: the new one starts
            animator.time = 0.0f;
            animator.startPending = true;
            animator.startMarkersDue = true;
        }
        animator.clip = clip;
        animator.blendClip = blendClip;
        animator.blend = blend;
    }
    else
        animator.blend = toBlendClip && (!toClip || *toBlendClip < *toClip) ? 1.0f : 0.0f;
    animator.playing = true;
    return true;
}

auto jointMatrix(Entity entity, std::string_view joint) -> std::optional<math::Float4x4>
{
    if (!entity.has<Pose>())
        return std::nullopt;
    const auto& pose = entity.get<Pose>();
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
