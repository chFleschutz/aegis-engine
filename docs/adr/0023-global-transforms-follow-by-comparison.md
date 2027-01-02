# Global transforms follow the Transform, found by comparing

Decided 2026-12-27. Supersedes [`0002-static-dynamic-hybrid.md`](0002-static-dynamic-hybrid.md).

Writing an entity's `Transform` moves it, with everything below it, whatever its tags. The `TransformSystem` keeps the
`Transform` each global transform was last computed from (`ComputedTransform`), compares every entity's with it in each
update, and recomputes the changed entities and their descendants once, parents first. Changing an entity's parent
through the registry marks it, so it is recomputed too.

`DynamicTag` no longer decides whether an entity moves. It says that the entity moves in most frames, and the instance
bridge keeps its instance in the dynamic set, which it reads in every sync. An untagged entity that moves stays in the
static set, and the bridge reads it again in the frames it moves (`RenderDirtyTag`).

Why: under the old rule a script that wrote an untagged entity's `Transform` changed nothing on screen, with no message,
and the tag didn't pass down, so the child mesh of a falling crate stayed in the air. The old ADR rejected automatic
tracking because entt can't see a write through a reference. A comparison needs no write to be seen, and it is cheap:
10 floats per entity, about 0.06 ms for 10,000 entities and 0.7 ms for 100,000 in a Release build.

## Considered options

- **A setter for the `Transform`**, which marks the entity: every write in every script would have to go through it, and
  one that doesn't fails as silently as before.
- **Tagging an entity as it first moves**: a scene would save the tag, and a door that opened once would cost a dynamic
  instance for good.

## Consequences

- The comparison runs over all entities in every update, moving or not.
- It compares bit by bit, so a NaN doesn't count as changed in every frame.
- `ComputedTransform` is not registered: no scene file or save game holds it.
- The dirty static instances upload as one range from the first to the last, so many untagged movers far apart upload
  what lies between. That is why the tag stays for what moves in most frames.
- `Registry::markStaticDirty` stays for what a comparison can't see, such as a new `MeshRenderer`.
- A `MeshRenderer` follows the same rule since 2027-01-02: each sync of the instance bridge compares the mesh and the
  material of every static renderer with what its instance draws, so writing the component is enough.
- A write after the `TransformSystem` ran (`Phase::LateUpdate`) shows in the next frame.
- An entity with a static body is drawn where it is moved, but its body stays where it was made.
- What 0002 says about the static set still holds: the instance bridge follows structural changes through the registry's
  signals, a sync reads only the static entities that changed, and the static version means "read them all again".
