# rhi

The render hardware interface: the only code that talks to Vulkan. Read this before writing rhi code
or anything that creates descriptors, pipelines or buffers through it. The terms (`Handle`,
`Descriptor`, `Id`, bindless slot) are defined in `GLOSSARY.md`.

## Vulkan stays inside rhi

- The rhi modules use `import vulkan` (the pinned SDK's Vulkan-Hpp module) and `vk::raii`, never
  `#include <vulkan/vulkan.h>`. The vulkan module is linked PRIVATE, so code outside rhi cannot name
  `vk::` types; everything else goes through `aegis::rhi`.
- rhi classes expose native `vk::` handles for interop (`Device::device()`, `Buffer::vk()`, ...).
  ImGui's Vulkan backend sits behind `rhi::ImGuiBackend`.
- Vulkan-Hpp is built without exceptions and with `VULKAN_HPP_USE_STD_EXPECTED`: calls with one
  success code return `std::expected` (test `has_value()`, read `.error()` and `*result`). Calls with
  several success codes (`acquireNextImage`, `QueryPool::getResults`) still return `vk::ResultValue`
  (`.result`, `.value`). A failed call asserts in a debug build before the `std::expected` is built
  (`docs/agent-notes.md`), except for an out-of-date swapchain: acquire and present return
  `eErrorOutOfDateKHR` (`VULKAN_HPP_HANDLE_ERROR_OUT_OF_DATE_AS_SUCCESS`), and `Swapchain` handles it.

## Conventions

- Trailing return types, `[[nodiscard]]`, and `Desc` nested config structs.
- Packed generational handles (`ResourceHandle<T>` / `BufferHandle` / `ImageHandle`) are the public
  currency instead of raw pointers. A resource *owns* its descriptors
  (`ImageView::sampledDescriptor()`, `Sampler::descriptor()`).
- Descriptors are bindless with fixed slots; **buffers use buffer device address, not descriptors**.
- Every pipeline shares one layout (the bindless set plus 128 bytes of push constants), so
  `Pipeline::*Desc` names no layout. Shaders get buffer addresses and descriptor indices through push
  constants (`shaders/modules/README.md`).
- Only the main thread calls the device ([`docs/adr/0014-main-thread-owns-the-device.md`](../../docs/adr/0014-main-thread-owns-the-device.md)),
  with one exception: `Device::startPipeline` creates a graphics pipeline and its shader modules on a
  `core::JobSystem` job and returns a `PendingPipeline`, which the main thread takes once `done()`
  ([`docs/adr/0020-pipelines-compile-on-jobs.md`](../../docs/adr/0020-pipelines-compile-on-jobs.md)). A pending
  pipeline must go before the device (asserted); its destructor waits for the job.
- Memory comes from VMA, behind the unexported `:memory` partition. Code above rhi reads it as plain
  numbers: `Device::memoryStats()` per heap (allocated bytes, usage and budget, from the driver where the
  device has `VK_EXT_memory_budget`), and an allocation's bytes from `Image::memorySize()` and
  `Buffer::size()`.
- A present mode is a request: `Swapchain::Desc` and `RecreateDesc` name one (`PresentMode`, Mailbox by default), a
  surface without it gets Fifo without an error, and `Swapchain::presentMode()` gives the one in use. Another mode
  takes a new swapchain (`Renderer::setPresentMode`, then `resize`).
- Errors are the rhi `Error` (`{code, debug location}`), built with `makeError`; the modules above
  rhi wrap it in their own `Error`'s `rhi` field.
