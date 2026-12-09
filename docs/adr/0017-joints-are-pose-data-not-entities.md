# A skeleton's joints are data in a pose, not entities

Decided 2026-12-09.

A skinned model's joints live in a `Pose` component as a dense array of joint transforms, for the `Skeleton` asset it
names; the model's scene makes no entity per joint. One `Pose` sits on the model's root (or one per skin), and the
meshes that share a skin share it. An `Animator` writes clip channels into the poses at or below it by joint name, and
into node entities' `Transform`s by `Name` for node animation. An entity follows a joint through a `JointAttachment`
(a joint name and an offset), written in the same update as the pose so it never lags a frame. Why: a character costs
one entity and one contiguous pose instead of 50 to 70 dynamic entities in the transform system, which scales to
crowds, at the cost of the scene tree's free attachments, hierarchy view and per-bone scripting, which attachments and
named joints give back. Unreal and Godot keep bones as data the same way; Bevy and Unity's default make them
entities or objects. → [M38](https://github.com/chFleschutz/aegis-engine/milestone/39),
[#532](https://github.com/chFleschutz/aegis-engine/issues/532),
[#733](https://github.com/chFleschutz/aegis-engine/issues/733),
[#734](https://github.com/chFleschutz/aegis-engine/issues/734),
[#738](https://github.com/chFleschutz/aegis-engine/issues/738).

## Considered options

- **Joints as entities** (Bevy, Unity's default): every bone an entity the `TransformSystem` updates, with
  attachments, physics and the editor's hierarchy for free. Rejected for its cost per character.
- **Both modes behind one format** (Unity's "Optimize Game Objects"): possible later, since skeletons and clips name
  joints by name and neither format depends on the mode.
