# The main thread owns the device, the asset slots and the profiler

Decided 2026-11-30, see [#345](https://github.com/chFleschutz/aegis-engine/issues/345). Amended by
[`0020-pipelines-compile-on-jobs.md`](0020-pipelines-compile-on-jobs.md): a job may run a graphics pipeline's
creation inside rhi, which the main thread starts and takes.

Only the main thread, which creates the `Device` and runs the frame loop, calls `rhi::Device`, writes
`AssetSlot`s and records into the `Profiler`. It may do so anywhere in its frame. Worker threads produce CPU data
only (`ModelData`, `TextureData`, cache blobs). The main thread turns that data into GPU resources and publishes
it to the asset slots at the safe point. Debug builds assert the owner thread in the device's mutating calls, the
asset library's slot writes and the profiler's recording calls.

Why: the device's pools, bindless free lists, deletion queue and `UploadManager` stay lock-free. A single owner
check catches misuse that validation doesn't report. The rule matches the split that already exists between a
CPU import and a GPU upload. The cost is that every upload is serialized on the main thread, which is acceptable
while the import, not the upload, is the slow part.

**Considered options**
- *Thread-safe resource creation:* workers call `createBuffer` and upload. Background loading gets more parallel,
  but every rhi call takes a lock and misuse can no longer be caught by one owner check.
- *Per-thread upload contexts behind a synchronized front:* this scales furthest, but it designs the job system
  before it exists.
- *A per-thread profiler:* this is ready for workers, but no thread uses it yet. How jobs are timed is #259's question.

→ the owner-thread asserts ([#345](https://github.com/chFleschutz/aegis-engine/issues/345)), the job system
([#259](https://github.com/chFleschutz/aegis-engine/issues/259)) and background loading
([#260](https://github.com/chFleschutz/aegis-engine/issues/260)).
