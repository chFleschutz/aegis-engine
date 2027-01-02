# Architecture decisions

One file per decision, `NNNN-slug.md`. Cite one by its file name, never by a bare number. The first
eight were D1–D8 in the audit's decision list and keep their numbers here, so old citations in closed
issues and commits still resolve through the last column.

| ADR | Decision | Status | Formerly |
| --- | --- | --- | --- |
| [0001](0001-one-error-type-per-module.md) | Error types: one type per module, same shape | Accepted | D1 |
| [0002](0002-static-dynamic-hybrid.md) | Static/dynamic: hybrid | Superseded by [0023](0023-global-transforms-follow-by-comparison.md) | D2 |
| [0003](0003-drop-aegis-log.md) | Logging: drop the `aegis-log` dependency | Accepted | D3 |
| [0004](0004-foundation-module-name.md) | Foundation module: `aegis.base` now, renamed `aegis.core` once the legacy core is gone | Accepted | D4 |
| [0005](0005-alpha-mask-in-material-system.md) | Sponza alpha-mask/double-sided materials: a feature of the material system, not foundation work | Accepted | D5 |
| [0006](0006-preserve-mirrored-transforms.md) | Preserve mirrored transforms | Accepted | D6 |
| [0007](0007-engine-hosts-the-game.md) | Game-usage model: the engine hosts the game | Accepted | D7 |
| [0008](0008-asset-sources-and-import-cache.md) | Asset system: sources in the project, imported data in a cache | Accepted | D8 |
| [0009](0009-keep-cpu-geometry-path.md) | Keep the CPU geometry path | Superseded by [0018](0018-device-picks-geometry-path-settings-pick-effects.md) | |
| [0010](0010-local-reference-images.md) | Reference images: local comparison | Accepted | |
| [0011](0011-subproject-safe-paths.md) | Subproject use | Accepted | |
| [0012](0012-views-as-scoped-subgraphs.md) | Views render as scoped subgraphs of one frame graph, culling per view | Accepted | |
| [0013](0013-own-generic-row-major-math-library.md) | An own generic, row-major math library replaces glm | Accepted | |
| [0014](0014-main-thread-owns-the-device.md) | Threads: the main thread owns the device, asset slots and profiler; workers produce CPU data | Accepted, amended by [0020](0020-pipelines-compile-on-jobs.md) | |
| [0015](0015-resource-state-is-access-and-stages.md) | A resource state is one access kind and a set of shader stages | Accepted | |
| [0016](0016-own-retained-ui-for-games-and-editor.md) | An own retained UI library serves games and, later, the editor | Accepted | |
| [0017](0017-joints-are-pose-data-not-entities.md) | A skeleton's joints are data in a pose, not entities | Accepted | |
| [0018](0018-device-picks-geometry-path-settings-pick-effects.md) | The device picks the geometry path; graphics settings and presets pick the rest | Accepted | |
| [0019](0019-engine-is-a-subproject.md) | A game uses the engine as a subproject | Accepted | |
| [0020](0020-pipelines-compile-on-jobs.md) | A job may compile a graphics pipeline inside rhi, started and taken by the main thread | Accepted | |
| [0021](0021-clang-is-the-compiler.md) | Clang is the engine's compiler; MSVC is not supported | Accepted | |
| [0022](0022-depth-is-reversed.md) | Depth runs from 1 at the near plane to 0 at the far plane, in every view | Accepted | |
| [0023](0023-global-transforms-follow-by-comparison.md) | Writing a Transform moves the entity and what is below it, found by comparing; DynamicTag only picks the instance set | Accepted | |
| [0024](0024-declared-fields-repeat-their-name.md) | A field is registered beside its member by a macro that repeats its name | Accepted | |
| [0025](0025-scripts-drive-animation.md) | Scripts drive animation through the Animator, without an animation graph | Accepted | |
| [0026](0026-calls-for-scripts-report-their-own-failures.md) | Calls made for scripts report their own failures: a warning and something false, no `Error` | Accepted | |
| [0027](0027-one-objects-look-is-a-component.md) | One object's look is a component with fixed fields, not a material of its own | Accepted | |
