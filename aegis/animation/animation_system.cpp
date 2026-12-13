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

// The entity's parent, or a null Entity for a root
auto parentOf(const world::Registry& registry, world::Entity entity) -> world::Entity
{
    const auto parent = registry.get<Parent>(entity).entity;
    return registry.valid(parent) ? parent : world::Entity{};
}

// Calls 'visit' for 'root' and every entity below it, depth first, parents before their children
template<typename Visit>
void forEachInSubtree(const world::Registry& registry, world::Entity root, Visit&& visit)
{
    std::vector<world::Entity> stack{ root };
    while (!stack.empty())
    {
        const auto entity = stack.back();
        stack.pop_back();
        visit(entity);
        // Push the children last to first, so the first is visited next
        std::vector<world::Entity> children;
        for (auto child = registry.get<Children>(entity).first; child; child = registry.get<Siblings>(child).next)
            children.push_back(child);
        stack.insert(stack.end(), children.rbegin(), children.rend());
    }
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
            forEachInSubtree(registry, entity, [&](world::Entity below) {
                if (!registry.has<DynamicTag>(below))
                    registry.add<DynamicTag>(below);
            });
        }
        return;
    }
    const auto& transform = registry.get<Transform>(entity);
    const bool changed = before.location != transform.location || before.rotation != transform.rotation || before.scale != transform.scale;
    if (changed && !registry.has<DynamicTag>(entity))
        registry.markStaticDirty(entity);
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
    // The channels warned about, by clip and target, so each warns once
    std::set<std::pair<const AnimationClip*, std::string>> warned;
    // The JointAttachments warned about, by entity and joint, so each warns once
    std::set<std::pair<entt::entity, std::string>> warnedAttachments;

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
        pose.joints.reserve(skeleton->joints.size());
        for (const auto& joint : skeleton->joints)
            pose.joints.push_back(JointTransform{ .translation = joint.translation, .rotation = joint.rotation, .scale = joint.scale });
        computeMatrices(pose);
        pose.previousMatrices = pose.matrices;
    }

    // Composes each joint's matrix down the hierarchy; a parent's index is always lower than its child's
    static void computeMatrices(Pose& pose)
    {
        const auto& joints = pose.builtFor->joints;
        pose.matrices.resize(pose.joints.size(), math::Float4x4::identity());
        for (std::size_t index = 0; index < pose.joints.size(); ++index)
        {
            const auto& local = pose.joints[index];
            const auto matrix = math::transformMatrix(local.translation, local.rotation, local.scale);
            const auto parent = joints[index].parent;
            pose.matrices[index] = parent && *parent < index ? pose.matrices[*parent] * matrix : matrix;
        }
    }

    // Binds the clip's channels below the Animator's entity: to the joints of that name in its Poses, else to the first
    // entity below it of that name
    auto bind(world::Registry& registry, world::Entity animator, std::shared_ptr<AnimationClip> clip) -> Binding
    {
        Binding binding{ .clip = std::move(clip), .targets = {} };
        if (!binding.clip)
            return binding;

        std::vector<world::Entity> poses;
        std::vector<world::Entity> below;
        forEachInSubtree(registry, animator, [&](world::Entity entity) {
            if (registry.has<Pose>(entity) && registry.get<Pose>(entity).builtFor)
                poses.push_back(entity);
            if (entity != animator)
                below.push_back(entity);
        });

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
                warnOnce(*binding.clip, channel, "names no joint or entity below its Animator");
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

    void warnOnce(const world::Registry& registry, world::Entity entity, const JointAttachment& attachment, std::string_view why)
    {
        if (warnedAttachments.emplace(entity.id(), attachment.joint).second)
            log::warn("AnimationSystem: the JointAttachment of '{}' to the joint '{}' {}; it stays where its Transform puts it", registry.get<Name>(entity).name, attachment.joint, why);
    }

    // Writes each JointAttachment's Transform: its joint's matrix times its offset, in its parent's space. Parents go
    // before their children, so an attachment below another composes with the other's new Transform.
    void attach(world::Registry& registry, bool edit)
    {
        std::vector<std::pair<std::size_t, world::Entity>> attached;
        for (auto&& [id, attachment] : registry.view<JointAttachment>().each())
        {
            const world::Entity entity{ id };
            std::size_t depth = 0;
            for (auto above = parentOf(registry, entity); above; above = parentOf(registry, above))
                ++depth;
            attached.emplace_back(depth, entity);
        }
        std::ranges::sort(attached, {}, [](const auto& entry) { return entry.first; });

        for (const auto& [depth, entity] : attached)
        {
            const auto& attachment = registry.get<JointAttachment>(entity);
            // The nearest Pose at or above the parent, and the parent's matrix in that Pose entity's space
            world::Entity poseEntity;
            auto parentInPose = math::Float4x4::identity();
            for (auto above = parentOf(registry, entity); above; above = parentOf(registry, above))
            {
                if (registry.has<Pose>(above))
                {
                    poseEntity = above;
                    break;
                }
                parentInPose = registry.get<Transform>(above).matrix() * parentInPose;
            }
            if (!poseEntity)
            {
                warnOnce(registry, entity, attachment, "has no Pose at or above its parent");
                continue;
            }
            const auto& pose = registry.get<Pose>(poseEntity);
            // A skeleton still loading has no joints yet
            if (!pose.builtFor)
                continue;
            const auto& joints = pose.builtFor->joints;
            const auto found = std::ranges::find(joints, attachment.joint, &assets::Joint::name);
            const auto index = static_cast<std::size_t>(found - joints.begin());
            if (found == joints.end() || index >= pose.matrices.size())
            {
                warnOnce(registry, entity, attachment, std::format("names no joint of the Pose on '{}'", registry.get<Name>(poseEntity).name));
                continue;
            }

            const auto offset = math::transformMatrix(attachment.translation, attachment.rotation, attachment.scale);
            auto& transform = registry.get<Transform>(entity);
            const auto before = transform;
            transform = world::detail::toLocal(GlobalTransform{ .matrix = parentInPose }, pose.matrices[index] * offset);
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
    registry.setContext<AnimationSystem>(*this);
    m_registry = &registry;
    registry.onConstruct<Pose>().connect<&AnimationSystem::onPoseChanged>(this);
    registry.onDestroy<Pose>().connect<&AnimationSystem::onPoseChanged>(this);
}

void AnimationSystem::onDetach(world::Registry& registry)
{
    registry.onConstruct<Pose>().disconnect(this);
    registry.onDestroy<Pose>().disconnect(this);
    m_impl->bound.clear();
    m_registry = nullptr;
    if (registry.context<AnimationSystem>() == this)
        registry.eraseContext<AnimationSystem>();
}

void AnimationSystem::onPoseChanged(entt::registry&, entt::entity)
{
    ++m_impl->poseVersion;
}

void AnimationSystem::onBegin(world::Registry& registry)
{
    if (registry.time().mode != world::UpdateMode::Play)
        return;
    for (auto&& [entity, animator] : registry.view<Animator>().each())
    {
        if (animator.stateSet)
            animator.stateSet = false;
        else
            animator.playing = animator.playOnBegin;
    }
}

void AnimationSystem::onUpdate(world::Registry& registry, float deltaSeconds)
{
    auto& impl = *m_impl;
    const bool edit = registry.time().mode == world::UpdateMode::Edit;

    for (auto&& [entity, pose] : registry.view<Pose>().each())
        impl.ensureBuilt(pose);

    // Bindings of Animators that are gone
    std::erase_if(impl.bound, [&](const auto& entry) {
        const world::Entity entity{ entry.first };
        return !registry.valid(entity) || !registry.has<Animator>(entity);
    });

    for (auto&& [id, animator] : registry.view<Animator>().each())
    {
        const world::Entity entity{ id };
        auto clip = animator.clip.shared();
        if (!clip)
            continue;
        auto fadeFrom = animator.fadeFrom.shared();

        auto& bound = impl.bound[id];
        const bool stale = bound.hierarchyVersion != registry.hierarchyVersion() || bound.poseVersion != impl.poseVersion;
        if (stale || bound.current.clip != clip)
            bound.current = impl.bind(registry, entity, clip);
        if (stale || bound.fadeFrom.clip != fadeFrom)
            bound.fadeFrom = impl.bind(registry, entity, fadeFrom);
        bound.hierarchyVersion = registry.hierarchyVersion();
        bound.poseVersion = impl.poseVersion;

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
            Impl::sample(registry, bound.fadeFrom, clipTime(animator.fadeFromTime, fadeFrom->duration, animator.loop), 1.0f, edit);
            Impl::sample(registry, bound.current, clipTime(animator.time, clip->duration, animator.loop), animator.fadeElapsed / animator.fadeDuration, edit);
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

auto AnimationSystem::play(world::Entity entity) -> bool
{
    if (!m_registry || !m_registry->valid(entity) || !m_registry->has<Animator>(entity))
        return false;
    auto& animator = m_registry->get<Animator>(entity);
    if (!animator.playing && !animator.loop)
    {
        // One that stopped at the end it plays towards starts over
        const float duration = animator.clip ? animator.clip->duration : 0.0f;
        if (animator.speed >= 0.0f && animator.time >= duration)
            animator.time = 0.0f;
        else if (animator.speed < 0.0f && animator.time <= 0.0f)
            animator.time = duration;
    }
    animator.playing = true;
    return true;
}

auto AnimationSystem::stop(world::Entity entity) -> bool
{
    if (!m_registry || !m_registry->valid(entity) || !m_registry->has<Animator>(entity))
        return false;
    m_registry->get<Animator>(entity).playing = false;
    return true;
}

auto AnimationSystem::setClip(world::Entity entity, assets::AssetRef<AnimationClip> clip) -> bool
{
    if (!m_registry || !m_registry->valid(entity) || !m_registry->has<Animator>(entity))
        return false;
    auto& animator = m_registry->get<Animator>(entity);
    animator.clip = std::move(clip);
    animator.time = 0.0f;
    animator.fadeFrom = {};
    animator.fadeFromTime = 0.0f;
    animator.fadeElapsed = 0.0f;
    animator.fadeDuration = 0.0f;
    return true;
}

auto AnimationSystem::crossFade(world::Entity entity, assets::AssetRef<AnimationClip> clip, float seconds) -> bool
{
    if (!m_registry || !m_registry->valid(entity) || !m_registry->has<Animator>(entity))
        return false;
    auto& animator = m_registry->get<Animator>(entity);
    if (!animator.clip || !(seconds > 0.0f))
    {
        setClip(entity, std::move(clip));
        return play(entity);
    }
    animator.fadeFrom = std::move(animator.clip);
    animator.fadeFromTime = animator.time;
    animator.fadeElapsed = 0.0f;
    animator.fadeDuration = seconds;
    animator.clip = std::move(clip);
    animator.time = 0.0f;
    animator.playing = true;
    return true;
}

auto AnimationSystem::jointMatrix(world::Entity entity, std::string_view joint) const -> std::optional<math::Float4x4>
{
    if (!m_registry || !m_registry->valid(entity) || !m_registry->has<Pose>(entity))
        return std::nullopt;
    const auto& pose = m_registry->get<Pose>(entity);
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
