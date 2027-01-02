# Animation: how a character moves as it is played

What plays a character's clips, how a script goes from one to the next, and how the steps are heard and
seen where the feet land. The comments in `aegis/animation/components.cppm` and
`aegis/animation/animation_system.cppm` are the reference; the terms (**animation clip**, **clip
marker**, **pose**, **animator**, **animation layer**, **joint attachment**) are defined in
[`GLOSSARY.md`](../GLOSSARY.md). The worked example is `scenes/locomotion.scene` of the samples, a Fox
that stands, walks, runs and looks around, with the script `games/examples/runner.cpp`; how to run it
is in [`games/README.md`](../games/README.md). How to write a script at all:
[`docs/scripting.md`](scripting.md).

`import aegis.game;` brings in the components and the events (in `aegis::` itself) and the functions below
(`aegis::animation`). The components are registered, so a scene file holds them and the editor's Inspector
edits them.

**The functions take the entity and report their own failures**
([`docs/adr/0026-calls-for-scripts-report-their-own-failures.md`](adr/0026-calls-for-scripts-report-their-own-failures.md)):
without the component, or with a clip that is missing or didn't load, they change nothing, log one warning that
names the entity and the reason, and return false. A clip that still loads is no failure: it starts once it is
there.

**Scripts decide what plays.** There is no graph of states and transitions as an asset: the script that
knows what the character does names the clips, and holds them as fields
([`docs/adr/0025-scripts-drive-animation.md`](adr/0025-scripts-drive-animation.md)).

## Which one does it

| The character | Use | In the sample |
|---|---|---|
| does one thing, then another | an `Animator` and `crossFade` | from walking to standing |
| does something faster or slower | `blendClips` | the walk and the run, by its speed |
| does two things at once | an `AnimationLayer` and `playLayer` | looks around while it walks |
| makes something happen at a moment of a clip | a marker and `ClipMarkerReached` | the footsteps |
| carries something on a joint | a `JointAttachment` | the dust at each foot |

The entities of the sample:

```
Runner          Animator, AnimationLayer, the Runner script
├─ Fox          the instance of models/fox/Fox.gltf, with the Pose
├─ FrontLeft    JointAttachment, ParticleEmitter
├─ FrontRight   ... and so on, one for each foot, named as its markers
```

The `Animator` is above the model, not in it: it plays on every `Pose` at or below its entity, so the
instance stays as the file has it.

## Clips and cross-fades

An `Animator` plays one `clip`. With `playOnBegin` it starts as the game does, with `loop` it starts
over at its end, and `speed` is how fast it plays, negative for backwards. From a script:

- **`crossFade(entity(), clip, seconds)`** goes over to another clip from that clip's start.
  This is what a change of what the character does needs.
- **`play(entity(), clip)`** changes at once, **`stop(entity())`** holds the pose, and **`play(entity())`** goes on.

What a script sets shows from the next update, because the animation runs before the scripts.

Its limits:

- **A cross-fade that starts during another drops the clip the first one came from,** and the pose
  jumps. `Runner` starts none while `Animator::fadeFrom` is set, so a key pressed in that quarter of a
  second takes effect when the fade is over.
- **The clip it fades from plays at `Animator::speed` too.** `Runner` sets it to 0 as it fades to standing and
  back to 1 once the fade is over, or the feet would step on the spot.
- A clip without `loop` holds its last pose. `ClipFinished` tells the scripts that it got there.
- A clip moves the joints, and the entities below the `Animator` that it names, but not the character over the
  ground: the sample's script moves its `Transform`.

## Blending by a value

`blendClips` plays what lies between clips that each belong to a value, such as a walk and a run that
each belong to a speed:

```cpp
const std::array points{ animation::ClipPoint{ walk, walkSpeed }, animation::ClipPoint{ run, runSpeed } };
animation::blendClips(entity(), points, speed, fadeSeconds);
```

At 1.4 m/s the Fox walks, at 3.5 m/s it runs, and halfway it does half of each. Both clips are always at
the same share of their length, so two that hold the same cycle stay in step. **Call it in every
update,** with a value that changes smoothly: it sets the blend to the value at once, and an abrupt
change shows as a jump. `Runner` speeds up and slows down by its `acceleration`.

- **Coming from another clip,** it cross-fades to the blend over `fadeSeconds`. The Fox starts to walk
  this way.
- **Below the first value and above the last,** that clip plays alone at its own pace. `Runner` lowers
  `Animator::speed` with the speed below `walkSpeed`, so that the feet don't outrun the Fox.

**Feet skate when a clip's value is wrong.** The right one is the speed at which the feet on the ground
move backwards in the clip: 1.4 m/s for the Fox's walk at its size in the scene, which the ground's tiles
make easy to see. A gallop's feet touch the ground too briefly for one such speed (the Fox's rear feet move at
about 2.3 m/s, the front ones at 4.3), so 3.5 m/s is a choice between them.

Its limits:

- It blends over one value, two clips at a time. Speed and direction together need more.
- The clips should hold the same cycle and start on the same step. The sample's walk starts with a front foot and
  its gallop with the rear ones, so the middle of the blend is a mix of two gaits, for the moment it takes to speed up.
- While one of the two clips around the value still loads, it holds the nearer of those it plays. When one failed to
  load, it warns and the `Animator` keeps what it plays.

## Layers

An `AnimationLayer` plays a second clip over what the `Animator` wrote, on its `joint` and every joint below
it. The Fox's is on `b_Neck_04`, so only the neck and the head look around and the legs walk on.

- **`playLayer(entity(), clip)`** starts it, **`stopLayer(entity())`** fades it out. A clip that doesn't loop also fades
  out by itself, so that it is gone as the clip ends.
- **`fadeIn` and `fadeOut`** are its seconds to come and go, 0.4 for the look. `weight` is its share at full
  strength: 1 replaces what the `Animator` plays there.

Its limits:

- **Playing it again starts the clip over at once,** which is right for a recoil. A look that starts over turns the
  head back in one frame, so `Runner` leaves `Look` alone while the layer plays.
- A layer moves joints only, no entities.
- A character that needs two has them on two entities at or above its `Pose`; the one nearer the `Pose` wins.
- A clip of no length, a single pose, needs `loop` to show.

## Markers and their events

A marker names a moment of a clip. It is written in the model's sidecar, beside the clip's ID, in seconds
from the clip's start ([`docs/asset-system.md`](asset-system.md), "Markers per animation clip"). In
`models/fox/Fox.gltf.meta`:

```json
"AnimationClip/Walk": {
  "id": "13f8e274af63faeb",
  "markers": [ { "name": "FrontLeft", "time": 0.052 }, { "name": "FrontRight", "time": 0.413 } ]
}
```

Whenever a clip passes one, every script can read a `ClipMarkerReached` with the entity of the `Animator` or the
layer, the clip and the marker's name:

```cpp
for (const auto& reached : events<aegis::ClipMarkerReached>())
{
    if (reached.entity == entity()) // Every script gets the markers of every entity
        land(reached.marker);
}
```

`Runner` looks for its child with the marker's name, bursts the dust there and plays the sound with
`audio::playAt`. So a new step needs a marker and a child, and no code.

Its limits:

- **The event comes one update after the step,** like every event. By then the foot has moved on a little.
- **Of two blended clips only the one with the larger share tells its markers.** When the blend crosses the
  middle, a step can come twice or not at all.
- In a cross-fade only the clip it fades to tells them. A layer does until it has faded out.
- A marker past the clip's end is dropped with a warning when the clip loads.
- A clip that loops and is saved before its first update doesn't repeat a marker at its very start after
  the game is loaded.

## Joint attachments

A `JointAttachment` keeps its entity on a joint of a `Pose`, or on a socket of the skeleton, which is a joint with an
offset the model's users share. Its own `location`, `rotation` and `scale` come on top, in the joint's space. The
Fox's feet are the joints `b_LeftHand_011`, `b_RightHand_08`, `b_LeftFoot02_018` and `b_RightFoot02_022`, and
the attachments' offsets go from there to the soles.

Put the entity beside the model's instance, under the same parent: an instance takes no children of its own, and the
attachment finds the `Pose` next to it.

Its limits:

- It writes the entity's `Transform` in every update, so nothing else can move that entity. Use the offset.
- The joint's scale counts: the model's units are centimeters here, so the offsets are too.
- **In a script's update the entity's `GlobalTransform` is still last frame's.** `Runner` asks
  `worldLocation()` for the place of the sound.
- A joint the skeleton doesn't have leaves the entity where it is, with one warning in the log.

## The sample as a whole

`Runner` does this in each update:

1. It changes its speed towards what the input asks for, turns towards the input's direction and moves
   forward. It always goes where it faces, so a turn is an arc and no foot slides sideways.
2. Standing still it cross-fades to `Survey`, moving it calls `blendClips`.
3. On `Look` it plays `Survey` on the layer. The same clip serves both: on the layer only its
   neck and head count.
4. It reads the markers and lets each foot land.

It moves without physics, through whatever is in its way: a character that collides has a
`CharacterController`, as `first_person.cpp` drives one.

`aegis-test --headless --locomotion` plays the scene at 30, 60 and 144 frames per second and holds the blend against
the speed, the sounds and the dust against the markers, and the look against a run without it
(`tests/device/checks/locomotion.cpp`).
