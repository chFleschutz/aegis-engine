# Games

The examples are two games built by `aegis_add_game` (`cmake/AegisGame.cmake`, whose header lists the
targets and the headless `device`/`editor` tests it adds), each in `games/<lowercased-name>` with a
runtime and an `-Editor` flavor:

- `Template`: an empty project, the safest smoke test.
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

A windowed run has no pass/fail signal (validation errors only go to stderr), so verify RHI work with
`aegis-test` first (`tests/README.md`). `tools/capture-window.ps1` saves a windowed run as a PNG and
reports stderr's `[error]` lines.

## Shipping builds

The presets `windows-clang-shipping` and `linux-clang-shipping` build the `Shipping` type
(`cmake/AegisBuildTypes.cmake`): Release's flags, so no validation layers, plus `AEGIS_SHIPPING`. In
it the runtime `<Name>` is the game as it ships: it runs on `<Name>.pak` beside it, which the target
`<Name>-cook` writes with `<Name>-Editor --cook` before every build of `<Name>`, and links no importer
(the configure fails if anything pulls a decoder into it). It has no project folder (`--project` and
`--dump-asset` are refused), falls back to no folder of the build or source tree, and opens no
console on Windows: it keeps its save games, log and pipeline cache in the user's folders instead
(`docs/asset-system.md`, "Project layout"). Its shaders come from `shaders/` beside it or
`AEGIS_SHADER_DIR`; the install (#751) lays the folder out. `<Name>-Editor` and `aegis-test` build
too and still link the importers, since the cook runs the editor on the project; they keep no
pipeline cache and save no games. Release still runs on loose content, so release builds are tested
without a cook.

```
cmake --preset windows-clang-shipping
cmake --build --preset windows-clang-shipping --target Examples
set AEGIS_SHADER_DIR=%CD%\build\windows-clang-shipping\shaders
build\windows-clang-shipping\games\examples\Examples.exe --scene scenes/gameplay.scene
```

`ctest --preset windows-clang-shipping` hands the tests the build and source folders through the
environment (the test preset's `environment`), since a Shipping build has none compiled in, and
points the user folders (`APPDATA` and `LOCALAPPDATA`, or `XDG_*_HOME`) at `build/<preset>/user/`, so
the games it runs write nothing into your account. Shipping
is single-config only: a multi-config generator offers Debug, Development and Release.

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
