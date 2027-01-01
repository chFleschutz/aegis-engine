// aegis.animation:animation_system_impl: an AnimationSystem's state and how it binds and samples its world's Animators and
// AnimationLayers and moves its attached entities.
// An implementation partition: aegis.animation's own, kept out of what games and the engine import, so a change to it
// rebuilds only aegis.animation. animation_system.cpp, animation_layers.cpp, clip_events.cpp and joint_attachments.cpp
// import it.
module aegis.animation:animation_system_impl;

import std;
import aegis.assets.data;
import aegis.math;
import aegis.world;
import :animation_system;
import :components;
import :sampling;

namespace aegis::animation
{
// A joint that one channel of a clip drives, in one of the Poses at or below an Animator (Bound::poses)
struct JointTarget
{
    std::uint32_t channel;
    std::uint32_t pose;
    std::uint32_t joint;
};

// An entity whose Transform one channel of a clip drives (node animation), one of Bound::nodes
struct NodeTarget
{
    std::uint32_t channel;
    std::uint32_t node;
};

// The loaded clips an Animator plays or fades from: one alone, or two in step, each at the same share of its length. Their
// time is in seconds into one of them, the counted clip: 'clip', or 'blendClip' while 'clip' isn't loaded or has no length.
struct PlayedClips
{
    std::shared_ptr<assets::AnimationClip> clip;
    std::shared_ptr<assets::AnimationClip> blendClip;
    float blend{ 0.0f }; // blendClip's share: 0 to 1, the end of the one clip there is

    // The clips of two references that are loaded, and 'blend' clamped
    static auto loaded(const assets::AssetRef<assets::AnimationClip>& clip, const assets::AssetRef<assets::AnimationClip>& blendClip, float blend) -> PlayedClips;

    explicit operator bool() const { return clip || blendClip; }

    auto countsBlendClip() const -> bool;
    // The length of the counted clip
    auto duration() const -> float;
    // The seconds of the counted clip that one second of the cycle plays, at speed 1
    auto rate() const -> float;
    // The time in one of the two at the same share of its length as 'seconds' into the counted clip: both ends exactly
    auto inStep(const assets::AnimationClip& either, float seconds) const -> float;
    // The time in one of the two at 'time', as clipTime gives it
    auto secondsInto(const assets::AnimationClip& either, float time, bool loop) const -> float;
};

// A clip's channels bound to the Poses and entities of one Animator
struct Binding
{
    std::shared_ptr<assets::AnimationClip> clip;
    std::vector<JointTarget> joints;
    std::vector<NodeTarget> nodes;
};

// A joint's or node's transform while clips are sampled and blended, with which of its properties those clips drive
struct DrivenTransform
{
    JointTransform transform;
    std::bitset<3> driven; // By AnimationProperty
};

// The joints of one Animator's or AnimationLayer's Poses while its clips are sampled and blended, with which of their
// properties those clips drive. Only the driven ones are written to the Poses, so Animators and layers above the same Pose
// each leave the rest as the one before wrote it. Kept and started over for each of them, so it allocates nothing once it has grown.
class ScratchPose
{
public:
    // Starts over, driving nothing, at the values the Poses hold, which a property fades in from or is left at
    void startFromPoses(const world::Registry& registry, std::span<const world::Entity> poses);
    // Starts over, driving nothing, at the Poses' bind poses, which a property fades out to
    void startFromBind(const world::Registry& registry, std::span<const world::Entity> poses);

    // Sets the joints the clip drives to its values at 'seconds'; the binding's Poses are those it started with
    void sample(const Binding& binding, float seconds);
    // Blends the properties that one of the two drives towards the other's by 'weight', and then drives them all. Both
    // started with the same Poses.
    void blend(const ScratchPose& other, float weight);
    // Writes the driven properties to the Poses
    void write(world::Registry& registry) const;

private:
    // A Pose's joints in m_joints
    struct Range
    {
        world::Entity pose;
        std::size_t first;
        std::size_t count;
    };

    std::vector<Range> m_poses;
    std::vector<DrivenTransform> m_joints;
};

// The entities one Animator's clips drive (Bound::nodes) while a clip is sampled. A Transform has no bind value, so an
// entity no clip drives has no value here and is not written. Kept and started over as a ScratchPose is.
class ScratchNodes
{
public:
    // Starts over with that many nodes, driving none
    void start(std::size_t count);
    // Sets the nodes the clip drives to its values at 'seconds'
    void sample(const Binding& binding, float seconds);
    // Blends the nodes that both drive towards the other's by 'weight', and takes the value of those only the other drives
    void blend(const ScratchNodes& other, float weight);
    // Blends the driven properties into the entities' Transforms by 'weight' (1 replaces them), tagging or marking those
    // it moved (moved)
    void write(world::Registry& registry, std::span<const world::Entity> nodes, float weight, bool edit) const;

private:
    std::vector<DrivenTransform> m_nodes;
};

// After the animation changed an entity's Transform from 'before': a playing world tags it and everything below it
// dynamic (checked each time, so one changed in edit mode, a paused play world's, is tagged once it plays); edit mode
// instead marks a static entity dirty when its Transform changed (a scene file would save the tag).
void moved(world::Registry& registry, world::Entity entity, const Transform& before, bool edit);

// Whether the entity or one below it holds a scene instance still loading (PendingInstance), whose entities an
// Animator's channels or a JointAttachment may name, or a Pose whose skeleton still loads, whose joints they may name
auto waitsForLoading(const world::Registry& registry, world::Entity root) -> bool;

// The Poses at or below the entity whose skeleton is built
auto builtPoses(const world::Registry& registry, world::Entity root) -> std::vector<world::Entity>;

// Adds the joint of the name of the clip's channel 'index' in each of the Poses that has one to the binding; false when
// none has
auto bindJoints(const world::Registry& registry, std::span<const world::Entity> poses, Binding& binding, std::uint32_t index) -> bool;

// The time that a clip played at 'speed' starts at: 'time', but at the end it plays towards the other end, so a forwards
// one at or past the clip's duration goes to 0 and a backwards one at or before 0 to the duration
auto startTime(float time, float speed, float duration) -> float;

// One step of the clip that an Animator or an AnimationLayer plays, and what its events need to know of it
struct PlayerStep
{
    ClipStep clip;
    bool forwards{ true };
    // Whether it moved the clip away from its very start: 0, or the end backwards
    bool starts{ false };
    // Whether it brought the clip to its end, rather than found it standing there
    bool finished{ false };
};

// Moves the Animator or AnimationLayer on by 'deltaSeconds' (more than 0) in its clip of 'duration' seconds, of which a
// second at speed 1 plays 'rate'
template<typename T>
auto advance(T& player, float deltaSeconds, float rate, float duration) -> PlayerStep
{
    const float speed = player.speed * rate;
    const bool forwards = speed >= 0.0f;
    const bool starts = speed != 0.0f && player.startMarkersDue && player.time == (forwards ? 0.0f : duration);
    const float before = player.time;
    const auto step = advanceClip(before, deltaSeconds, speed, duration, player.loop);
    player.time = step.time;
    if (speed != 0.0f)
        player.startMarkersDue = false;
    return PlayerStep{ .clip = step, .forwards = forwards, .starts = starts, .finished = step.ended && (starts || before != step.time) };
}

// Emits a ClipMarkerReached for each marker of the loaded clip that the step passed, in the order it passed them; the
// step's times are into this clip
void emitMarkers(world::Registry& registry, world::Entity entity, const assets::AssetRef<assets::AnimationClip>& clip, const PlayerStep& step);

// For the calls scripts make: whether the clip is loaded or loading. False after a warning that the entity can't 'call'
// ("play") the 'played' ("animation") with one that failed to load, was never loaded or is none.
auto clipComesOrWarn(Entity entity, std::string_view call, std::string_view played, const assets::AssetRef<assets::AnimationClip>& clip) -> bool;

// Sorts the entities so that each comes after those above it in the hierarchy
void sortParentsFirst(const world::Registry& registry, std::vector<world::Entity>& entities);

struct AnimationSystem::Impl
{
    struct Bound
    {
        // The Poses at or below the Animator whose skeleton is built; the bindings' joint targets index them
        std::vector<world::Entity> poses;
        // The entities below the Animator that a clip drove since the last rebind; the bindings' node targets index them
        std::vector<world::Entity> nodes;
        // One for each loaded clip the Animator plays or fades from
        std::vector<Binding> bindings;
        // The blend the Animator played in the last update, and whether its time was moved in seconds into blendClip
        assets::AssetRef<assets::AnimationClip> clip;
        assets::AssetRef<assets::AnimationClip> blendClip;
        bool countedBlendClip{ false };
        std::uint64_t hierarchyVersion{ 0 };
        std::uint64_t poseVersion{ 0 };

        // The binding of a clip that bindClips was given
        auto binding(const assets::AnimationClip& clip) const -> const Binding&;
    };

    // An AnimationLayer's clip bound to the joints it plays on
    struct BoundLayer
    {
        // The Poses at or below the layer whose skeleton is built; the binding's joint targets index them
        std::vector<world::Entity> poses;
        Binding binding;
        // The layer's joint when it was bound
        std::string joint;
        std::uint64_t hierarchyVersion{ 0 };
        std::uint64_t poseVersion{ 0 };
    };

    // The joints and nodes that clips are sampled into
    struct Scratch
    {
        ScratchPose pose;
        ScratchNodes nodes;
    };

    std::unordered_map<entt::entity, Bound> bound;
    std::unordered_map<entt::entity, BoundLayer> boundLayers;
    // What the Animator or the layer being updated shows, and the clip a cross-fade or a layer blends in
    Scratch shown;
    Scratch fadedTo;
    // The second clip of a blend
    Scratch blendedIn;
    // Counts the changes of the Poses' joints (a Pose added or removed, a skeleton rebuilt), which rebind the clips
    std::uint64_t poseVersion{ 0 };
    // Whether the last begin was a playing world's: an Animator or a layer added after it starts by its playOnBegin
    bool begunInPlay{ false };
    // The channels warned about, by clip and target, so each warns once
    std::set<std::pair<const assets::AnimationClip*, std::string>> warned;
    // The AnimationLayers warned about, by entity and joint, so each warns once
    std::set<std::pair<entt::entity, std::string>> warnedLayers;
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

    // Keeps a binding of each of the clips the Animator on 'animator' shows (the null ones are left out) and drops the
    // others. A clip keeps its binding until the hierarchy or the Poses change.
    void bindClips(world::Registry& registry, world::Entity animator, Bound& bound, std::initializer_list<std::shared_ptr<assets::AnimationClip>> clips);

    // Binds the clip's channels below the Animator's entity: to the joints of that name in Bound::poses, else to the first
    // entity below it of that name, which joins Bound::nodes. Without 'warnMissing' a channel that names neither is left
    // out without a warning (its entity may arrive with a scene instance still loading).
    auto bind(world::Registry& registry, world::Entity animator, Bound& bound, std::shared_ptr<assets::AnimationClip> clip, bool warnMissing) -> Binding;

    // Keeps the Animator at its share of the cycle when its time counts 'clip' from now on, which has loaded, and counted
    // 'blendClip' until now
    static void carryTime(Animator& animator, const PlayedClips& played, Bound& bound);

    // Samples the bound clip at 'seconds' into the scratch, whose pose has been started
    static void sample(const Bound& bound, const assets::AnimationClip& clip, float seconds, Scratch& scratch);
    // The same for the clips played at 'time', blended. In a blend, a joint property only one of them drives is blended
    // with what the scratch's pose started at, or with its bind value, as in a cross-fade.
    void sample(const world::Registry& registry, const Bound& bound, const PlayedClips& played, float time, bool loop, Scratch& scratch);

    // Shows what was sampled into 'shown' alone
    void show(world::Registry& registry, const Bound& bound, bool edit) const;

    // Advances the AnimationLayers and blends them over what the Animators wrote, parents before their children
    void applyLayers(world::Registry& registry, float deltaSeconds, bool edit);

    // Binds the layer's clip to the joints it plays on again when the clip, its joint, the hierarchy or the Poses changed.
    // While a scene instance or a Pose's skeleton below it loads, it binds the joints that exist without a warning about
    // the rest, and again next update.
    void bindLayer(const world::Registry& registry, world::Entity entity, const AnimationLayer& layer, const std::shared_ptr<assets::AnimationClip>& clip, BoundLayer& bound);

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
