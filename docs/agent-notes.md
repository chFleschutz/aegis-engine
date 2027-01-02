# Agent notes: gotchas

Gotchas from past sessions, to read when a build, tool or test behaves unexpectedly. They add to
`AGENTS.md` and don't repeat it.

## Tooling on this machine

- **Third-party sources are vendored in `external/<name>`** (Jolt at `external/jolt/Jolt/`). Check a
  library's behaviour there, for its pinned version, rather than from memory; a `find` over `build/`
  or `/` takes minutes.
- **PowerShell is 5.1, so there is no `&&`.** Use the Bash tool for git, grep, sed and python. Keep
  PowerShell for Windows-specific work: window capture and long-path deletes.
- **Long paths:** `git worktree remove` on a worktree under the scratchpad fails with "Filename too
  long". Use `Remove-Item -LiteralPath "\\?\C:\..." -Recurse -Force`, then `git worktree prune`.
- **`--recursive` leaves the samples out.** `.gitmodules` sets the samples to `update = none`, so
  `git submodule update --init --recursive` (and a plain `git worktree add`, which checks out no
  submodule) gives a tree whose configure skips Examples and the sample device tests with one status
  line, and a green `ctest` that ran neither. Make worktrees with `tools/new-worktree.sh`, or run
  `tools/init-submodules.sh` in one (M39's final check built and tested twice over this).
- **The build needs Vulkan SDK 1.4.363.0.** `-DVulkan_ROOT=...` alone doesn't switch a configured
  build dir: the headers path and `SLANGC_EXE` stay cached. Use `--fresh`. A shell started before an
  SDK install keeps the old `VULKAN_SDK`; configure then fails with "Could NOT find Vulkan". Pass
  `-DVulkan_ROOT=` or export `VULKAN_SDK` explicitly. A configure that failed the SDK check can make
  the next `--fresh` fail once in compiler detection ("CMAKE_C_COMPILER not set"); run it again.
- **Hooks, skills and `.claude/settings.json` come from the main checkout,** also in a desktop session
  that works in a worktree: a change to them on a branch does nothing until the main checkout has it.
  `tools/session-start.sh` moves a clean main checkout to `origin/main` at every session start.
- **Python scripts write CRLF on Windows.** `Path.write_text` and `open(..., "w")` translate `\n`,
  so a scripted edit turns the whole file CRLF. Write with `write_bytes(text.encode())` or
  `newline="\n"`.
- **clangd needs `--experimental-modules-support`.** The root `.clangd` points clangd at
  `build/windows-clang-debug`'s compile commands but strips the build's `-fmodule-file` and
  `-fmodule-output` flags, so clangd builds its own BMIs (the first file takes 40–90 s). A clangd
  that loads the build's BMIs keeps them mapped, and on Windows the next build then fails with "a
  file with a user-mapped section open" until that clangd exits. Without the flag, each module unit
  shows one `module '…' not found`: noise. The Claude Code clangd plugin starts clangd without it,
  and doesn't map `.cppm`, so interface units get no diagnostics there;
  `clangd --experimental-modules-support --check=<file>` parses one by hand (its error count includes
  failed refactoring self-tests, `tweak: … FAIL`; only lines like `[unknown_typename] Line 1: …`
  are diagnostics).
- **clangd on Linux:** `.clangd` names the Windows preset and can't tell the OS apart (`If:` matches
  paths only), and it beats `--compile-commands-dir`. Set `CompileFlags: CompilationDatabase:
  <absolute path>/build/linux-clang-debug` in `~/.config/clangd/config.yaml`, which wins over
  `.clangd` (not tried yet).
- **`git show origin/<branch>:.claude/...` needs `MSYS2_ARG_CONV_EXCL=origin/`.** Git Bash takes a
  revision with a slash, followed by a path that starts with a dot, for a list of Unix paths and hands git
  `origin\main;.claude\...` ("ambiguous argument"). `.claude/settings.json` sets the variable for
  Claude Code's shells; for another revision with a slash, put `MSYS_NO_PATHCONV=1` before the command.
- **A `cd` in a Bash call carries into the next call.** Later commands then run in that folder; use
  `git -C <dir>` or absolute paths instead.

## Build

- **About 60 `-Winclude-angled-in-module-purview` warnings on a fresh build are expected.** They
  appear under "Diagnostics while scanning dependencies" for `std.ixx` and `vulkan.cppm`, come from
  the dependency scan (which ignores the flags that silence them) and don't fail the build. Twice as
  many mean a target has another C++ standard, so CMake builds a second std module for it.
- **Touching a `.cppm` interface recompiles every importer**, even if you only changed a comment
  (`rhi/device.cppm`, dev, 2026-12-09: 253 objects, about 70 s). Put changes in the `.cpp` where you
  can, and batch interface edits before building. `tools/measure-rebuild.sh <file>` counts what an
  edit rebuilds, per target.
- **Why a touch still cascades (#698, Clang 22.1.8, CMake 4.5):** CMake gives BMI compiles `restat`,
  but Clang rewrites the BMI, and its mtime, on every compile. The bytes are the same after a touch
  (no timestamps or paths in it; Clang 22 writes reduced BMIs by default), so a compiler launcher
  that keeps an unchanged BMI cut that touch to 1 object and 5 s. It was dropped: it relies on a
  repeated `-fmodule-output=` overriding the `.modmap`'s (undocumented), adds a CMake start to every
  compile (+5% on a clean build, CI's bottleneck), and saves nothing on a real edit. Any other edit
  changes the BMI: a function body (its ODR hash stays in the reduced BMI), moved lines, a new
  declaration. That cascades: a BMI that names a changed module's declarations changes with it,
  and one that re-exports it changes its 20-byte signature, so a new `rhi::Device` member changes
  `aegis.engine.pcm`. Only an importer whose interface uses none of its names keeps its bytes, which is
  why `aegis.game` imports no render module and doesn't re-export `aegis.engine` (#699): games and the
  launcher import only it, and keep their objects after an rhi edit.
- **Test configure with `--fresh` after CMake changes.** A warm cache hides ordering bugs: `slangc` was
  looked up after the subdirectory that used it, and only a fresh configure showed it.
- **Release builds are a separate check.** `assert` compiles to nothing there, so code that only
  uses a variable in an assert can break the release build or change behaviour.
- **Grep build output for `error:`, not `error`.** File names such as `error.cppm` match the bare
  word, so a clean build reads as failed; `error:|warning:|FAILED:` matches only diagnostics.
- **Clang crashes on a file you didn't touch: build again first.** With builds running in several
  worktrees, one stopped with `LLVM ERROR: out of memory`, and one with "clang frontend command failed
  due to signal" on `asset_library.cppm`, which compiled on the retry (both 2026-12-30). A crash that
  comes back on the same file is a real one.
- **A background build that exits 0 is not proof.** Check that the artifact exists: one background
  build reported success, but its executables were never linked.
- **Don't background builds with `( … ) &` in Bash.** The subshell is killed when the call returns. Use
  the tool's `run_in_background` instead.
- **gersemi joins an argument list onto one line when it fits,** so a comment trailing the list's last
  item ends up describing the whole line: put a comment that names one argument on its own line
  above it.
- **A new CMake function with keyword arguments** formats by them only if `.gersemirc`'s `definitions`
  lists its file (`cmake/` is listed whole); otherwise gersemi warns about an unknown command.

## C++ and modules

- **doctest with `-Werror`:** `CHECK(view == "literal")` does not compile for `std::string_view`.
  Compare against `std::string_view{ "literal" }`.
- **Don't capture `this` in callbacks stored in the frame graph** if the object moves afterwards:
  the callback then dangles and segfaults. Capture pointers to heap-owned members instead. The
  `Engine` itself can't move (`Engine::create()` returns a `unique_ptr`), so its callbacks capture
  `this`.
- **`Engine` member order is destruction order.** Everything owning GPU resources must be destroyed
  before the device. Construct `platform::Input` before `ImGui_ImplGlfw_InitForVulkan`, so that
  ImGui's GLFW callbacks forward to it. The same holds inside its parts: `WorldHost`
  (`aegis/engine/world_host.cppm`) declares the worlds last, so they go before what their registries
  point at.
- **A class declared in one module and defined in another is `extern "C++"` in both.** That is how
  `aegis.assets.data` (`:asset_types`) names `StaticMesh`, `Material`, `Texture` and `Environment`
  for code without a GPU. Their member functions defined out of line in `module aegis.assets;` units
  need an `extern "C++" { }` block too, or Clang fails with "declaration of 'f' in module aegis.assets
  follows declaration in the global module". Keep free functions outside the block: those are
  attached to `aegis.assets`.
- **A partition interface that imports both `aegis.world` and `aegis.reflect` can break `std` for
  the module's importers** (Clang 22): `std::string == std::string_view` and `std::ranges::find` of a
  string member by a view stop compiling in units that import the module, while the partition itself
  compiles. Import order doesn't help. Put the part that needs `aegis.world` in a partition of its own
  without `aegis.reflect` (`aegis.animation`'s `:skinned_mesh_renderer`, #734).
- **Two `std::make_shared<assets::Skeleton>` call sites in one unit can fail on Linux only** (Clang
  22, libstdc++ 15): "definition with same mangled name '_ZSt11make_shared…Skeleton…'". It needs
  `aegis.world` loaded (its EnTT headers declare `std` again in its global module fragment; any
  `aegis.test` unit loads it through `aegis.engine`) and is latent on main: an unrelated module change
  makes it show. Give the unit one call site (a helper, as `tests/device/checks/skinning.cpp` does).
- **The facade's "log, assert, return `T{}`" helper needs a default-constructible `T`.**
  `render_passes::Ibl` isn't one, so it is created explicitly.

## Vulkan, ImGui and shaders

- **ImGui is built with `IMGUI_IMPL_VULKAN_NO_PROTOTYPES`.** Call `ImGui_ImplVulkan_LoadFunctions`
  before `ImGui_ImplVulkan_Init`. With prototypes, ImGui's calls went to another loader's global
  function pointers, and Simple-Scene crashed with a DEP violation.
- **`ImGui_ImplVulkan_LoadFunctions` fails if any loaded pointer is null.** A headless instance has
  no surface or swapchain functions, so `UiPass` gives those a non-null stub that aborts.
- **Keep the task shader in its own Slang file.** If the mesh and task stages share one module, the
  mesh stage also declares the task stage's `DrawIndex`, and validation rejects it.
- **Upload matrices as they are.** `aegis.math` and every shader store matrices row-major, so a
  `math::Float4x4` goes into a GPU struct unchanged (`math::Float3x4{ model }` keeps the top three
  rows); a transpose on the way up is a bug. Every shader uses scalar layout, so C++ structs match
  the Slang ones member for member (`shaders/modules/README.md`).
- **glm habits don't compile on `aegis.math`, on purpose.** `m[c][r]` is `m[r, c]` (row first),
  `mat4{ 1.0f }` is `Float4x4::identity()`, `quat{ w, x, y, z }` is `Quat::fromXyzw(x, y, z, w)`, and
  `v * M` doesn't exist. Column-major interop converts at the boundary: ImGuizmo gets
  `std::bit_cast<std::array<float, 16>>(math::transpose(m))` and the result comes back the same way
  (`aegis/editor/viewport.cpp`).
- **A failed Vulkan-Hpp call asserts in a debug build; it doesn't return the error.** With
  `VULKAN_HPP_NO_EXCEPTIONS`, `resultCheck` runs `VULKAN_HPP_ASSERT_ON_RESULT` (`assert`) before the
  `std::expected` is built, so a `has_value()` fallback only runs in Release. A failure that is expected
  goes through the dispatcher: `Device::createPipelineCache` (`aegis/rhi/device.cpp`) does, because
  NVIDIA rejects corrupt cache data whose header matched. The exception is an out-of-date swapchain:
  `VULKAN_HPP_HANDLE_ERROR_OUT_OF_DATE_AS_SUCCESS` (`aegis/rhi/CMakeLists.txt`) makes
  `acquireNextImage` and `presentKHR` return `eErrorOutOfDateKHR`.

## Verifying

- **Windowed runs: `tools/capture-window.ps1`.** It starts the exe (or attaches to a running one with
  `-Name`), captures the window with `PrintWindow(hwnd, hdc, 3)` (`PW_RENDERFULLCONTENT` is required,
  because a plain capture of a Vulkan window comes out black), closes it with `CloseMainWindow` and
  lists stderr's `[error]` lines. Call it in-process (`& ./tools/capture-window.ps1`): `powershell
  -File` joins `-Arguments` into one string. A planted file can stage what needs clicks: a copy of a
  scene in `<project>/.aegis/editor/autosave/<scene ID>.scene`, newer than the scene, shows the
  recovery bar. A component no sample scene has (the Inspector showing it, say) gets an untracked copy
  of a scene in `games/examples/project/content/scenes/` with the component added to an entity, run
  with `--scene` and `--editor-select <name>`, deleted afterwards. What only clicks reach (a toggle, a
  scrolled panel) takes computer use: `request_access` names a built exe by its file name
  (`Examples-Editor.exe`).
- **Frame timings: `--frame-times <csv>`, `tools/fly-camera.ps1`, `tools/frame-times.py`.** Any
  engine run, windowed or headless, writes one row per frame with the time of each phase of
  `Engine::run` (the columns: `FrameTimer`, `aegis/engine/frame_timer.cppm`; `assets_us` holds the
  uploads, `limit_us` the wait of `--frame-limit`, which is no work) and four counters: `wait_us` (the part of `render_us` that waited for the GPU or the
  display), `upload_bytes`, `job_us` (the time in jobs, over all threads) and `loading` (the assets
  still loading). A game's windowed runtime starts with vsync on (the player's settings), so time it with
  `--present-mode mailbox --frame-limit 0`; the editor needs neither. The fly script starts or attaches to an editor,
  flies its camera with posted messages and closes it. Posted mouse moves don't turn the camera, since
  GLFW follows each with a mouse-leave while the real cursor is off the window, so `-TakeMouse` keeps
  the window on top and rests the cursor over it. The Python script prints the median, the maximum,
  the frames over 4× the median and each slow frame's phase, and the loading and the settled frames
  apart.
- **Frame timings need a control run.** Windowed runs on the owner's desktop pick up spikes from
  other apps: in #560 a fly-through had 67 frames over 4× the median, only 2 of them on the cost being
  measured; a control run with that cost switched off had 70, and a rerun had none. Log the suspected
  cost per frame next to the frame interval, and before reporting a miss, make a control run and a
  rerun. Instrumentation finer than the phases writes to a fixed path: `std::getenv` is deprecated on
  Windows and fails the build under `-Werror`.
- **Time loading frames in `windows-clang-release`.** Debug and Development link the debug C runtime,
  whose heap has one lock for the whole process and fills each block while holding it: the main thread's
  small allocations wait while the job workers allocate texture-sized buffers. The 33 ms bar for a loading
  frame applies to Release (#999); Development's loading frames are several times slower.
- **`std::this_thread::sleep_for` and `sleep_until` wake up 8 to 16 ms late on Windows**, at the next tick of the
  15.6 ms system timer (measured for #1057). Code that waits for a point in time to the millisecond sleeps on a
  high-resolution waitable timer, as `FrameLimiter` does (`aegis/engine/frame_limiter.cpp`).
- **Importer changes need a fresh import cache between runs.** A cache key holds the importer's version,
  not its code: after one device run of an importer change, every later run on that branch reads the
  meshes the first run cached, even after a fix or a plant. Run device tests of importer work with
  `AEGIS_CACHE_DIR` pointing at a new empty folder each time, or delete both `build/<preset>/.aegis` and
  the game project's own `<project>/.aegis` (the samples': `games/examples/project/.aegis`). In #19
  this made a fixed change still fail its reference images and an experiment look like a failure.
- **Device test runs from two worktrees may overlap.** On the owner's PC (RTX 4070, 2026-12-14) two
  full device suites at once, three rounds, gave the same results as each alone: the same failures and
  golden pixel counts, no device loss or validation error, and the same wall time (~170 s): the
  suite's time is mostly not GPU work. What one run can still do to another: a GPU hang resets the
  adapter, so a device-lost failure while another worktree runs device tests may be that run's;
  rerun it alone. The windowed `aegis-test`'s input check posts messages to its own window, but GLFW
  releases held keys when the window loses focus, so a window opening during the check (another
  windowed run's) can fail it; rerun it.
- **Look at the screenshot after any render change.** Exit 0 with an empty stderr does not catch
  wrong output.
- **Check post-compaction summaries against the code.** After a context compaction, the summary
  claimed the GPU-driven instance limits had been raised, but the code was unchanged. Verify claims
  before writing them into docs.

## Open idea

- **Finish converting `scripting` and `world`.** Both are partitions and in the new style; what
  remains is `assert` → `std::expected` where misuse is recoverable, best done as part of their
  redesign.
