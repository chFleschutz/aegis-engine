export module aegis.animation:components;

import std;
import aegis.assets.data;
import aegis.math;
import aegis.reflect;

export namespace aegis::animation
{
/// @brief A joint's local transform in its parent joint's space after the joint's parent offset (assets::Joint::parentOffset),
///        or in the Pose entity's space for a root joint
struct JointTransform
{
    math::Float3 location{ 0.0f };
    math::Quat rotation = math::Quat::identity();
    math::Float3 scale{ 1.0f };
};

/// @brief An entity's pose of a Skeleton: each joint's local transform and its matrix in the entity's space. Joints are
///        data here, not entities: a character adds one entity, and its pose is a dense array in the skeleton's order.
///        An Animator at or above the entity moves it, and AnimationLayers over it (AnimationSystem). Each update starts
///        the joints from the skeleton's bind pose before the Animators sample their clips, so a joint no clip drives shows its bind pose,
///        and so does a Pose that no Animator drives.
/// @note Only 'skeleton' is saved. The other members are run-time state, never saved: the AnimationSystem sets them to
///       the skeleton's bind pose whenever they don't match it (a new world such as the editor's play copy, a changed or
///       reloaded skeleton) and recomputes the matrices each update. They are empty while the skeleton isn't loaded.
struct Pose
{
    assets::AssetRef<assets::Skeleton> skeleton;

    /// @brief Each joint's local transform, in Skeleton::joints order
    std::vector<JointTransform> joints;
    /// @brief Each joint's matrix in the Pose entity's space: its parent's matrix times its parent offset times its local
    ///        transform's
    std::vector<math::Float4x4> matrices;
    /// @brief The matrices of the update before, for motion vectors (the same as 'matrices' after a rebuild)
    std::vector<math::Float4x4> previousMatrices;
    /// @brief The skeleton the members above were built for
    std::shared_ptr<assets::Skeleton> builtFor;
};

/// @brief Plays an animation clip, or a blend of two, on the Poses at or below its entity and on the entities below it
///        that the clips' channels name (AnimationSystem)
struct Animator
{
    assets::AssetRef<assets::AnimationClip> clip;
    /// @brief A second clip that plays in step with 'clip', both at the same share of their length: a walk and a run; none
    ///        for 'clip' alone. At speed 1 a cycle lasts as long as the two lengths mixed by 'blend'.
    /// @note While one of the two isn't loaded, the other plays alone. A clip of no length, a single pose, leaves the
    ///       cycle the other's length.
    assets::AssetRef<assets::AnimationClip> blendClip;
    /// @brief The share of 'blendClip', from 0 ('clip' alone) to 1 ('blendClip' alone); a value outside counts as the
    ///        nearer end. Not read without a 'blendClip'.
    float blend{ 0.0f };
    /// @brief How fast the clip plays: 1 at its own speed, negative backwards
    float speed{ 1.0f };
    /// @brief Starts over at the end (or at the start, playing backwards) instead of stopping there
    bool loop{ true };
    /// @brief Starts playing when the world begins playing, or when it is added to a playing world
    /// @note Read as the Animator is added to a playing world: a script adds it whole
    ///       (`registry.add<Animator>(entity, Animator{ ... })`), since a value set after adding it comes too late
    bool playOnBegin{ true };

    // State fields (saved in save games, not scene files)
    /// @brief The seconds into 'clip' it is at, or into 'blendClip' while 'clip' has no length or isn't loaded
    float time{ 0.0f };
    /// @brief Whether it advances; a stopped Animator holds its pose
    bool playing{ false };
    /// @brief Whether 'playing' holds a saved state: the next begin keeps it instead of applying playOnBegin, and clears
    ///        the flag (AnimationSystem::onSnapshot sets it)
    bool stateSet{ false };

    // Run-time state of a start and a cross-fade (animation::crossFade), never saved: a restored save game shows the
    // clip it fades to, at once. Of the starts that still waited for their clip, only that of a clip played backwards
    // without looping, from 0, waits again.
    /// @brief The clip it fades from; none when it isn't fading
    assets::AssetRef<assets::AnimationClip> fadeFrom;
    /// @brief The second clip of the blend it fades from, none when it fades from 'fadeFrom' alone, and its share
    assets::AssetRef<assets::AnimationClip> fadeFromBlendClip;
    float fadeFromBlend{ 0.0f };
    /// @brief The seconds into 'fadeFrom' it is at, or into 'fadeFromBlendClip' while 'fadeFrom' has no length
    float fadeFromTime{ 0.0f };
    /// @brief The seconds of the fade gone and in all
    float fadeElapsed{ 0.0f };
    float fadeDuration{ 0.0f };
    /// @brief A start (crossFade, play, playOnBegin) waits for the clip's duration: once the clip has loaded,
    ///        the AnimationSystem moves a time at the end the Animator plays towards to the other end
    bool startPending{ false };
    /// @brief Nothing has moved the clip since it started (crossFade, play with a clip or from an end, playOnBegin), so the
    ///        first step that does also passes the markers at its very start (ClipMarkerReached)
    bool startMarkersDue{ true };
};

/// @brief Plays an animation clip over part of the Poses at or below its entity, after every Animator has written them
///        (AnimationSystem): a character reloads while it runs, or is hit without its legs stopping. Scripts start and end
///        it (animation::playLayer, stopLayer).
/// @note A character that needs two layers has them on two entities at or above its Pose; the one nearer the Pose wins. A
///       layer moves joints only: a clip's channels that name entities (node animation) are left out.
struct AnimationLayer
{
    assets::AssetRef<assets::AnimationClip> clip;
    /// @brief The name of the joint it plays on, together with every joint below it; empty for all joints
    std::string joint;
    /// @brief How fast the clip plays: 1 at its own speed, negative backwards
    float speed{ 1.0f };
    /// @brief Starts over at the end instead of fading out towards it. A clip of no length, a single pose, needs it to show.
    bool loop{ false };
    /// @brief Starts playing when the world begins playing, or when it is added to a playing world (as
    ///        Animator::playOnBegin, it is read as the layer is added)
    bool playOnBegin{ false };
    /// @brief Its share at full strength, from 0 to 1, where 1 replaces the Animator's values of the joints the clip drives
    float weight{ 1.0f };
    /// @brief The seconds it takes to fade in once it plays, and to fade out after stopLayer or towards the end of a clip
    ///        that doesn't loop, in the world's scaled time. A clip shorter than the two turns around before it is fully in.
    float fadeIn{ 0.2f };
    float fadeOut{ 0.2f };

    // State fields (saved in save games, not scene files)
    /// @brief The seconds into 'clip' it is at
    float time{ 0.0f };
    /// @brief Whether it plays; one that was stopped still advances until it has faded out
    bool playing{ false };
    /// @brief How far it is faded in, from 0 (it adds nothing) to 1
    float level{ 0.0f };
    /// @brief Whether 'playing' holds a saved state, as Animator::stateSet
    bool stateSet{ false };

    // Run-time state, never saved
    /// @brief A start waits for the clip's duration, as Animator::startPending
    bool startPending{ false };
    /// @brief Nothing has moved the clip since it started, as Animator::startMarkersDue
    bool startMarkersDue{ true };
};

/// @brief Makes its entity follow one joint of a Pose, at an offset from the joint: how a prop sits in a hand or a
///        collider follows a limb (AnimationSystem). The joint is named directly, or through a socket of the Pose's
///        skeleton (assets::Socket), which adds the socket's offset before its own. The Pose is the nearest at or above
///        its parent, failing that the first below its parent whose skeleton names the joint or the socket
///        (animation::attachedPose), so a child of a scene instance's holder follows the instance's Pose.
/// @note The AnimationSystem writes the entity's Transform (the joint's matrix times the socket's offset times its own,
///       in the parent's space) each update, right after it computes the pose, so the entity never lags the joint; the
///       Transform's own value is overwritten. Without such a joint, socket or Pose, the entity stays where its
///       Transform puts it.
struct JointAttachment
{
    /// @brief The name of the joint it follows, as the Pose's skeleton names it; not read while 'socket' is set
    std::string joint;
    /// @brief The name of the socket of the Pose's skeleton it follows (assets::Skeleton::sockets), looked up on every
    ///        update; when set, it wins over 'joint'
    std::string socket;
    /// @brief The offset from the joint, in the joint's space; with a socket, from the socket, in the socket's space
    math::Float3 location{ 0.0f };
    math::Quat rotation = math::Quat::identity();
    math::Float3 scale{ 1.0f };
};

/// @brief Registers Pose, Animator, AnimationLayer, JointAttachment and SkinnedMeshRenderer (see
///        world::registerComponent), so a scene file saves them and the editor shows them: a Pose's skeleton, an Animator's clip, blendClip, blend, speed, loop and
///        playOnBegin, an AnimationLayer's clip, joint, speed, loop, playOnBegin, weight, fadeIn and fadeOut, a
///        JointAttachment's joint, socket and offset, and a SkinnedMeshRenderer's mesh, material and Pose entity. An
///        Animator's time, playing and stateSet and those of an AnimationLayer with its level are state fields
///        (reflect::TypeBuilder::state): save games keep them, scene files don't. The rest is run-time state that nothing
///        saves.
auto registerComponents(reflect::TypeRegistry& types) -> std::expected<void, reflect::Error>;
}
