// aegis.animation:animation_system_impl: an AnimationSystem's state and how it binds and samples its world's Animators and
// moves its attached entities.
// An implementation partition: aegis.animation's own, kept out of what games and the engine import, so a change to it
// rebuilds only aegis.animation. animation_system.cpp and joint_attachments.cpp import it.
module aegis.animation:animation_system_impl;

import std;
import aegis.assets.data;
import aegis.math;
import aegis.world;
import :animation_system;
import :components;

namespace aegis::animation
{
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
    std::shared_ptr<assets::AnimationClip> clip;
    std::vector<Target> targets;
};

// After the animation changed an entity's Transform from 'before': a playing world tags it and everything below it
// dynamic (checked each time, so one changed in edit mode, a paused play world's, is tagged once it plays); edit mode
// instead marks a static entity dirty when its Transform changed (a scene file would save the tag).
void moved(world::Registry& registry, world::Entity entity, const Transform& before, bool edit);

// Whether the entity or one below it holds a scene instance still loading (PendingInstance), whose entities an
// Animator's channels or a JointAttachment may name, or a Pose whose skeleton still loads, whose joints they may name
auto waitsForLoading(const world::Registry& registry, world::Entity root) -> bool;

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
    std::set<std::pair<const assets::AnimationClip*, std::string>> warned;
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

    void warnOnce(const assets::AnimationClip& clip, const assets::AnimationChannel& channel, std::string_view why);

    // Sets the Pose's members to its skeleton's bind pose when they were built for another skeleton (or none)
    void ensureBuilt(Pose& pose);

    // Composes each joint's matrix down the hierarchy, through each joint's parent offset; a parent's index is always
    // lower than its child's
    static void computeMatrices(Pose& pose);

    // Binds the clip's channels below the Animator's entity: to the joints of that name in its Poses, else to the first
    // entity below it of that name. Without 'warnMissing' a channel that names neither is left out without a warning
    // (its entity may arrive with a scene instance still loading).
    auto bind(world::Registry& registry, world::Entity animator, std::shared_ptr<assets::AnimationClip> clip, bool warnMissing) -> Binding;

    // Blends the bound clip at 'seconds' into its targets by 'weight', tagging or marking the node targets it moved
    static void sample(world::Registry& registry, const Binding& binding, float seconds, float weight, bool edit);

    // Blends each joint property that 'from' drives and 'to' doesn't towards its bind value by 'weight': during a
    // cross-fade, a joint that only the clip faded from drives fades to the bind pose. Node targets have no bind value.
    static void fadeToBind(world::Registry& registry, const Binding& from, const Binding& to, float weight);

    // What the attachment follows, for a warning: its socket when it names one, else its joint
    static auto followed(const JointAttachment& attachment) -> std::string;

    void warnOnce(const world::Registry& registry, world::Entity entity, const JointAttachment& attachment, std::string_view why);

    // The attachment's Pose entity by attachedPose's rule, searched again only once the hierarchy, the Poses or its joint
    // or socket changed. Without one it warns once, unless a scene instance or a Pose's skeleton below its parent still
    // loads, and it searches again next update while that loads or while its socket is in no Pose below its parent.
    auto resolve(const world::Registry& registry, world::Entity entity, const JointAttachment& attachment) -> Attached;

    // The matrix of the joint 'attachment' follows in 'pose' times the socket's offset (identity without a socket),
    // or none with a warning when the Pose's skeleton lacks the socket or the joint. A socket is looked up on every
    // update, not cached: a skeleton has a handful, and an edit of a loaded skeleton's sockets shows on the next one.
    auto followedMatrix(const world::Registry& registry, world::Entity entity, const JointAttachment& attachment, world::Entity poseEntity)
        -> std::optional<math::Float4x4>;

    // Writes each JointAttachment's Transform: its joint's matrix times its socket's offset times its own, in its
    // parent's space. Parents go before their children, so an attachment below another composes with the other's new
    // Transform.
    void attach(world::Registry& registry, bool edit);
};
}
