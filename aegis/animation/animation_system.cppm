export module aegis.animation:animation_system;

import std;
import aegis.assets.data;
import aegis.math;
import aegis.world;
import :components;

export namespace aegis::animation
{
/// @brief The clip an Animator or an AnimationLayer plays passed one of its markers (assets::ClipMarker), such as a foot
///        landing: a script plays the footstep. The AnimationSystem emits it (see there for when); like every event it is
///        read in the next update (Script::events).
struct ClipMarkerReached
{
    /// @brief The entity with the Animator or the AnimationLayer
    world::Entity entity;
    assets::AssetRef<assets::AnimationClip> clip;
    /// @brief The marker's name, which several markers of the clip may share
    std::string marker;
};

/// @brief A clip that doesn't loop reached the end it plays towards (its start, backwards) on an Animator or an
///        AnimationLayer. Not sent for a clip that is stopped or replaced before. Emitted and read as ClipMarkerReached,
///        after the markers of the same step.
struct ClipFinished
{
    /// @brief The entity with the Animator or the AnimationLayer
    world::Entity entity;
    assets::AssetRef<assets::AnimationClip> clip;
};

/// @brief Plays each Animator's clip, or its blend of two, on the Poses at or below its entity and on the entities below
///        it that the clips' channels name, in Phase::PreUpdate with the world's scaled delta (a paused world or a time
///        scale of 0 holds).
///
/// - Once per clip (again when the hierarchy or the set of Poses changes) it binds each of the clip's channels: to the
///   joint of the channel's name in every Pose at or below the Animator's entity, else to the first entity below the
///   Animator's entity, depth first, whose Name is the channel's (node animation). A playing world tags that entity and
///   everything below it with DynamicTag. A channel that binds to nothing, or whose keys don't fit it (isValid), is
///   left out, with one warning per clip and channel.
/// - Each update it starts every Pose from its skeleton's bind pose (see Pose). An Animator whose start waits for its
///   clip (Animator::startPending) starts once the clip has loaded: a time at the end it plays towards moves to the
///   other end, so a backwards one-shot plays from the clip's end. It advances a playing Animator's time by
///   the delta times its speed: wrapped when it loops, else stopped at the clip's end (or its start, playing backwards).
///   It samples the clip at that time into the bound joints and the bound entities' Transforms; during a cross-fade it
///   samples the clip it fades from first and blends towards the new one (lerp, slerp for rotations), by the share of
///   the fade gone. A joint property that only the clip faded from drives fades to its bind value the same way. A fade to
///   a clip still loading holds the clip it fades from and starts once the new clip has loaded (both clips, for a fade to
///   a blend). Then it computes every Pose's matrices down the joint hierarchy, keeping the last ones for motion vectors.
/// - An Animator with a blendClip plays its two clips in step: both at the same share of their length, which moves by the
///   delta times the speed over the two lengths mixed by Animator::blend, so without looping both stop at their ends
///   together. It blends the first clip's values towards the second's by that share; a joint property that only one of
///   them drives blends with its bind value as in a cross-fade, a property of an entity takes that clip's value. At
///   either end of the blend the one clip is sampled alone, as it is while the other isn't loaded. Once Animator::clip
///   loads after its blendClip, Animator::time goes on at the same share, now in its seconds. A cross-fade fades from the
///   whole blend, which plays on with the share it had.
/// - After every Animator has written the Poses, it applies the AnimationLayers, parents before children, so of two over
///   one Pose the nearer wins. It advances a layer's clip as an Animator's, and AnimationLayer::level with it: up over
///   fadeIn while the layer plays, down over fadeOut after stopLayer or so that it is 0 as a clip that doesn't loop ends.
///   It blends each property that the clip drives of AnimationLayer::joint and the joints below it from what the Pose
///   holds to the clip's value, by the level times the weight; the others are left alone. A layer whose clip is still
///   loading adds nothing and doesn't advance. A channel that names no joint, or an entity, is left out with one warning
///   per clip and channel; a layer whose joint is in no Pose at or below its entity moves nothing, with one warning.
/// - Each step that advances an Animator or a layer emits a ClipMarkerReached for each marker it passes, in the order it
///   passes them: those after the time it started at, up to and including the one it ends at, and when it wraps, those up
///   to the end and from the start on. Each comes at most once per update, however short the clip. The step that starts a
///   clip passes the markers at its very start too (0, or the end backwards); a clip restored from a save game goes on
///   without repeating them. Of two blended clips only the one with the larger share emits (Animator::clip below a blend of
///   0.5, else blendClip), at the same share of its length; in a cross-fade only what it fades to. A layer emits until it
///   has faded out.
/// - A step that brings a clip that doesn't loop to the end it plays towards emits one ClipFinished, for a blend with the
///   clip of the larger share; a layer that was stopped emits none.
/// - While a scene instance below an Animator or an AnimationLayer loads (PendingInstance), or a Pose's skeleton there, it
///   binds the targets that exist and leaves out a channel (or a layer's joint) that names nothing yet without a warning;
///   the instance's targets and the skeleton's joints join once they are there (a placed instance's Pose may wait for its
///   skeleton).
/// - Right after, it writes each JointAttachment's Transform from its joint's new matrix (see JointAttachment), parents
///   before children, so an attached entity never lags its joint. A playing world tags it and everything below it with
///   DynamicTag. It finds each attachment's Pose by attachedPose's rule, and searches again only once the hierarchy, the
///   Poses or the attachment's joint changed. A joint the Pose doesn't have, or no Pose to follow, leaves the Transform
///   alone, with one warning per entity and joint; while a scene instance below the parent loads (PendingInstance), or a
///   Pose's skeleton there, an attachment without a Pose waits without a warning. More than one Pose below the parent naming the joint warns once
///   per entity and joint, naming them, and the attachment follows the first.
/// - A Pose's run-time members are set to its skeleton's bind pose whenever they don't match it (see Pose).
/// - In UpdateMode::Edit it runs too, without advancing: each Animator's clip is sampled at its time, so the editor's
///   world (where an Animator's time is 0) shows the pose the game starts with, and a paused play world holds its pose.
///   An AnimationLayer applies at the level it has: 0 in the editor's world, where it adds nothing. Neither emits events.
///   It writes node-animated and attached Transforms there too, and marks the static ones dirty when they change, without
///   tagging them: the channels and attachments own those fields, so an inspector edit to them is overwritten.
/// - At begin, a playing world starts each Animator and AnimationLayer with playOnBegin, unless its state was restored
///   from a save game (Animator::stateSet); one added to a world whose last begin was a playing one's (a paused one's
///   included) starts the same way as it is added. A world begun in UpdateMode::Edit (the editor's) starts none.
/// @note World::addSystem makes it the registry's context (world::Registry::setContext). A script's animation::play, stop,
///       crossFade or blendClips writes the Animator, playLayer or stopLayer the AnimationLayer, and shows from
///       the next update: the system runs before scripts (Phase::Update). Entities added below a node-animated entity later aren't tagged, and renaming an entity
///       rebinds only at the next change of the hierarchy.
class AnimationSystem : public world::System
{
public:
    AnimationSystem();
    AnimationSystem(const AnimationSystem&) = delete;
    AnimationSystem(AnimationSystem&&) = delete;
    ~AnimationSystem() override;

    auto operator=(const AnimationSystem&) -> AnimationSystem& = delete;
    auto operator=(AnimationSystem&&) -> AnimationSystem& = delete;

    /// @brief Before the fixed steps, so attached colliders follow the pose physics steps with
    [[nodiscard]] auto phase() const -> world::Phase override { return world::Phase::PreUpdate; }
    /// @brief The editor shows the pose the game starts with
    [[nodiscard]] auto runsInEdit() const -> bool override { return true; }

    void onAttach(world::Registry& registry) override;
    void onDetach(world::Registry& registry) override;
    void onBegin(world::Registry& registry) override;
    void onUpdate(world::Registry& registry, float deltaSeconds) override;
    /// @brief Sets each Animator's and AnimationLayer's stateSet, so a world restored from the save game keeps whether it
    ///        plays
    void onSnapshot(world::Registry& registry) override;

private:
    struct Impl;

    void onPoseChanged(entt::registry& registry, entt::entity entity);
    // Each starts an Animator or a layer added after a playing world began by its playOnBegin, as onBegin does
    void onAnimatorAdded(entt::registry& registry, entt::entity entity);
    void onLayerAdded(entt::registry& registry, entt::entity entity);

    std::unique_ptr<Impl> m_impl;
};

// For scripts: each function writes the entity's Animator, or its AnimationLayer (playLayer, stopLayer), which the
// AnimationSystem reads at its next update, and needs no AnimationSystem itself. Those that take an Entity report their own
// failure (docs/adr/0026-calls-for-scripts-report-their-own-failures.md): for an entity that is null, gone or without an
// Animator, or for a clip that failed to load, was never loaded or is none, each changes nothing, logs one warning that
// names the entity and the reason (world::warnOnce) and returns false. A clip still loading is fine: it starts once it has
// loaded. The others return false, doing nothing, for an entity without their component.

/// @brief Starts or continues the Animator's clip where it is; one that stopped at its end starts over (at once with a
///        loaded clip, else once it has loaded)
auto play(Entity entity) -> bool;
/// @brief Gives the Animator another clip, or the same, and plays it from its start, ending any blend and cross-fade
auto play(Entity entity, assets::AssetRef<assets::AnimationClip> clip) -> bool;
/// @brief Stops the Animator: its pose holds where it is
auto stop(Entity entity) -> bool;
/// @brief Fades the Animator from the clip or blend it plays to another clip alone, from its start, over 'seconds', and
///        plays it. Without a clip to fade from, or with no time to fade, it's play(entity, clip). A fade that starts
///        during another fades from its new clip, dropping the old one.
auto crossFade(Entity entity, assets::AssetRef<assets::AnimationClip> clip, float seconds) -> bool;

/// @brief A clip and the value blendClips plays it alone at, such as a run and the speed it was made for
struct ClipPoint
{
    assets::AssetRef<assets::AnimationClip> clip;
    float at{ 0.0f };
};

/// @brief Blends the Animator between the clips of 'points', in rising order of ClipPoint::at, by 'value', and sets it
///        playing: it plays the two around the value in step, or the first or last alone beyond them. For a script to call
///        every update with a value that changes smoothly, such as a character's speed.
/// @details It sets Animator::clip, blendClip and blend, and Animator::time when it changes the clips.
/// - When the value moves between two other points, the time carries over as the share of the cycle, so the feet go on
///   where they were. That needs the clips' lengths: until both new clips have loaded, it holds the nearer end of the two
///   the Animator plays.
/// - An Animator that plays none of the points' clips cross-fades to the blend from its start over 'fadeSeconds', as
///   crossFade does.
/// - Without Animator::loop, clips that reached their ends stay there: play starts them over.
/// @return False, doing nothing, for an entity without an Animator or for no points
auto blendClips(world::Registry& registry, world::Entity entity, std::span<const ClipPoint> points, float value, float fadeSeconds) -> bool;

/// @brief Plays a clip from its start on the entity's AnimationLayer. During a layer's clip it starts over at once and
///        keeps AnimationLayer::level, so a second shot restarts the recoil without fading in again; a clip still loading
///        fades in once it has loaded.
auto playLayer(world::Registry& registry, world::Entity entity, assets::AssetRef<assets::AnimationClip> clip) -> bool;
/// @brief Fades the entity's AnimationLayer out over AnimationLayer::fadeOut, its clip playing on until then
auto stopLayer(world::Registry& registry, world::Entity entity) -> bool;

/// @brief The matrix of the Pose's joint of that name in the Pose entity's space (its GlobalTransform times it is the
///        joint's in the world), as of the AnimationSystem's last update; none without a Pose, a loaded skeleton or such
///        a joint, or before an AnimationSystem has built the Pose
[[nodiscard]] auto jointMatrix(Entity entity, std::string_view joint) -> std::optional<math::Float4x4>;

/// @brief The entity whose Pose the JointAttachment on 'attachment' follows: the nearest Pose at or above its parent;
///        failing that, the first entity in its parent's subtree (Registry::subtree order), its own subtree left out,
///        whose Pose's skeleton names its joint. Null for none, for an entity without a JointAttachment, and for a Pose
///        below whose skeleton the AnimationSystem hasn't built yet (Pose::builtFor).
/// @note An attachment that is a child of a scene instance's holder so finds the Pose of an instance member, which takes
///       no children of its own, and keeps it after Edit > Unpack.
[[nodiscard]] auto attachedPose(Entity attachment) -> world::Entity;
}
