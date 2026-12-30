# Static/dynamic: hybrid

Superseded by [`0023-global-transforms-follow-by-comparison.md`](0023-global-transforms-follow-by-comparison.md).

Formerly D2. Decided 2026-10-17.

Static entities stay frozen after `begin`. Structural changes
(entity create/destroy, `Mesh`/`Material` add/remove) bump a static-set version automatically
through the existing entt signals, and the static set is rebuilt when it changes. Moving a static
entity is explicit: the editor calls `markStaticDirty(entity)` after gizmo/inspector edits;
scripts that move their entity use `DynamicTag`. The rule is documented at `DynamicTag` and in
AGENTS.md. Why: all writes go through component references, which entt can't observe; automatic
tracking would need a setter API everywhere. Revisit with `InstanceStore` (7.1, [#86](https://github.com/chFleschutz/aegis-engine/issues/86)). → 1.7
([#40](https://github.com/chFleschutz/aegis-engine/issues/40)), 1.9 ([#44](https://github.com/chFleschutz/aegis-engine/issues/44)).

**Update 2026-11-29 ([#348](https://github.com/chFleschutz/aegis-engine/issues/348)):** structural changes and
static edits no longer bump the version. The instance bridge keeps a dirty list from the same signals, and the
`TransformSystem` tags each entity it recomputes with `RenderDirtyTag`, so a sync reads only the static entities
that changed. The version now means "read the whole static set again": connect, a cleared registry, `begin`, an
asset reload.

**Update 2026-12-22:** the registry marks a new entity static-dirty itself, so the next update computes its global
transform. Before, only a new `MeshRenderer` did, and a light, camera or empty created after `begin` stayed at the origin.
