# Scripts drive animation, without an animation graph

Decided 2027-01-01.

What a character plays is said by a script, through its `Animator`: a clip, a blend of that clip with a second one, and,
over them, layers that play a clip on part of the body. `animation::blendClips` picks the two clips around a value such as
the character's speed, `crossFade` goes over to another clip, and the clips and the values they belong to are fields of
the script. There is no asset that holds states, transitions and blend trees. Why: a graph asset needs an editor, a file
format and a run-time of its own, and it is a second place for a game's logic: the script that knows whether the
character runs, falls or reloads would set variables for the graph to decide the same again. →
[M64](https://github.com/chFleschutz/aegis-engine/milestone/65),
[#1265](https://github.com/chFleschutz/aegis-engine/issues/1265),
[#1266](https://github.com/chFleschutz/aegis-engine/issues/1266),
[#1267](https://github.com/chFleschutz/aegis-engine/issues/1267).

## Considered options

- **An animation graph asset** (Unity's Animator Controller, Unreal's Animation Blueprint, Godot's AnimationTree): an
  animator without code could author transitions and see them in an editor. Rejected for its cost above; it could later
  drive the same `Animator` fields as a script does.

## Consequences

- The `Animator` blends two clips, not a list: two neighbours are all a blend over one value shows, and registered fields
  have no lists. A blend over two values (speed and direction) needs more.
- An `AnimationLayer` is a component of its own, which plays one clip over what the `Animator` wrote. A character that
  needs two layers has them on two entities at or above its `Pose`; the one nearer the `Pose` wins.
- A layer moves joints only, as an entity's `Transform` has no bind value to fade back to.
- The calls take the script's `aegis::Entity` and report their own failures
  ([0026](0026-calls-for-scripts-report-their-own-failures.md)): a clip that didn't load is a warning, and the character
  goes on with what it plays. What a clip reached (`ClipMarkerReached`, `ClipFinished`) comes as events.
- A change to a transition is a change to code, or to the script's fields in the inspector.
