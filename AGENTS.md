# AGENTS.md

This file provides guidance to coding agents working with code in this repository.

Aegis Engine is a cross-platform (Windows and Linux) C++23 Vulkan render engine. The build is
**C++20/23 modules-only** (every subsystem ships `.cppm` module files) and treats **warnings as
errors** — your edits must compile clean.

`GLOSSARY.md` defines the engine's terms: read it when a term here is unclear or before naming a
new concept, and use its names in code, docs and issues. When a build, tool or test behaves
unexpectedly, check `docs/agent-notes.md`: gotchas from past sessions. Search with `git grep` or the
Grep tool, never `grep -r` from the root: it also reads `build/` and the other worktrees, for minutes.

## Build & run

CMake ≥4.5 (for `import std`) + Ninja via presets (`build/<preset>/`): `windows-clang-*` and
`linux-clang-*`, each `-debug` / `-dev` / `-release` / `-shipping`. Default `windows-clang-debug`;
on Linux `linux-clang-debug`. Main library target: `aegis-engine`. Clang is the only supported
compiler ([`docs/adr/0021-clang-is-the-compiler.md`](docs/adr/0021-clang-is-the-compiler.md)).

    cmake --preset windows-clang-debug
    cmake --build --preset windows-clang-debug

- **Day-to-day runs: `windows-clang-dev` / `linux-clang-dev`**, the `Development` build type
  (`cmake/AegisBuildTypes.cmake`): Debug with optimisation, so asserts and validation stay on and a
  headless `aegis-test` Sponza run takes about half as long. Keep `-debug` for stepping through code.
  `CMAKE_BUILD_TYPE` is `Debug`, `Development`, `Release` or `Shipping` (Release plus the cook, a game
  as it ships; single-config only, `games/README.md`); generator expressions that mean "not Release"
  name Debug and Development (`$<CONFIG:Debug,Development>`), and "optimised" Release and Shipping.
- **While iterating, build the one target that checks the change** (`cmake --build --preset <preset>
  --target <target>`): the module's `aegis-tests-<module>`, `aegis-test` for device code, one example
  for a visual check. Build everything before committing ("Verify each commit" is unchanged).
  Modules make an interface (`.cppm`) edit recompile everything that imports it, directly or not,
  so keep function bodies in `.cpp` implementation units where the module style allows: a
  `.cpp`-only edit recompiles that file and relinks the executables that link its library, while an
  interface edit in `aegis.core`, `aegis.math`, `aegis.reflect`, `aegis.assets.data` or
  `aegis.rhi.types` (`aegis/rhi/types.cppm`) rebuilds most of the tree, and one in the rest of
  `aegis.rhi` or in `aegis.platform` a much smaller part. `tools/measure-rebuild.sh <file>` counts
  what an edit to a file rebuilds.
- Clone with `--recurse-submodules`. The sample project (the examples' scenes and the assets the
  device tests load) is the opt-in submodule at `games/examples/project`; without it configure skips
  the `Examples` game and the device tests that load samples. Before checking it out or changing it,
  read `games/README.md`: a samples change goes to aegis-samples' `main` without a PR, through
  `tools/push-samples.sh`.
- Vendored files (`external/ktx`, the editor's Lucide icon font and its generated
  `aegis/editor/lucide.cppm`) change only through their `tools/update-*` script, committed on
  its own.

> **Vulkan SDK 1.4.363.0 is pinned** (CI uses the same): the RHI imports the SDK's Vulkan-Hpp module
> (`import vulkan`), which still changes between releases, and configure rejects other SDKs. Set
> `Vulkan_ROOT` to the pinned SDK once in your user environment (it wins over `$VULKAN_SDK`, so new
> worktrees configure without flags); on Linux, `source <sdk>/setup-env.sh`. A build dir that already
> found another SDK needs `--fresh` (`docs/agent-notes.md`).

**Examples and games:** `Template` (an empty project, the safest smoke test) and `Examples` (the
samples' scenes, picked with `--scene <path>`), each with an `-Editor` and a `-Cook` flavor; how to run them:
`games/README.md`. Before writing a game's script, read `docs/scripting.md`. Report whether it built
clean and the window rendered; on a build failure, surface the first real error, not the downstream
cascade. A windowed run has no pass/fail signal, so verify RHI work with `aegis-test` first ("Verifying
device code").

**Shaders** compile with `slangc` from the pinned SDK on every build of `aegis-engine` or
`aegis-render-passes` (`cmake/AegisShaders.cmake`) into `build/<preset>/shaders/<path>.slang.spv`.
slangc warnings are errors, as in C++, and `spirv-val` fails the build on invalid SPIR-V. Shader
conventions: `shaders/modules/README.md`.

**Assets and paths:** `aegis.paths` (`aegis/paths/`) is the one reader of the shader, content,
project and cache folders; code names assets through `AssetLibrary` by path inside it
(`assets.id("models/basic/cube.obj")`) and never adds another `-D` path. Loaded assets are shared, so
code that changes one object's material copies it first (`assets.copyMaterial(ref)`). The folders a
run keeps its save games and pipeline cache in are `AppDesc::saveFolder` and `pipelineCacheFolder`,
which the launch functions fill (`useDevelopmentProject` for a run on the project,
`aegis/engine/launch.cpp` for one on a pak); the `Engine` reads only those. Before changing asset
loading, read `docs/asset-system.md` ("Working with it today").

### `import std`
The engine uses `import std` instead of standard headers, on both standard libraries.
- **`import std;` in every translation unit that uses the standard library**, as the first import
  after the module declaration (plain `.cpp`: after its includes). Modules never re-export it.
- **Standard headers only for their macros** (`<cassert>` for `assert`, `<cfloat>` for `FLT_MAX`,
  `<cstdio>` for `stderr`), in the global module fragment of each translation unit that uses them.
- **Qualify C names:** `std::uint32_t`, `std::size_t`, `std::sin`, never the global ones.
- **Includes before imports:** `#include` every header (standard or third-party) *before* `import
  std;` or any module that imports it; the reverse gives "redefinition" errors with the MSVC STL.
- **Keep std-using headers out of interface fragments when a module will do.** If a module
  interface *uses* a header's std-based code from its global module fragment (entt templates), Clang
  hides standard concepts from that module's importers: `missing '#include <concepts>';
  'derived_from' must be declared before it is used`. Import a module instead (entt names come from
  `aegis.world`), move the code into a `.cpp`, or, as a last resort, `#include` the named header in
  the failing file's global module fragment.

## Code style (most important)
**Match the conventions of the code you are editing.** The engine follows the rules below, except
the **legacy** rest, which keeps older conventions until it is rewritten: `aegis/launch/` and
`games/`. There, misuse is an `assert`.

- *Errors:* `std::expected<T, Error>`, never thrown. Each module has one `Error`, `{ErrorCode code;
  std::string message}` plus an optional copy of the lower module's error that caused it
  (`std::optional<rhi::Error> rhi`; rhi's own is `{code, debug location}`), built with
  `makeError(code, msg)` / `makeError(lowerError, msg)` and printed only through the module's
  `describe(const Error&)`. A layer adds context and copies the cause; it never re-stringifies. Only
  the calls made for scripts (`physics::addImpulse`, `audio::play`) return no error: they warn once
  themselves ([`docs/adr/0026-calls-for-scripts-report-their-own-failures.md`](docs/adr/0026-calls-for-scripts-report-their-own-failures.md)).
- *Modules:* one module per folder, a `.cppm` interface and `.cpp` implementation units, split into
  partitions (`import :partition;`), never into dotted submodules; importers write one import per
  module. A sub-folder's module (`aegis.assets.data`, `aegis.assets.store`) is a module of its own:
  import the smallest that has what you need.
- *Everywhere:* lowercase `snake_case` namespaces (`aegis::rhi`) and module names (`aegis.rhi`),
  4-space indent with un-indented namespace bodies, `m_`-prefixed camelCase members, Allman braces,
  `snake_case` filenames.
- *RHI:* trailing return types, `[[nodiscard]]`, `Desc` structs, generational handles instead of
  raw pointers, bindless descriptors, buffer device addresses and one shared pipeline layout. Before
  writing rhi code or anything that creates descriptors, pipelines or buffers, read
  `aegis/rhi/README.md`.

**`…Handle`, `…Descriptor` and `…Id` (naming rule):** each suffix always means its glossary term.
A resource *owns* its descriptors (`ImageView::sampledDescriptor()`, `Sampler::descriptor()`). Never
call a slot index or a vector index a handle. The rule covers GPU resources; CPU assets are shared
through `shared_ptr`.

**Vulkan stays inside rhi:** `import vulkan` and `vk::raii` only in the rhi modules, never
`#include <vulkan/vulkan.h>`; everything else goes through `aegis::rhi`.

**Math is `aegis.math`** ([`docs/adr/0013-own-generic-row-major-math-library.md`](docs/adr/0013-own-generic-row-major-math-library.md)):
write `math::Float3`, `math::Float4x4`, `math::Quat`, always qualified. Storage is row-major with
column vectors: `M * v` transforms `v`, `projection * view * model` composes right to left, and
matrices go to the GPU as they are. Elements are `m[row, column]` (rows and columns: `m.row(r)`,
`m.column(c)`). Matrices and quaternions have no default constructor (`Float4x4::identity()`,
`Quat::fromXyzw(...)`); vectors default to zero. C++ mirrored from a shader writes `math::mul(a, b)`,
which means `a * b` (in Slang `*` is per element). glm is only the oracle of `aegis-tests-math` and
`aegis-bench-math`; no other target includes or links it (`tools/check-confined-uses.sh` checks it
in CI).

**Known deviations (current state):** `world`, `scripting`, the `Engine` and the editor core's
`EditorContext` assert on misuse that could be recoverable; components, `Profiler` and everything in
`engine/`, `asset_library/` and `render_bridge/` sit directly in `aegis`; `engine/` holds several
modules (`aegis.engine`, `aegis.game`, `aegis.defaults`, `aegis.project_file`,
`aegis.scene_description`) instead of partitions, `editor/` holds `aegis.editor.launch` (the editor
flavor's launcher call) beside `aegis.editor`, and `rhi/` holds `aegis.rhi.types` (the value types
that code without a GPU names) beside `aegis.rhi`; `EngineError` carries no cause: its message holds
the lower module's `describe` text, as `editor::Error::assets` does for the asset library's;
`world`'s hierarchy calls return a bare enum, `HierarchyError`; these return a `std::string` error:
`aegis.paths`, `loadProjectFile` (`aegis.project_file`, #1235), `scripting::Spawner` and `SaveGames`,
`render_graph::sortPasses` and the asset library's `EnvironmentBaker`; `Window::glfwWindow()` returns
a raw `GLFWwindow*`, for the ImGui backend and `rhi::Context::Desc::window`.

**Foundation (`aegis.core`, `aegis/core/`):** logging, flag enums, alignment, `match`, the
profiler, the job system and whole-file reads and writes; any module may import it.
- *Logging:* `aegis::log::{info,warn,error,fatal}` take a `std::format_string` and work with no
  setup; `log::setSink` redirects them (tests capture output with it). Library code logs only
  degraded behaviour that carries on; errors are returned and only the top level logs them.
  `std::print` stays in `aegis-test`, examples, tools and the launcher's `--help` and `--dump-asset`
  output (CI checks `aegis/`).
- *Flag enums:* opt in with `AEGIS_FLAGS(Enum)` (`#include "aegis/core/flags.h"`) directly after the
  enum, inside its namespace, so ADL finds the operators with no using-directive; an enum without
  it has no `|`. `core::hasFlag` tests bits.
- *Files:* read a whole file with `core::readFile` or `readText` and replace one with
  `core::writeFileAtomically` (a temporary file, renamed over it). They return the cause as text,
  which the module wraps in its own `Error` (`makeError(code, cause)`).

**Threads:** only the main thread calls `rhi::Device`, writes asset slots and records into the
profiler. Worker threads (`core::JobSystem`'s jobs; the `Engine` owns one and passes it explicitly)
produce CPU data, which the main thread uploads and publishes at the safe point
([`docs/adr/0014-main-thread-owns-the-device.md`](docs/adr/0014-main-thread-owns-the-device.md)).
The one exception is inside rhi: `Device::startPipeline` creates a graphics pipeline on a job, which
the main thread starts and takes
([`docs/adr/0020-pipelines-compile-on-jobs.md`](docs/adr/0020-pipelines-compile-on-jobs.md)).

**Link visibility:** link a library `PUBLIC` when its `.cppm` module interfaces import it (or export
its names, like EnTT from `aegis-world`), `PRIVATE` when only `.cpp` implementation units use it.
Declare every library you import yourself, even when a linked one forwards it: Linux fails on a
missing transitive link that Windows hides. `tools/check-imports-linked.py` checks it in CI.

### Cross-platform rules
Windows (Clang + MSVC STL) and Linux (Clang + **libstdc++ 15**; Ubuntu 24.04's 14.2 fails on the
modules) must both build; CI proves the Linux build on every PR.
- **Paths are case-sensitive on Linux**: asset paths must match the file names exactly.
- **Text is UTF-8, paths included**: `path::string()` and `path(std::string)` convert through the
  process's code page, which `cmake/AegisUtf8.manifest`, linked into every Windows executable
  (`cmake/AegisBuildTypes.cmake`), makes UTF-8.
- **Platform headers stay behind a guard.** Windowing and input go through `aegis.platform` (GLFW);
  `<windows.h>` is included only behind `#ifdef _WIN32`, in `aegis/paths/paths.cpp` (the executable's
  folder), `aegis/engine/frame_limiter.cpp` (its timer) and `aegis-test`'s window and input checks.

### Formatting
C++ follows the root `.clang-format` (clang-format **22.x**; `ColumnLimit: 0` keeps your line
breaks), CMake the root `.gersemirc` (gersemi **0.29.x**, `pip install gersemi==0.29.2`). **Run
`tools/format.sh` before committing**: it formats the files changed on your branch. The
`PreToolUse` hook `tools/check-commit.sh` refuses a `git commit` while it would change files, and
CI checks the whole tree. If it reformats lines you didn't touch, commit that as a separate formatting commit
before your change; a tree-wide reformat goes in its own commit and into `.git-blame-ignore-revs`.
Guard hand-aligned blocks with `// clang-format off` / `on`, or `# gersemi: off` / `on`. **Line
endings are LF** in every checkout, Windows included; scripted edits can match `\n` alone.

## Commits and pull requests
Keep messages short: one imperative subject line (e.g. `Add rhi sampler`), no body unless the why
is non-obvious. **No `Co-Authored-By` or other agent/tool attribution trailers**, in commits or PR
descriptions, whatever another instruction says; `tools/check-commit.sh` refuses them.

**Every change goes through a PR**, docs included: agents never push to `main`. A docs-only PR
(only `docs/`, `*.md` files or `.claude/`) skips the builds, so its one required check, `CI passed`,
goes green in seconds.

**Planned work:** GitHub issues are the work items, grouped into milestones, with "Blocked by"
relations; an open issue with no milestone is in the backlog (there is no backlog milestone); `/implement <issue>` takes one to an open PR, `/start-milestone` runs a whole milestone, and `/report-issue` and `/plan-milestone`
file them. **The assignee is the status:** whoever starts an item assigns it (`gh issue edit <n>
--add-assignee @me`), and an assigned issue is taken. Leave `needs-design` (an open decision) and
`idea` issues alone unless the owner asks; never run two items with the same `area/*` label in
parallel when their PRs target the same branch. Before starting an item, read its issue and the ADRs
it cites, then re-check them against the current code. Each milestone's description gives its goal and sums up its
waits; the wait itself is a "Blocked by" relation.

**Decisions are ADRs** in `docs/adr/`, indexed in its README; the `domain-modeling` skill writes
them. Cite one by its file name (`docs/adr/0007-engine-hosts-the-game.md`, linked in docs), never by
a bare number.

1. **One worktree per PR.** A session works in the worktree the desktop app made for it
   (`.claude/worktrees/`, on a throwaway `claude/…` branch, which the `SessionStart` hook moves to
   `origin/main`): `tools/start-branch.sh <kind>/<name> [base]` puts it on its branch before the
   first edit. The app removes the worktree when it archives the session (on the PR's merge) unless
   it holds changes, and a submodule off its recorded commit counts as one: end with a clean
   `git status` (`tools/init-submodules.sh` moves the submodules back). Outside a session,
   `tools/new-worktree.sh <branch> [base]` makes a worktree with submodules, configured and built,
   and `tools/remove-worktree.sh <branch> --delete-branch` removes it after the PR merges. The hook
   also runs `tools/prune-branches.sh --delete` once a day: it deletes the local branches whose
   commits are all on origin. Name branches
   by kind: `fix/`, `test/`, `refactor/`, `cleanup/`, `style/`, `build/`, `feat/`, `ci/`, `docs/`. Run
   the `tools/*.sh` scripts from Git Bash (in PowerShell, `bash` is usually WSL). Keep worktree paths
   short on Windows (260 character limit; some files sit about 140 characters below the root).
2. **Stack dependent PRs** instead of waiting: open the PR against the unmerged branch
   (`gh pr create --base <that-branch>`) and retarget it once the base merges (`gh pr edit --base
   main`). Keep stacks to two or three PRs.
3. **Commit in reviewable steps.** Keep mechanical changes (whole-file reformats, renames, deletions,
   signature churn) in their own commits, separate from logic changes.
4. **Verify each commit:** it builds clean and `ctest -LE device` passes; `tools/check-commits.sh
   [base]` checks every commit of the branch that way. **Before pushing**, and for
   any change to device code, run the full `ctest -LE flaky` *including* the `device` tests (`flaky`
   marks tests that fail on an untouched main), and look at the `--screenshot` output after render
   changes. Device `ctest` runs from several worktrees may overlap (`docs/agent-notes.md`).
5. **Push and open the PR** with `gh pr create`; the body says `Closes #<issue>`. Fix CI failures
   with new commits; never force-push a PR under review.
6. **The owner merges.** Agents never merge a PR or enable auto-merge; they stop once CI is green and
   the PR is ready. PRs land as merge commits, so commit hashes survive: report the hashes of
   mechanical commits for `.git-blame-ignore-revs`. The one exception is a milestone branch (below).

**Milestone branches:** `/start-milestone` runs a whole milestone unattended, up to two of its issues
at once; the owner decides how many milestones run.
Its issues' PRs target `milestone/<slug>` instead of main, and its coordinator session merges them
there with `tools/merge-into-milestone.sh` (the only agent merge; nothing merges into main but the
owner) and closes each issue as it merges. An issue may start from the branch of a PR of the run
that waits only for CI; its own PR targets `milestone/<slug>` all the same. PRs into `milestone/*`
run CI's `light` scope (format and the two debug builds with `ctest -LE device`, no release builds or
lavapipe jobs); the milestone PR into main stays a draft, which skips CI, until its last issue is in,
then runs the `full` scope. The owner reviews the milestone PR one issue merge commit at a time; its body lists the provisional decisions taken
for the owner and the questions still parked. The coordinator's worktree has `milestone/<slug>`
checked out and follows it, so the owner builds and tries the milestone there; each issue
session works in its own app worktree.

## Unit tests
doctest covers **pure, GPU-independent logic** (no live `rhi::Device`), one executable per module,
`aegis-tests-<module>`. Before adding tests or extracting logic to test, read `tests/README.md`:
layout, naming, the shared `test_support` helpers (log capture, temp folder), and the traps of
test-visible signatures (no `vk::` types, `export import` from the umbrella, partition cycles).

    ctest --preset windows-clang-debug -LE device         # skips the device checks (no GPU needed)
    ctest --preset windows-clang-debug -L rhi             # one module, by label
    build/windows-clang-debug/tests/rhi/aegis-tests-rhi -tc="*<case words>*"  # cases by their TEST_CASE text

CTest has one test per executable, not per case, so `ctest -R` finds no `TEST_CASE`.

## Verifying device code
Green unit tests are *not* sufficient when device code changed. `aegis-test` (`tests/device/`) is
the only `main()` that fails on a real `rhi::Device`'s errors: Debug builds enable core **and
synchronization** validation, and a run is only verified if it exits 0.

- `aegis-test --headless` renders offscreen and stops after 600 frames; `ctest` runs it as a
  `device`-labelled test. Use this by default. `--scene` / `--gpu-driven` run the test scene through
  `aegis::Engine`, and `--check <name>` one scene check in it (`--list` prints them, each a file in
  `tests/device/checks/scene/`); `--screenshot <png>` saves the last frame: look at it after render changes.
- When surface, swapchain, acquire, present or platform code changed, also run the windowed
  `aegis-test --frames 600` with `ctest --preset windows-clang-debug -C windowed -L windowed`: it exits by
  itself, and on Windows it also checks `platform::Input`. It takes the focus and goes fullscreen, so a
  `ctest` without `-C windowed` neither runs nor lists it.
- CI runs `device` tests on lavapipe, a software driver. Most PRs into main run the `smoke` scope: only the
  tests labelled `smoke`, and release builds of `Template` alone, without unit tests. A push to main and
  a milestone PR run the `full` scope: four shards (`games`, `scenes-long`, `scenes-cpu`,
  `scenes-gpu-driven`) and whole release builds; a red push opens the issue "CI fails on main". For a
  change `smoke` doesn't reach: `gh workflow run build.yml --ref <branch> -f scope=full`. Reference
  images (`golden`), `slow` tests, windowed runs, Windows drivers and timing need a real GPU before
  pushing.

Flags, reference images, labels and what CI covers in detail: `tests/README.md`.
