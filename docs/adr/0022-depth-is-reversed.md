# Depth runs from 1 at the near plane to 0 at the far plane

Decided 2026-12-28, see [#764](https://github.com/chFleschutz/aegis-engine/issues/764).

`math::perspective` and `math::orthographic` give a point on the near plane depth 1 and one on the far plane depth 0,
a depth target is cleared to 0, and the nearer of two depths is the greater one. This holds in every view, the shadow
views too. Why: lighting, ambient occlusion and decals read positions back from "Depth", and the perspective divide
crowds distant points together at the far plane's value. With that value at 1, where a 32-bit float is coarse, one step
of the depth is 2.4 cm at 200 m (`Camera`'s default near plane of 0.1 m), and it grows with the square of the distance.
At 0, where a float has the most values, it is about 0.02 mm there and grows with the distance.

The direction is written down once per language: `math::nearDepth`, `math::farDepth` and
`aegis/render_passes/depth.cppm` in C++, `shaders/modules/depth.slang` in the shaders. Everything else compares, clears
and reduces depths through those names.

**Considered options**
- *Reverse only the cameras, not the shadow views:* shadow maps gain nothing from it. But two conventions need two sets
  of projections, helpers and compare ops, and a mix-up draws a wrong shadow without an error.
- *An infinite far plane:* the usual companion of a reversed range. But light clusters, shadow cascades and the fog's
  distance to the sky read the far plane from the projection, so it stays finite.
- *A G-buffer texture with positions:* precise, but it costs memory and bandwidth for something the depth already holds.

**Consequences**
- A game or tool that builds a projection of its own, or compares depths, uses the new range.
- `rhi` stays neutral: its defaults (`CompareOp::Less`, a depth clear of 1) are Vulkan's usual ones, so a pipeline or an
  attachment that uses an engine projection names its own (`render_passes::nearerDepth`, `math::farDepth`).
