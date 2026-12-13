# The device picks the geometry path; graphics settings pick the rest

Decided 2026-12-13. Supersedes [`0009-keep-cpu-geometry-path.md`](0009-keep-cpu-geometry-path.md).

The geometry path follows the device and is not a setting: the GPU-driven path where mesh shaders exist (the modern
tier), the CPU-driven path elsewhere (the baseline tier). Everything else a player can change is a graphics setting: an
effect's quality (a resolution, a sample count, off) or its effect method (shadow maps or ray-traced shadows), with the
methods a device can't run hidden. A graphics preset (Low to Ultra) is a named set of graphics settings; the default one
is picked from the device's capabilities, not from measured performance. The top preset defines the look: new effects
are designed for it first, and lower presets scale it down. The baseline tier must still run the editor and games and
draw everything a scene holds, but it may default to a low preset and gets no performance work.

Why: visuals come first, but the editor must run on a laptop, whose integrated GPU (Intel before Meteor Lake, like
NVIDIA before Turing and AMD before RDNA2) has neither mesh shaders nor ray tracing. A setting is cheap when it changes
numbers or swaps one pass for another behind the same output, and expensive when other features build on it. Every
geometry feature (culling, shadow views, skinning, motion vectors) builds on the geometry path, so a player toggle there
would double them for no visible gain; effect methods stay independent of each other and are tested one by one, not in
combination.

## Considered options

- **Fixed tiers, no mixed devices**: mesh shaders and ray tracing together, or neither. It kept testing at two
  configurations, but sent a GPU with mesh shaders and no ray tracing (the GTX 16 series) to the CPU-driven path.

## Consequences

- Every method of an effect writes the same output (one shadow term, one AO texture), so the frame graph swaps methods
  without the passes that read the output noticing. Raster methods stay as the fallback of ray-traced ones.
- Graphics settings are a player-facing layer over pass settings, which stay developer tunables: one graphics setting
  ("Shadows: High") sets several pass-setting fields. A setting that changes resource sizes or which passes exist
  rebuilds the frame graph.
- Reference images cover each effect method; each shipped preset gets a smoke run, not reference images of its own.
- Geometry features go into stages both paths share, so the paths differ only in how they draw: skinning is a compute
  pass both draw from ([#533](https://github.com/chFleschutz/aegis-engine/issues/533)). The CPU-driven path stays the
  visual reference for the GPU-driven path's geometry; if it grows costly, replace it with compute culling and indirect
  vertex-shader draws rather than drop it.
- Not built yet: with one method per effect today, the graphics-setting layer and presets come with game export (M39) or
  the first ray-traced effect, whichever lands first.
