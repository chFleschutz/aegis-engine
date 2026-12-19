# A job may compile a graphics pipeline inside rhi, started and taken by the main thread

Decided 2026-12-19, see [#1002](https://github.com/chFleschutz/aegis-engine/issues/1002). Amends
[`0014-main-thread-owns-the-device.md`](0014-main-thread-owns-the-device.md).

`rhi::Device::startPipeline` starts a graphics pipeline's creation on a `core::JobSystem` job and returns a
`rhi::PendingPipeline` (`done`, `wait`, `take`; its destructor waits). The job creates the pipeline's shader
modules (`vkCreateShaderModule`, naming each for validation's messages) and then the pipeline
(`vkCreateGraphicsPipelines`), from a copy of the desc, which Vulkan allows from any thread: the device's create
calls are free-threaded, the modules are the job's alone, and the pipeline cache is internally synchronized, since
rhi creates it without `VK_PIPELINE_CACHE_CREATE_EXTERNALLY_SYNCHRONIZED_BIT`. The main thread still makes every
other rhi call: it starts the job, names the pipeline when it takes it, and frees the modules then. The passes'
`PipelineLibrary::startGraphics` uses it for the draw batches' pipelines: a batch whose pipeline is in creation is
not drawn, and draws from the frame a lookup finds it done. Each technique's pipeline is its own, so for a frame or
a few a new batch may cast its shadow before it draws, or the other way round. A creation nothing asks for again
stays in the library until it goes. `Engine::waitForAssets` makes the next frame wait for its pipelines, and so
does every frame of a run with `AppDesc::waitForStartupAssets` (headless runs, smoke tests, reference images), so
those render the same frames every time. Pipelines made at startup and the passes' own (compute passes, the UI's)
stay synchronous.

Why: creating the pipelines of a scene's new material variants took 20–44 ms of one frame's `prepare` on the
main thread, which put the last loading frame of a Sponza open over the 50 ms bar of
[M42](https://github.com/chFleschutz/aegis-engine/milestone/43). With a warm pipeline cache most of it was the shader
modules, whose SPIR-V the validation layer checks (on in Debug and Development), so both calls go to the job. Neither
touches the state 0014 keeps lock-free (the pools, bindless free lists, deletion queue, `UploadManager`), so they
leave the main thread without a lock anywhere else. The cost is that a new variant shows a frame or a few late, and
that a creation in flight must end before its library, the job system and the device: the library holds the
pending pipelines and waits for them when it goes, and the device asserts none outlives it.

**Considered options**
- *A thread-safe create that render_passes runs in its own jobs:* the same work on the same workers, but the
  exception to 0014 would spread to every caller instead of staying in one rhi call.
- *A compile thread of rhi's own:* no job system to pass in, but one more thread beside the workers, and it
  competes with them for cores.
- *A fallback pipeline, or holding the scene back until every pipeline is made:* the batch would draw wrong, or
  the whole scene would wait for its slowest variant.
