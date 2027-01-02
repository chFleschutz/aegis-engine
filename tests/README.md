# Tests

Unit tests for **pure, GPU-independent logic** in any module (`rhi`, `assets`, `render_graph`, `render_passes`, `math`, `platform`,
`world`). Scope is intentionally narrow: logic that survives the migration. Device-level integration
stays in the harness (`device/`), which CTest also runs headless as `device`-labelled tests.

## Quick start

```
cmake --build --preset windows-clang-debug   # builds all aegis-tests-* targets
ctest --preset windows-clang-debug           # runs every unit test executable, plus the device checks
ctest --preset windows-clang-debug -LE device # everything that needs no GPU
```

Iterating on one module:

```
cmake --build --preset windows-clang-debug --target aegis-tests-rhi
ctest --preset windows-clang-debug -L rhi
```

CTest has one test per executable, `aegis-tests-<module>`, labelled `<module>`; it does not know the cases, so
`ctest -R` finds none by its name. To run single cases, run the executable with doctest's filters:

```
build/windows-clang-debug/tests/rhi/aegis-tests-rhi -tc="*hands out sequential*"  # by TEST_CASE text
build/windows-clang-debug/tests/rhi/aegis-tests-rhi -ts="rhi::FreeList"           # by TEST_SUITE
build/windows-clang-debug/tests/rhi/aegis-tests-rhi -d                            # each case's time
```

A filter takes `*` wildcards and splits on commas (write `\,` for one in a name). One that matches no case fails
the run (`test_main.cpp`). The cases of an executable share a process: one that changes global state (the log's
sink, the default font) restores it. A case that crashes or hangs ends its executable's run, so the
cases after it don't run; a crash's report names its case, and `-d` prints each case as it ends, which
shows where a hang is.

The test presets run 8 tests in parallel (`execution.jobs` in `CMakePresets.json`; `-j <n>` overrides
it). All unit tests take about 12 s on the dev machine, as long as the slowest executable (`asset_library`). The
device tests share a `gpu` resource lock, so they never overlap each other within one run.

### Device-level check

Unit tests are not sufficient when a change touches live device code:

```
cmake --build --preset windows-clang-debug --target aegis-test
build\windows-clang-debug\tests\device\aegis-test.exe --headless       # offscreen, 600 frames
build\windows-clang-debug\tests\device\aegis-test.exe --frames 600     # windowed, exits by itself
ctest --preset windows-clang-debug -C windowed -L windowed             # the same windowed run as a CTest test
build\windows-clang-debug\tests\device\aegis-test.exe --headless --scene --gpu-driven --screenshot frame.png
build\windows-clang-debug\tests\device\aegis-test.exe --list         # the scene checks
build\windows-clang-debug\tests\device\aegis-test.exe --headless --check culling
```

These are Windows paths and the `windows-clang-debug` preset; on Linux use `linux-clang-debug` and
`build/linux-clang-debug/tests/device/aegis-test`.

`device/` (`aegis-test`) is the only `main()` that checks a real `rhi::Device` for failures —
the `games/` targets run the same stack, but open a window and nothing fails them on an RHI
regression. Debug builds enable core and synchronization validation; the harness exits non-zero on
a failed check or any validation error of severity *error* (messages go to stderr; warnings print
but don't fail, and the count is process-wide). A run is verified only if it exits 0.
`--headless` renders offscreen (no window, surface or swapchain) and stops after 600 frames or
`--frames <n>`; CTest runs this form, with the label `device`.

One option picks what a run does:
- none: the triangle and the checks of the RHI, the frame graph and the passes, on a device of their own,
- `--scene`: a scene of the sample project through the app's `aegis::Engine`, the test scene (`scenes/tests/aegis_test.scene`)
  or the one of `--scene-file <path>`, on the CPU-driven geometry path or with `--gpu-driven` on the GPU-driven one,
- `--check <name>`: that run with one scene check in it. `aegis-test --list` prints them,
- a check with a shell or a device of its own, such as `--gameplay` or `--canvas`: `device/test.cppm` says what each does.

**A run takes at most one of these**, and only the options it needs or takes: any other is a usage error that names the runs
it goes with. A wrong command line prints every run with its options (the table `runs` in `device/main.cpp`).

The windowed run is the only check of surface, swapchain and present, so run it when those change:
`ctest --preset windows-clang-debug -C windowed -L windowed` runs it as `aegis-test-windowed`. It opens a window, takes the
focus and goes fullscreen, so the test belongs to the CTest configuration `windowed`, and a `ctest` without `-C windowed`
neither runs nor lists it. It also checks
`platform::Input` with synthetic key, character and mouse messages, on Windows only (other platforms skip that check). With
`--frames <n>` (6 or more) it spends the middle third of its frames in fullscreen (`platform::Window::setMode`) and fails
unless the window has the monitor's size there and its first size at the end. The same run asks its renderer for each present
mode in turn (`renderer::Renderer::setPresentMode`) and fails unless it uses that one or, on a surface without it, Fifo.
A run of at least 552 frames also resizes its window at the start, between the loop's size check and the frame, so a frame
meets a swapchain that no longer fits, and back the same way. It fails unless the renderer follows to each size.
After its last frame the run destroys the renderer and fails if a swapchain image view it drew to is still alive.

**Writing a check.** One that looks at a scene is a *scene check*: a class and its registration, in a file of its own,
`device/checks/scene/<name>.cpp`, and that file's line in the sources of `device/CMakeLists.txt`. Nothing else names it.

```cpp
module aegis.test;
// its imports, import std first

namespace aegis::test
{
namespace
{
// What it adds to the scene and what the last frame must then show
class SignpostCheck final : public SceneCheck
{
public:
    // The first frame is 0; from the second on the camera and the scene have their global transforms
    auto beforeUpdate(FrameContext& context, std::uint32_t frame) -> std::expected<void, std::string> override
    {
        return frame == 1 ? addSignpost(context) : std::expected<void, std::string>{};
    }

    // The last frame's pixels, RGBA8
    auto verify(std::span<const std::byte> pixels, rhi::Extent2D extent) -> std::expected<void, std::string> override;
};

const RegisterSceneCheck<SignpostCheck> registered{ {
    .name = "signpost",
    .summary = "a signpost turns to the camera",
    .reference = "signpost.png",
} };
}
}
```

`SceneCheck` (`device/scene_check.cppm`) has a hook for each point of a run, from `onStartup` to `afterRun`; a check
overrides those it needs, and an error one returns fails the run. `SceneCheckInfo` beside it is what the registration
says: the frames (30 unless the check or its picture needs more, as they take most of a run's time on lavapipe), a
reference image, one geometry path instead of both, CTest labels, another scene than the test scene. What several checks
share is in `device/checks/scene/helpers.cpp`, declared in `helpers.cppm`. Build it, then run it:

```
cmake --build --preset windows-clang-debug --target aegis-test
ctest --preset windows-clang-debug -R "^aegis-test-signpost"
```

The build registers the tests: linking `aegis-test` writes them into a file CTest includes, `aegis-test-<name>` and
`aegis-test-<name>-gpu-driven`. A build folder that never linked it has one test in their place,
`aegis-test-checks_NOT_BUILT`, which fails. `aegis-test --list` prints the checks, and `aegis-test --headless --check
<name> [--gpu-driven] [--frames <n>] [--screenshot <png>]` runs one by hand. Two things checked together are a check that
says so.

A new check must be seen failing once: break what it looks at, and run it. One whose `verify` never runs passes.

A check of the RHI or a pass, without the engine, is a `Harness::verify…` member in `device/checks/<topic>.cpp`, declared
in `test.cppm` and called from `Harness::create` (`harness.cpp`); the ones called before its
samples gate also run in CI's `--no-samples` mode. The harness has `submitAndWait` (record, submit,
wait), `flushAndWait` (queued uploads), `halfToFloat` and `readRgba16f` (`checks/ibl.cpp`). The
engine's own `content/` needs no samples: `paths::content() / "cube.obj"` loads with `loadModel`
(`loaders.cpp`: `assets::prepareModel`, then `assets::Loader::upload`) and the `DefaultAssets` of
`createDefaultAssets` (same file: built from `loadEngineTemplates`, `aegis.asset_library.gpu`, given
an `assets::ProjectStore` of the content folder; as `checks/assets.cpp` does with a samples model).
Text is measured in the UI's default
font, which the engine gives at startup: a test executable without an engine links
`aegis-test-default-font` (`tests/default_font.cpp`), which gives the content's Inter before `main`. A graph texture reads back through a pass that references it with
`access::transferSrc` and copies it out (`ExportPass` in `checks/graph.cpp`). Compare floats with a
helper that fails on non-finite values: NaN compares false against any tolerance, so a check of NaNs
passes. The world is z-up, so a camera looking along z needs an up of its own
(`math::viewMatrix(location, forward, up)`; the overload without one asserts).

### Editor scripts

`aegis-test --headless --editor` (`aegis-test-editor`) plays the editor as a user does: each *editor script* of
`device/checks/editor/scripts.cpp` clicks, drags and types on an `EditorShell` of its own, over a temporary project of a
few fixture files, and checks the world, the undo history and the saved files after it. It needs no sample project.
**A new panel or command comes with a script**: a function that returns its steps, and its call in `editorScripts` at the
end of the file.

```cpp
// Types a number into the Inspector, and undoes it.
auto editInInspector() -> EditorScript
{
    EditorScript script{ "edit-in-inspector" };
    script.click("Hierarchy/Cube")
        .doubleClick("Inspector/Location/X")
        .type("5")
        .press(ImGuiKey_Enter)
        .expect("the cube is at the location typed", [](auto& editor) { return cubeLocation(editor) == math::Float3{ 5.0f, 0.0f, 0.0f }; })
        .press(ImGuiMod_Ctrl | ImGuiKey_Z)
        .expect("undo puts the cube back", [](auto& editor) { return cubeLocation(editor) == math::Float3{ 0.0f }; });
    return script;
}
```

- **The steps** are `click`, `doubleClick`, `drag(from, to)`, `hold(from, to)`, `holdAt(what, where, by)`, `release()`,
  `press(chord)`, `type(text)`, `act(what, action)` and `expect(what, predicate)` (`EditorScript`, `device/checks/editor/driver.cppm`). Each waits for what
  it needs: its item in view with the mouse over it, a text field with the keyboard, its predicate true. Once it has waited
  both 60 frames and five seconds, it fails the script with its number, what it waited for and, when it names an item, the
  items that window has. So a script never counts frames.
- **`hold` is a drag that keeps the button down** until `release`, which lets it go where the mouse is: with `press`, `act`
  and `expect` between the two, something happens during the drag.
- **`holdAt` holds what is no ImGui item**, the viewport's gizmo: it presses the mouse on the point `where` gives from the
  `EditorDriver`, once no item has the mouse there, and moves it by `by` pixels; `what` names it for a failure. After F the
  selected entity's gizmo is in the middle of the viewport's image (`viewportMiddle` in `scripts.cpp`).
- **`act` does what no item does**, once: it changes, moves or breaks a file, or calls the editor's own requests,
  `EditorDriver::openAsset(id)` and `rescan()`. An error it returns fails the script at once. What it asked for is done in
  later frames, so an `expect` comes after it.
- **The fixture files** are written anew for each script (`device/checks/editor/run.cpp`), with fixed asset IDs; their paths
  in the content folder and their IDs are in the namespace `fixture` (`driver.cppm`). A script that needs a broken or moved
  file makes it with `act`.
  - `scenes/editor.scene`: a camera, a cube `Cube`, which falls in play, and `Hud`, a `UiCanvas` with the UI document below;
  - `materials/red.material`: the cube's PBR material, which sets its albedo and its roughness;
  - `models/skinned.gltf` with its sidecar: the model of `assets/skinned_gltf.h`, whose skeleton has the socket `Hat` on the
    joint `tip`;
  - `ui/hud.ui`: a root with the `Button` `Start`, placed by its offsets.
- **An item is `<window>/<label>`**, never a position (only `holdAt` takes one): the label as it shows, without the icon before it, in the window
  with that title. An open menu or popup is `Popup` (`Popup/Empty`). An asset editor's window is `Asset/<its ID in hex>`,
  which `editor::assetWindowTitle(id)` gives (`assetWindowTitle(fixture::material) + "/Roughness"`): the name stays while the
  title it shows, `EditorDriver::title(window)`, gains its `*`. An item that shows only an icon goes by its ID
  (`Hierarchy/create`, `theme::iconButton`), and one whose label doesn't say what it is by the name the editor gives it with
  `theme::nameItem` right after drawing it: a Hierarchy row by its entity's name, an Inspector number by its row's label and
  component (`Inspector/Location/X`). A window's close button is `<window>/#CLOSE`. Two items with one
  name fail the step: name one of them.
- **Check what the command did**, in the world, the undo history or a file, not pixels: the predicate gets the
  `EditorDriver`, with the editor's `context()`, the shown world's `registry()` and the `count` of the items of a name.
  Expect something after every input whose effect the next one needs.
- **See it fail once:** make the command do nothing and run the script.

`--screenshot <png>` saves the last frame of each script, the failed step's in one that fails, as `<name>-<script>.png`.
ImGui reports its items only in Debug and Development builds (`IMGUI_ENABLE_TEST_ENGINE`, `external/CMakeLists.txt`): in
Release and Shipping the run says so and is skipped.

### Reference images

`aegis-test --headless --reference <png>` compares the last frame with a reference image and exits non-zero on a
mismatch. A frame matches when **at most 48 pixels are off by more than 8 of 255 in a channel, and the root mean square
of all channel differences is at most 0.25**: both limits hold at once, over the red, green and blue of every pixel;
alpha is ignored (`test_support::compareImages`; why these: `docs/adr/0010-local-reference-images.md`). So rounding,
from run to run or after a driver update, passes, and up to 48 pixels may change unseen: **a check whose subject is that
small reads its pixels itself**, as `verifyGlow` in `device/checks/scene/helpers.cpp` does. On a mismatch the message has the
numbers beside their limits, and `<name>.diff.png` (every differing pixel in red, the brighter the more it differs) is
written next to `--screenshot`, or into the working directory.

`--compare <png> [--tolerance <0-255>]` compares strictly instead: no channel, alpha included, may be off by more than
the tolerance (0 by default). It is for two runs of one build (below). `--image <png>` compares that file in place of a
frame, with either.

The references are in `tests/device/golden/` and come from `windows-clang-debug` on the dev GPU. A scene check names its
reference in its registration ("Writing a check"); every other run is registered once with `aegis_add_device_test`
(`tests/CMakeLists.txt`):

```cmake
aegis_add_device_test(
    aegis-test-scene-look
    ARGS --headless --scene-file scenes/look.scene --frames 30
    REFERENCE scene-look.png
    PATHS both
)
```

- `REFERENCE` passes `--reference` and adds the label `golden`, so `ctest --preset windows-clang-debug -L golden` runs the
  tests with a reference. Only Debug builds compare: a `dev` or `release` build runs the test without, so a red comparison
  is the change's and not the build type's.
- `PATHS both` registers the test on both geometry paths, `<name>` and `<name>-gpu-driven`, which compare with the same
  image, as a scene check's two tests do. A check that must differ between the paths calls twice, with a reference each.
- On a software driver (`rhi::Device::isSoftware`) the run renders and is validated, but compares nothing and says so: its
  frames differ from the dev GPU's by more than the rule allows. So CI's lavapipe jobs run these tests too, and list the
  comparisons they skipped at the end of their log.
- A scene run renders 30 frames unless its check or picture needs more: the frames take most of its time on lavapipe.

Another GPU may differ by more than the rule allows: don't commit its images. When a driver update on the dev GPU does,
check that an untouched `main` fails the same way, then update the references it fails.

A `--scene` run with a reference gets `--no-overlay`, since the stats window shows timings that change every run; a scene
check draws none. The scenes are files of the sample project, so editing one, or a prefab, a UI document, a material or a
texture it uses, changes its references too.

**When a render change is intended, update the references** with a built `windows-clang-debug` and the names of the tests
(a regex, as `ctest -R` takes it):

```
python tools/update-golden.py "^aegis-test-(scene|fog)"
```

It renders each test's frame and leaves a reference that still matches as it is (`--force` replaces it too). It replaces
one that doesn't and prints its path, the numbers and the path of the diff image. **Look at each replaced image**, and
commit it with the change. The images it writes are RGB and well compressed, so use it rather than copying a
`--screenshot`: every version stays in the history. The tests of one reference must all match the new image, or the tool
says so and exits non-zero; it names those that the regex left out. For a new golden test, register it and build, then
run the tool: it writes the missing image.

A game's reference images (`tests/device/golden/game-<name>.png` and `game-<name>-editor.png`, today `Template`'s)
check what a game and its editor draw: `aegis_add_game` (`cmake/AegisGame.cmake`) gives the game's smoke test
(`game-<name>`, or `game-<name>-<first scene>` with `SCENES`) and its `game-<name>-editor-default` run a `--screenshot`
in `<build>/screenshots/`, and with the reference there a golden test `<test>-golden`, which compares that screenshot
with `aegis-test --image <png> --reference <reference>` (no device). A fixture runs the game first, so `ctest -L golden`
runs both. The golden test has no device to tell a software driver by, so it is labelled `image-only`, which the lavapipe
shards leave out (`aegis_add_golden_test`). A headless game run
waits for its startup assets (`games/README.md`), and `--editor-no-timings` leaves the status bar's frame rate and
times out, so both repeat exactly. `python tools/update-golden.py "^game-template-golden$"` updates one too: it runs the
game's test through `ctest` for the screenshot. A game without a reference gets no golden test; to add one, copy its
screenshot there (`game-<name>-editor-default.png` as `game-<name>-editor.png`), build, and run the tool with `--force`,
which writes it small. Only games in the engine's tree have references: `Examples`' scenes change with the samples.

A reference can also come from another run of the same build, which then runs on lavapipe too: a CTest fixture pair
(`FIXTURES_SETUP` / `FIXTURES_REQUIRED`) renders one way into a PNG in the build folder, then the other way against it.
`aegis-test-scene-lights` checks clustered light culling against the loop over every light (`--no-clustered-lights`,
`aegis-test-scene-lights-loop`) this way. A scene check names the check whose frame its own must match, but for rounding, in
its registration (`sameFrameAs`): `color-lut-neutral` does, with `post-process`.

### Flaky tests

Label `flaky` marks a test that fails now and then on an untouched `main`, while its open issue (named in the comment
beside the label) is fixed: the pre-push run leaves it out (`ctest --preset windows-clang-debug -LE flaky`), so a red
result there is the change's. `ctest -N -L flaky` lists them. The fix that makes one pass every run removes its label.

### Slow tests

Label `slow` marks device tests that CI's lavapipe games shard skips (`-L game -LE slow`) because a software
driver makes them the longest checks: the editor variants of a game with `SCENES` (`aegis_add_game`) that a
scene-less game's twin already covers, and such a game's pak pair, `game-<name>-cook` and `game-<name>-pak`
(Examples' cook takes every sample). Local `ctest` runs them and writes their screenshots to
`<build>/screenshots/`; `ctest -N -L slow` lists them.

### Sanitizers

The preset `linux-clang-asan` is `linux-clang-debug` with `AEGIS_SANITIZE=ON` (`cmake/AegisBuildTypes.cmake`):
AddressSanitizer, its leak check and UndefinedBehaviorSanitizer in every target, `external/` included. It is for the unit
tests only, and Linux only (configure refuses it on Windows, where AddressSanitizer doesn't support the debug C++ runtime).
It needs `llvm-symbolizer` on the `PATH` (Ubuntu's package `llvm-22`): without it a report has addresses for names, and
the leaks of `leaks.txt` below fail the run.

```
cmake --preset linux-clang-asan
cmake --build --preset linux-clang-asan --target aegis-unit-tests   # every unit test executable, nothing else
ctest --preset linux-clang-asan -LE device
```

The first fault ends its executable, so ctest fails that module's test and the cases after the fault don't run. Reading
its output:
- `<file>:<line>:<column>: runtime error: …` is undefined behaviour, at that line.
- `ERROR: AddressSanitizer: heap-buffer-overflow` (or `heap-use-after-free`, …) is a bad access. The first stack is the
  access and the ones below it are where the memory was allocated and freed: read each down to the first frame in `aegis/` or
  `tests/`. The frame of the `*.test.cpp` file is the test case.
- `ERROR: LeakSanitizer: detected memory leaks` comes after the last case, with the stack of each allocation nothing freed.

To run one case, start the executable with the test preset's `ASAN_OPTIONS`, `LSAN_OPTIONS` and `UBSAN_OPTIONS`
(`CMakePresets.json`), as `aegis-tests-<module> -tc="*<words>*"`.

A fault in the engine is fixed, or filed as a `bug` issue and suppressed with its number. One in `external/` is suppressed with
its reason: undefined behaviour in `sanitizers/ignorelist.txt`, which Clang reads (an edit rebuilds everything), a leak in
`sanitizers/leaks.txt`, which the run reads.

### What CI covers

A run has one of three scopes, which its `changes` job picks (`.github/workflows/build.yml`):

| Job | `light`: a PR into `milestone/*` | `smoke`: any other PR | `full`: a push to main, a milestone PR into main |
| --- | --- | --- | --- |
| `Format`, `Linux (debug)`, `Windows (debug)` | yes | yes | yes |
| `Linux (release)`, `Windows (release)` | no | build `Template`, no unit tests | build everything, unit tests |
| `Linux device tests (lavapipe, …)` | no | one job, `smoke` | the four shards |
| `Linux (sanitizers)` | no | no | unit tests |
| `Subproject (linux)` | no | yes | yes |

A manual run is `full` unless told otherwise: `gh workflow run build.yml --ref <branch> -f scope=smoke`. What only
`full` shows (a release build's unit tests, a sanitizer's report, `Examples`, most device tests) can reach main from a PR. The push's run
finds it there, and its last job, `Report a red main`, opens the issue "CI fails on main" or adds a comment to the open one.

`Linux (debug)` and `Windows (debug)` build Debug and run the unit tests (`ctest -LE device`);
`Linux (release)` and `Windows (release)` do the same with Shipping (`linux-clang-shipping`,
`windows-clang-shipping`), or in `smoke` build only `Template`, so CI builds no Release. In both scopes `Linux (release)`
then installs `Template` and runs it from its folder in a bare `ubuntu:26.04` container (`games/README.md`, "Shipping a
game"). After a change that only a release build shows (`assert`, `#ifdef`s, the cook, shipping rules), build
`windows-clang-shipping` locally.

`Linux (sanitizers)` builds `aegis-unit-tests` with `linux-clang-asan` and runs them ("Sanitizers" above). The device
tests run under no sanitizer.

`Subproject (linux)` checks a game outside this repository: `tests/subproject/` builds the engine as a
subproject and calls `aegis_add_game(Sub ...)` (`docs/adr/0019-engine-is-a-subproject.md`). The job
configures it in Release and in Shipping, then builds `Sub` in Release, so a change that only works when
the engine is the top project (a path from `CMAKE_SOURCE_DIR`, a setting in the engine's folders that a
game's targets need) fails there. It runs beside `Linux (release)`, since building `Sub` builds the
engine again.

The label `smoke` marks the device tests that reach the most code for their time (`ctest -N -L smoke`): the harness,
the canvas, the test scene on both geometry paths, the gameplay scene, and a game without `SCENES` (`Template`) with
its editor's `-default` run. In the `smoke` scope the one job `Linux device tests (lavapipe, smoke)` builds
`aegis-test Template Template-Editor` and runs them. It is what a PR into main waits for, so give a new test the label
only when it is worth that time.

In the `full` scope the `Linux device tests (lavapipe, <shard>)` jobs run every `device` test on Mesa's lavapipe, a software
Vulkan driver, with validation, except `slow` and `image-only`, on Debug builds (`dev` saves no test time on
lavapipe, whose rendering and the validation layer take nearly all of it, and builds slower). The tests
share the `gpu` lock and run one at a time, so they are split over four jobs that run in parallel
(`.github/workflows/build.yml`):
- `games`: the game executables (`-L game -LE slow`), Template's pak pair among them (`game-template-cook`
  cooks its pak in the fixture `game-template-pak` needs, which renders from it),
- `scenes-long`: aegis-test's runs labelled `long` (`-L long -LE game`): those that take about 40 s or more on lavapipe (the
  gameplay scene, the movement scene, the locomotion scene, the firing range on both paths, the changing scene on the
  GPU-driven path), and two shorter ones that keep the shards even, the stress scene of 1024 lights on both paths and the game flow check
  (`--flow`),
- `scenes-cpu`: aegis-test's other runs without `mesh-shaders`, the CPU-driven path and the checks that
  draw no scene (`-L device -LE "game|mesh-shaders|long|image-only"`),
- `scenes-gpu-driven`: aegis-test's other GPU-driven runs, which carry `mesh-shaders`
  (`-L mesh-shaders -LE "game|long"`).

The scenes are split by geometry path, and the `long` runs pulled out, so that no shard runs much longer
than the others (about 7–11 min of tests each); a new device test lands in a shard by its
labels. Give a new run `long` when it takes 40 s or more in its lavapipe job's log, and move one out when
a shard's test time outgrows the others. Each job builds only the targets its tests run (the matrix entry's `targets`), so a
device test that runs a new executable needs that target added to its shard's list, or it fails as
`Not Run`. lavapipe has mesh shaders, so both geometry paths run. The jobs do not cover the following, so
run these on a real GPU before pushing:
- the comparisons with the reference images (`golden`): the tests run, but a software driver's frames differ too much,
- the `slow` tests: the lavapipe `games` shard skips them (`-LE slow`) to cut its wall time.
  They are the Examples editor variants (`-default`, `-play`, `-play-stop`, `-full`, `-folded`) and its
  pak pair (`-cook`, `-pak`), whose Template twins run in CI, so only the Inspector flyout of a selected
  entity (`game-examples-editor-folded`) and the samples' assets read from a pak go unchecked there. A local `ctest` runs them; `ctest -L slow`
  runs only them,
- windowed runs: surface, swapchain, acquire, present and `platform::Input`
  (`ctest --preset windows-clang-debug -C windowed -L windowed`),
- Windows drivers, and anything timing- or performance-related.

## What we test

Pure logic that needs no live `rhi::Device`: ring/offset math, free lists, generational handles,
`alignTo`, swapchain sizing policy, mip-chain arithmetic, `aegis::math`, and the
scene hierarchy (`world::Registry`).

Anything whose only constructor touches the GPU belongs in the device-level harness — or gets its
pure part extracted (see below).

Invariants guarded by `assert` (e.g. `ResourcePool` stale-handle rejection) abort rather than
return, so test the behavior *around* them, not the abort.

## Layout and naming

Tests live at root `tests/`, mirroring **module** names — not source paths, so moving a module's
folder under `aegis/` never moves them.

```
tests/
  CMakeLists.txt       # aegis_add_test helper + shared doctest main
  test_main.cpp        # the shared main(), no tests
  <module>/            # rhi, math, assets, render_graph, render_passes, world, platform
    CMakeLists.txt
    *.test.cpp
  support/             # test_support: LogCapture and TempFolder, for the tests of any module; compareImages, for aegis-test
  sanitizers/          # what the sanitizer build leaves out of its reports, with reasons
  device/              # aegis-test, the device-level harness (not doctest), and its golden/ references
```

| Thing        | Convention                                            | Example                          |
|--------------|-------------------------------------------------------|----------------------------------|
| Executable   | `aegis-tests-<module>`                                | `aegis-tests-rhi`                |
| File         | `<unit_under_test>.test.cpp`, named after the class   | `free_list.test.cpp`             |
| Subfolder    | mirrors the owning module                             | `tests/rhi/`                     |
| `TEST_SUITE` | `<module>::<Type or function>`, no `aegis::`; several per file allowed | `TEST_SUITE("rhi::FreeList")`    |
| `TEST_CASE`  | behavior as a present-tense sentence                  | `"hands out sequential indices"` |
| `SUBCASE`    | a variation sharing the case's setup                  | `"reuses a freed index"`         |

Tests are ordinary `.cpp` TUs — the framework never touches module interfaces:

```cpp
#include <doctest/doctest.h>

import std;
import aegis.rhi;

TEST_SUITE("rhi::FreeList")
{
    TEST_CASE("hands out sequential indices, then reports exhaustion")
    {
        aegis::rhi::FreeList list{ 2 };
        CHECK(list.pop() == std::optional<std::uint32_t>{ 0 });
        CHECK(list.pop() == std::optional<std::uint32_t>{ 1 });
        CHECK(list.pop() == std::nullopt);
    }
}
```

## Adding tests

**To an existing module:** add `<unit>.test.cpp` and list it in that module's `CMakeLists.txt`.

**A new module:** create `tests/<module>/CMakeLists.txt` with one call, then `add_subdirectory` it
from `CMakeLists.txt` here.

```cmake
aegis_add_test(<module> SOURCES <unit>.test.cpp LIBS aegis-<module>)
```

`aegis_add_test` creates `aegis-tests-<module>`, links `aegis-test-main` plus `LIBS`, and registers
the executable with CTest as one test. Nothing central needs editing.

> **Re-export rule (gotcha):** a test TU only sees what the *primary* module interface re-exports.
> A type must be `export import`-ed from the umbrella (e.g. `rhi.cppm`) — partition-level `export`
> alone is invisible to tests.

> **Import the smallest module:** an assets test that needs no device type imports `aegis.assets.data`
> (and `aegis.rhi.types` for `rhi::Error` or a descriptor), not `aegis.assets` / `aegis.rhi`, so an rhi
> edit doesn't rebuild it; one that reads a store (the database, the import cache, a pak) or a mesh or
> texture blob adds `aegis.assets.store`.

**Shared helpers (`tests/support/`):** the module `test_support` (library `aegis-test-support`, named in the test's
`LIBS`) has what the tests of several modules need; a new test uses these instead of a copy of its own:
- `test_support::LogCapture` keeps the warnings logged while it lives (`warnings`, `mentions(text)`, `count(text)`). It
  replaces the log's sink (`log::setSink`) and restores stderr at the end. A test that needs other levels, the
  message's subject or a sink beside the current one (`log::addSink`) keeps its own capture.
- `test_support::TempFolder{ "aegis-<what>" }` is a new folder under the temp directory, removed with its files at
  the end; `path()` is the folder. Its name is the prefix, the steady clock's time and a count of the process's
  folders; a name that is taken is skipped (`createNewFolder`), so two test processes never share a folder. A test
  file with several folders names its prefix once, in a local
  `struct TempFolder : test_support::TempFolder` whose constructor passes it (`tests/editor/preferences.test.cpp`).

The module's name has no `aegis.` prefix: `tools/check-imports-linked.py` reads `import aegis.*` as an engine module
and finds no library for this one. A fixture with methods of its own (a project folder that writes its project file)
stays in its test file and holds or derives from the shared class.

## Growing the testable surface: extract, don't mock

The limit on RHI coverage is not the absence of a device harness — it is pure logic *trapped*
behind Vulkan-owning types. An early draft of this doc listed a `staging_buffer.test.cpp` that was
never written, because `StagingBuffer` holds a `Device*` and its destructor calls `m_device->free()`,
even though `allocate`/`isRegionFree` were pure ring arithmetic. The fix was to extract, not to
stand up a device:

- **`RingAllocator`** (`:ring_allocator`) — the ring math lifted out of `StagingBuffer` verbatim.
  `StagingBuffer` now holds one and only adds the base pointer. This is where the module's
  wrap-around and `AllocError` coverage lives.
- **`chooseSwapchainExtent` / `chooseImageCount`** (`aegis::rhi::detail`, in `:swapchain`) —
  swapchain sizing policy as free functions over plain values. `Swapchain`'s private statics became
  one-line adapters that unpack `vk::SurfaceCapabilitiesKHR` and delegate.
- **`calcMipLevels`** (`aegis::rhi::detail`, in `:image`) — was a private static on `Image`. It
  never needed an image.

### Where an extraction lives

| Shape | Home | Why |
|---|---|---|
| A type with its own state and invariants | its own partition (`:ring_allocator`) | it has an identity beyond its first caller and is independently reusable |
| A stateless helper function | `aegis::rhi::detail` in its **owner's** partition | it has no meaning apart from that type, and `detail` marks it as not-API |

The `detail` namespace matters: these helpers are exposed so they can be tested, not because they
are public API. Putting them in `aegis::rhi` proper would widen the module's surface by accident.

Either way, leave a thin adapter at the Vulkan call site. A separate partition additionally gets
purity *enforced* — `:ring_allocator` imports no Vulkan, so a `vk::` parameter cannot creep in. A
`detail` helper inside a Vulkan-importing partition has no such guard; the test failing to compile
is what catches it.

### Gotcha: test-visible signatures cannot name `vk::` types

`aegis-rhi` links `vulkan-module` **PRIVATE** and `rhi.cppm` re-exports no Vulkan types, so a test
TU cannot name a `vk::` type at all — it cannot even construct an argument for one. Making a
Vulkan-taking helper `public` therefore does **not** make it testable.

Extracted helpers must take plain values. `chooseSwapchainExtent` takes `Extent2D` min/max/current
rather than a `vk::SurfaceCapabilitiesKHR`; only the unpacking stays in `Swapchain`.

It keeps Vulkan's "you pick the size" sentinel (`currentExtent == UINT32_MAX` on **both** axes) as
part of its contract, and trusts `currentExtent` only when neither axis is the sentinel — a
half-sentinel extent falls back to clamping rather than propagating `uint32_t::max` as a real size.

### Watch for partition cycles

`calcMipLevels` would naturally belong in `:utility`, but it takes `Extent3D` from `:common`, and
`common.cppm` already imports `:utility` — importing back would be circular. It went into `:image`
instead. Check the existing import direction before choosing a home for an extracted helper.

## Practices

- **One assertion focus per `TEST_CASE`;** use `SUBCASE` for variations that share setup rather
  than duplicating cases.
- **Name by behavior, not by method.** `TEST_CASE` text should read as an expectation, so a failure
  report states what broke.
- **Prefer `CHECK` over `REQUIRE`** unless a later assertion would crash on the failure — `CHECK`
  keeps going and reports every failure in the case.
- **Keep the suite fast and green.** It runs on every build; a slow or flaky unit test defeats the
  purpose.
- **A new test can double as a bug report — or a clean bill of health.** `FreeList::pop()` was
  suspected of being inverted; the first test pinned it as *correct* and closed the question.
- **Mirror new modules as they land.** Add `tests/<module>/` with its own `CMakeLists.txt` in the
  same shape (see "A new module" above).

## Design notes

**Why doctest.** Minimal compile-time overhead (single header, ~4× faster to include than Catch2
v3) matters in a modules-heavy, warnings-as-errors build. Header-only, trivial single assertions.
Vendored as a submodule like every other dependency, under `external/`'s `SYSTEM` subdirectory so its
headers are immune to warnings-as-errors.

**Why one executable per module.** Relink cost stays proportional to what changed, and each binary
links only its own library — editing an RHI test does not relink the whole engine's tests. `ctest`
still runs every executable, so "run all" remains one command. Split finer only
if a single module's test link becomes slow.

**Why one CTest test per executable.** `doctest_discover_tests` registers every case, each run in a process of its
own: with about 3,750 cases the suite took 80 s, most of it starting processes, against 12 s now. It also
split a case name at a `;` into two tests that ran nothing and passed.

**Why a shared `aegis-test-main`.** The doctest implementation compiles once into a static lib that
every test executable links, instead of being recompiled into each one.

**Why `CMAKE_CXX_SCAN_FOR_MODULES` is set here.** `tests/` sits outside the `aegis/` scope that
enables module scanning, so `CMakeLists.txt` in this directory turns it on explicitly.

Tests are gated behind `AEGIS_BUILD_TESTS` (defaults to on for a top-level build) in the root
`CMakeLists.txt`.
