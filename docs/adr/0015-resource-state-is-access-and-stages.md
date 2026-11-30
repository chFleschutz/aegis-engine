# A resource state is one access kind and a set of shader stages

Decided 2026-11-30, see [#386](https://github.com/chFleschutz/aegis-engine/issues/386).

`rhi::ResourceState` becomes `{Access access; ShaderStage stages;}`. `Access` is one kind per declaration:
Unknown, ColorAttachment, DepthWrite, DepthRead, ShaderRead, StorageRead, StorageWrite, IndirectRead, CopySrc,
CopyDst or Present. `stages` is a flag set, and only the shader and storage kinds read it, apart from `DepthRead`,
whose stages, if any are set, also let those stages sample the depth image (a read-only depth attachment sampled in
the same pass). `StorageWrite` includes reads, so a read-modify-write is one declaration. Each kind maps to one image
layout. Attachments take their layout from the declared state, not from their store op. Named constants keep the
common cases short at the call site.

Why: a resource read by two stages, or a storage image written from a fragment or mesh shader, can then be
expressed without a new enumerator for each combination. The layout derivation stays one lookup. The cost is
migrating about 64 call sites, mostly in `render_graph`, `render_passes` and the device tests.

**Considered options**
- *Keep the enum and add enumerators:* the smallest diff, but the combinations multiply, and storage access from
  each stage needs its own value.
- *Raw sync2 access and stage flags:* the most expressive, but callers can name combinations that make no sense,
  and the image layout has to be derived separately.
- *Access as a flag set:* combined uses (`DepthRead | ShaderRead`) are direct, but the conversion has to reject
  incompatible sets and pick one layout among several.

→ [#386](https://github.com/chFleschutz/aegis-engine/issues/386), acceleration-structure states
([#392](https://github.com/chFleschutz/aegis-engine/issues/392)).
