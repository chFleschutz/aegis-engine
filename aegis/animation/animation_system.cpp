module aegis.animation;

import std;
import aegis.assets.data;
import aegis.core;
import aegis.math;
import aegis.world;

namespace aegis::animation
{
namespace
{
using assets::AnimationChannel;
using assets::AnimationClip;
using assets::AnimationProperty;

// The joint index of a target that is an entity's Transform (node animation)
constexpr std::uint32_t NODE{ std::numeric_limits<std::uint32_t>::max() };

// What one channel of a clip drives: a joint of an entity's Pose, or the entity's Transform
struct Target
{
    std::uint32_t channel;
    entt::entity entity;
    std::uint32_t joint;
};

// A clip's channels bound to the Poses and entities of one Animator
struct Binding
{
    std::shared_ptr<AnimationClip> clip;
    std::vector<Target> targets;
};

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

// After the animation changed an entity's Transform from 'before': a playing world tags it and everything below it
// dynamic (checked each time, so one changed in edit mode, a paused play world's, is tagged once it plays); edit mode
// instead marks a static entity dirty when its Transform changed (a scene file would save the tag).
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

// Whether the Pose names a skeleton still loading
auto loading(const Pose& pose) -> bool
{
    return pose.skeleton.id().valid() && pose.skeleton.state() == assets::AssetState::Pending;
}

// Whether the entity or one below it holds a scene instance still loading (PendingInstance), whose entities an
// Animator's channels or a JointAttachment may name, or a Pose whose skeleton still loads, whose joints they may name
auto waitsForLoading(const world::Registry& registry, world::Entity root) -> bool
{
    return std::ranges::any_of(registry.subtree(root), [&](world::Entity entity) {
        return registry.has<PendingInstance>(entity) || (registry.has<Pose>(entity) && loading(registry.get<Pose>(entity)));
    });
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

// Where an attachment's Pose was found (attachedPose's rule)
struct AttachedPose
{
    // The Pose entity it follows; null for none
    world::Entity pose;
    // Found below its parent rather than at or above it
    bool below{ false };
    // The other Poses below its parent whose skeleton names the joint (or socket), after 'pose' in subtree order
    std::vector<world::Entity> others;
    // Whether its parent's subtree holds a Pose at all
    bool posesBelow{ false };
};

// Whether 'skeleton' has what 'attachment' follows: the socket when it names one, else the joint
auto follows(const assets::Skeleton& skeleton, const JointAttachment& attachment) -> bool
{
    if (!attachment.socket.empty())
        return std::ranges::contains(skeleton.sockets, attachment.socket, &assets::Socket::name);
    return std::ranges::contains(skeleton.joints, attachment.joint, &assets::Joint::name);
}

// The nearest Pose at or above the attachment's parent; failing that, the first in its parent's subtree, the
// attachment's own subtree left out, whose built skeleton has the joint or socket that 'target' follows
auto findAttachedPose(const world::Registry& registry, world::Entity attachment, const JointAttachment& target) -> AttachedPose
{
    AttachedPose found;
    const auto parent = registry.parent(attachment);
    for (auto above = parent; above; above = registry.parent(above))
    {
        if (registry.has<Pose>(above))
        {
            found.pose = above;
            return found;
        }
    }
    if (!parent)
        return found;

    const auto own = registry.subtree(attachment);
    for (const auto entity : registry.subtree(parent))
    {
        if (!registry.has<Pose>(entity) || std::ranges::contains(own, entity))
            continue;
        found.posesBelow = true;
        const auto& skeleton = registry.get<Pose>(entity).builtFor;
        if (!skeleton || !follows(*skeleton, target))
            continue;
        if (found.pose)
            found.others.push_back(entity);
        else
        {
            found.pose = entity;
            found.below = true;
        }
    }
    return found;
}
}

auto attachedPose(Entity attachment) -> world::Entity
{
    if (!attachment.has<JointAttachment>())
        return {};
    return findAttachedPose(attachment.registry(), attachment, attachment.get<JointAttachment>()).pose;
}

struct AnimationSystem::Impl
{
    struct Bound
    {
        Binding current;
        Binding fadeFrom;
        std::uint64_t hierarchyVersion{ 0 };
        std::uint64_t poseVersion{ 0 };
    };

    std::unordered_map<entt::entity, Bound> bound;
    // Counts the changes of the Poses' joints (a Pose added or removed, a skeleton rebuilt), which rebind the clips
    std::uint64_t poseVersion{ 0 };
    // Whether the last begin was a playing world's: an Animator added after it starts by its playOnBegin
    bool begunInPlay{ false };
    // The channels warned about, by clip and target, so each warns once
    std::set<std::pair<const AnimationClip*, std::string>> warned;
    // The JointAttachments warned about, by entity, joint and socket, so each warns once
    std::set<std::tuple<entt::entity, std::string, std::string>> warnedAttachments;
    // The JointAttachments warned about for more than one Pose below their parent naming their joint or socket, likewise
    std::set<std::tuple<entt::entity, std::string, std::string>> warnedAmbiguous;

    // A JointAttachment's Pose entity (attachedPose's rule), kept until the hierarchy, the Poses or its joint or socket
    // change
    struct Attached
    {
        std::string joint;
        std::string socket;
        std::uint64_t hierarchyVersion{ 0 };
        std::uint64_t poseVersion{ 0 };
        world::Entity pose;
        bool below{ false };
    };

    std::unordered_map<entt::entity, Attached> attachments;

    void warnOnce(const AnimationClip& clip, const AnimationChannel& channel, std::string_view why)
    {
        if (warned.emplace(&clip, channel.target).second)
            log::warn("AnimationSystem: the channel of '{}' in the clip '{}' {}; it is left out", channel.target, clip.name, why);
    }

    // Sets the Pose's members to its skeleton's bind pose when they were built for another skeleton (or none)
    void ensureBuilt(Pose& pose)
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

    // Composes each joint's matrix down the hierarchy, through each joint's parent offset; a parent's index is always
    // lower than its child's
    static void computeMatrices(Pose& pose)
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

    // Binds the clip's channels below the Animator's entity: to the joints of that name in its Poses, else to the first
    // entity below it of that name. Without 'warnMissing' a channel that names neither is left out without a warning
    // (its entity may arrive with a scene instance still loading).
    auto bind(world::Registry& registry, world::Entity animator, std::shared_ptr<AnimationClip> clip, bool warnMissing) -> Binding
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

    // Blends the bound clip at 'seconds' into its targets by 'weight', tagging or marking the node targets it moved
    static void sample(world::Registry& registry, const Binding& binding, float seconds, float weight, bool edit)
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

    // Blends each joint property that 'from' drives and 'to' doesn't towards its bind value by 'weight': during a
    // cross-fade, a joint that only the clip faded from drives fades to the bind pose. Node targets have no bind value.
    static void fadeToBind(world::Registry& registry, const Binding& from, const Binding& to, float weight)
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

    // What the attachment follows, for a warning: its socket when it names one, else its joint
    static auto followed(const JointAttachment& attachment) -> std::string
    {
        return attachment.socket.empty() ? std::format("the joint '{}'", attachment.joint) : std::format("the socket '{}'", attachment.socket);
    }

    void warnOnce(const world::Registry& registry, world::Entity entity, const JointAttachment& attachment, std::string_view why)
    {
        if (warnedAttachments.emplace(entity.id(), attachment.joint, attachment.socket).second)
            log::warn("AnimationSystem: the JointAttachment of '{}' to {} {}; it stays where its Transform puts it", registry.get<Name>(entity).name, followed(attachment), why);
    }

    // The attachment's Pose entity by attachedPose's rule, searched again only once the hierarchy, the Poses or its joint
    // or socket changed. Without one it warns once, unless a scene instance or a Pose's skeleton below its parent still
    // loads, and it searches again next update while that loads or while its socket is in no Pose below its parent.
    auto resolve(const world::Registry& registry, world::Entity entity, const JointAttachment& attachment) -> Attached
    {
        auto& cached = attachments[entity.id()];
        if (cached.hierarchyVersion == registry.hierarchyVersion() && cached.poseVersion == poseVersion && cached.joint == attachment.joint && cached.socket == attachment.socket)
            return cached;

        const auto found = findAttachedPose(registry, entity, attachment);
        const auto parent = registry.parent(entity);
        const bool waiting = !found.pose && parent && waitsForLoading(registry, parent);
        // A socket no Pose below has may be added to a loaded skeleton in place (the editor's skeleton editor), which
        // changes no version: search again next update
        const bool retry = waiting || (!found.pose && found.posesBelow && !attachment.socket.empty());
        // The registry's hierarchy version is never 0 once an entity exists
        cached = Attached{ .joint = attachment.joint,
            .socket = attachment.socket,
            .hierarchyVersion = retry ? 0 : registry.hierarchyVersion(),
            .poseVersion = poseVersion,
            .pose = found.pose,
            .below = found.below };
        if (!found.pose && !waiting)
            warnOnce(registry, entity, attachment, found.posesBelow ? "is in no Pose below its parent" : "has no Pose at or above its parent, or below it");
        if (!found.others.empty() && warnedAmbiguous.emplace(entity.id(), attachment.joint, attachment.socket).second)
        {
            std::string others;
            for (const auto other : found.others)
                others += std::format(", '{}'", registry.get<Name>(other).name);
            log::warn("AnimationSystem: the JointAttachment of '{}' to {} finds it in more than one Pose below its parent: on '{}'{}; it follows the first",
                registry.get<Name>(entity).name, followed(attachment), registry.get<Name>(found.pose).name, others);
        }
        return cached;
    }

    // The matrix of the joint 'attachment' follows in 'pose' times the socket's offset (identity without a socket),
    // or none with a warning when the Pose's skeleton lacks the socket or the joint. A socket is looked up on every
    // update, not cached: a skeleton has a handful, and an edit of a loaded skeleton's sockets shows on the next one.
    auto followedMatrix(const world::Registry& registry, world::Entity entity, const JointAttachment& attachment, world::Entity poseEntity)
        -> std::optional<math::Float4x4>
    {
        const auto& pose = registry.get<Pose>(poseEntity);
        const auto& skeleton = *pose.builtFor;
        std::string_view joint = attachment.joint;
        auto socketOffset = math::Float4x4::identity();
        if (!attachment.socket.empty())
        {
            const auto socket = std::ranges::find(skeleton.sockets, attachment.socket, &assets::Socket::name);
            if (socket == skeleton.sockets.end())
            {
                warnOnce(registry, entity, attachment, std::format("is no socket of the Pose on '{}'", registry.get<Name>(poseEntity).name));
                return std::nullopt;
            }
            joint = socket->joint;
            socketOffset = math::transformMatrix(socket->translation, socket->rotation, socket->scale);
        }
        const auto found = std::ranges::find(skeleton.joints, joint, &assets::Joint::name);
        const auto index = static_cast<std::size_t>(found - skeleton.joints.begin());
        if (found == skeleton.joints.end() || index >= pose.matrices.size())
        {
            const auto& poseName = registry.get<Name>(poseEntity).name;
            warnOnce(registry, entity, attachment,
                attachment.socket.empty() ? std::format("names no joint of the Pose on '{}'", poseName)
                                          : std::format("sits on the joint '{}', which the Pose on '{}' has not", joint, poseName));
            return std::nullopt;
        }
        return pose.matrices[index] * socketOffset;
    }

    // Writes each JointAttachment's Transform: its joint's matrix times its socket's offset times its own, in its
    // parent's space. Parents go before their children, so an attachment below another composes with the other's new
    // Transform.
    void attach(world::Registry& registry, bool edit)
    {
        // Attachments that are gone
        std::erase_if(attachments, [&](const auto& entry) {
            const world::Entity entity{ entry.first };
            return !registry.valid(entity) || !registry.has<JointAttachment>(entity);
        });

        std::vector<std::pair<std::size_t, world::Entity>> attached;
        for (auto&& [id, attachment] : registry.view<JointAttachment>().each())
        {
            const world::Entity entity{ id };
            std::size_t depth = 0;
            for (auto above = registry.parent(entity); above; above = registry.parent(above))
                ++depth;
            attached.emplace_back(depth, entity);
        }
        std::ranges::sort(attached, {}, [](const auto& entry) { return entry.first; });

        for (const auto& [depth, entity] : attached)
        {
            const auto& attachment = registry.get<JointAttachment>(entity);
            const auto resolved = resolve(registry, entity, attachment);
            const auto poseEntity = resolved.pose;
            const bool below = resolved.below;
            if (!poseEntity || !registry.valid(poseEntity) || !registry.has<Pose>(poseEntity))
                continue;
            // A skeleton still loading has no joints yet
            if (!registry.get<Pose>(poseEntity).builtFor)
                continue;
            const auto followed = followedMatrix(registry, entity, attachment, poseEntity);
            if (!followed)
                continue;

            const auto offset = math::transformMatrix(attachment.translation, attachment.rotation, attachment.scale);
            const auto inPose = *followed * offset;
            const auto parent = registry.parent(entity);
            auto& transform = registry.get<Transform>(entity);
            const auto before = transform;
            if (below)
            {
                // The parent's matrix in the Pose entity's space is the inverse of the Transforms below the parent down
                // to the Pose entity's, composed: those Transforms, composed, take the joint into the parent's space
                auto poseInParent = registry.get<Transform>(poseEntity).matrix();
                for (auto above = registry.parent(poseEntity); above && above != parent; above = registry.parent(above))
                    poseInParent = registry.get<Transform>(above).matrix() * poseInParent;
                const auto [location, rotation, scale] = math::decomposeTRS(poseInParent * inPose);
                transform = Transform{ .location = location, .rotation = rotation, .scale = scale };
            }
            else
            {
                // The parent's matrix in the Pose entity's space: the Transforms from the parent up to the Pose entity's,
                // that one left out, composed
                auto parentInPose = math::Float4x4::identity();
                for (auto above = parent; above && above != poseEntity; above = registry.parent(above))
                    parentInPose = registry.get<Transform>(above).matrix() * parentInPose;
                transform = world::toLocal(GlobalTransform{ .matrix = parentInPose }, inPose);
            }
            moved(registry, entity, before, edit);
        }
    }
};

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
    const auto failure = assets::loadFailure(clip);
    if (!animator || !failure)
        return animator;
    entity.warnOnce(std::format("Cannot {} the animation: the clip {} is not loaded: {}", call, clip.id(), *failure));
    return nullptr;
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
        if (animator.clip)
            restart(animator, animator.clip->duration);
        else
            animator.startPending = true;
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
    animator.time = 0.0f;
    animator.startPending = true;
    animator.fadeFrom = {};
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
    if (!animator.clip || !(seconds > 0.0f))
        return play(entity, std::move(clip));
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
