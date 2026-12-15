# Games

The examples are two games built by `aegis_add_game` (`cmake/AegisGame.cmake`, whose header lists the
targets and the headless `device`/`editor` tests it adds), each in `games/<lowercased-name>` with a
runtime and an `-Editor` flavor:

- `Template`: a project with no content of its own, the safest smoke test. Its scene holds the
  default camera, lights and sky (`addDefaults`) and the engine content's cube at the origin, so a
  headless screenshot shows whether the scene renders. Its smoke test and its editor's `-default`
  variant are compared with reference images (`tests/README.md`, "Reference images").
- `Examples`: its project is the samples submodule (`games/examples/project/`), and its examples are
  that project's scene files, picked with `--scene <path>` relative to its `content/` (default
  `scenes/simple.scene`, the simplest).

```
cmake --build --preset windows-clang-debug --target Examples
build\windows-clang-debug\games\examples\Examples.exe --scene scenes/sponza.scene
```

A game's sources import only `aegis.game`: its game context (`GameContext`), the game module
(`GameModule`), and the world, scripts, assets and UI. It names neither the device nor the frame
graph, so an edit to the render modules rebuilds no game. A game that wants its own passes imports
`aegis.engine` in one file and sets them from `onStartup` (`Engine::setGraphBuild`, see `GameContext`).

A headless run (`--headless`) waits for its startup scene's assets before its first frame
(`AppDesc::waitForStartupAssets`), so its frames show the whole scene from the first one and repeat
from run to run; a windowed run draws while they arrive.

A windowed run has no pass/fail signal (validation errors only go to stderr), so verify RHI work with
`aegis-test` first (`tests/README.md`). `tools/capture-window.ps1` saves a windowed run as a PNG and
reports stderr's `[error]` lines.

## The samples submodule

The sample project (the examples' scenes and the assets the device tests load) is the opt-in
submodule `samples`, checked out at the `Examples` game's project folder:

```
git submodule update --init --checkout games/examples/project
```

Without it, configure skips the `Examples` game and the device tests that load samples, and `ctest`
runs `aegis-test` with `--no-samples`.

aegis-samples is asset storage, split off only to keep the heavy assets out of the engine
repository's GitHub storage, so a samples change takes no PR: commit it on top of its `origin/main`
and push it straight to `main`, then bump the `samples` pointer to that commit in the engine PR. The
pinned commit is then already on `origin/main`, where a PR branch's commit may never land. A new
source file in the samples gets a `.meta` sidecar: commit it there.
