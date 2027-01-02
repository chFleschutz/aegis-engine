// aegis.game:names: the nouns a game's scripts name, in aegis:: beside Transform and Entity, so a script neither spells
// the module a type comes from nor imports aegis.platform for a key or aegis.serialize for a prefab's type.
//
// The types stay where they are; these are their short names. What a script calls stays grouped by what it acts on, with
// its options and results (physics::raycast and its CastOptions, audio::play), and so do the UI's controls (ui::Label).
export module aegis.game:names;

import std;
import aegis.animation;
import aegis.assets.data;
import aegis.audio;
import aegis.particles;
import aegis.physics;
import aegis.platform;
import aegis.scripting;
import aegis.serialize;

export namespace aegis
{
// Scripts, and the events that tell them what became of a request
using scripting::PlayerDataSaved;
using scripting::SaveGameFinished;
using scripting::SceneChangeFinished;
using scripting::Script;

// Physics
using physics::BoxShape;
using physics::CapsuleShape;
using physics::CharacterController;
using physics::Collider;
using physics::ConvexShape;
using physics::MeshShape;
using physics::MotionType;
using physics::RigidBody;
using physics::SphereShape;

// Audio
/// @brief The group a sound plays on, with a volume of its own (audio::Bus)
using AudioBus = audio::Bus;
using audio::AudioSource;
using audio::MusicDesc;
using audio::SoundDesc;
using audio::SoundId;

// Animation, with the events that tell scripts what a clip reached, and particles
using animation::AnimationLayer;
using animation::Animator;
using animation::ClipFinished;
using animation::ClipMarkerReached;
using animation::JointAttachment;
using animation::Pose;
using particles::ParticleEmitter;

// Assets
using assets::AnimationClip;
using assets::AssetId;
using assets::AssetRef;
using assets::AudioClip;
using serialize::Scene;
using serialize::SceneInstance;
using serialize::UiDocument;

// Input
using platform::AxisBinding;
using platform::AxisPair;
using platform::CursorMode;
using platform::GamepadAxis;
using platform::GamepadButton;
using platform::InputSource;
using platform::inputSourceName;
using platform::Key;
using platform::MouseButton;
}
