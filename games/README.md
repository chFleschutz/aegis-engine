# Games

The examples are two games built by `aegis_add_game` (`cmake/AegisGame.cmake`, whose header lists the
targets and the headless `device`/`editor` tests it adds), each in `games/<lowercased-name>` with a
runtime, an `-Editor` and a `-Cook` flavor (`<Name>-Cook <pak>` writes the game's pak and exits; `--help`
lists its options):

- `Template`: a project with no content of its own, the safest smoke test. Its scene holds the
  default camera, lights and sky (`addDefaults`) and the engine content's cube at the origin, so a
  headless screenshot shows whether the scene renders. Its smoke test and its editor's `-default`
  variant are compared with reference images (`tests/README.md`, "Reference images").
- `Examples`: its project is the samples submodule (`games/examples/project/`), and its examples are
  that project's scene files, picked with `--scene <path>` relative to its `content/` (default
  `scenes/look.scene`, Sponza with fog and color grading; `scenes/simple.scene` is the simplest).
  `scenes/audio.scene` shows how a game mixes its sounds ([`docs/audio.md`](../docs/audio.md)): a hum that
  fades in, music that outlasts a quick load, and shots that vary. `M` cross-fades to the other track,
  `F` fires a shot, `Escape` pauses (the music plays on), `F5` saves and `F9` loads.

```
cmake --build --preset windows-clang-debug --target Examples
build\windows-clang-debug\games\examples\Examples.exe --scene scenes/sponza.scene
```

`scenes/movement.scene` is a course for a first-person character (`first_person.cpp`): a gap that takes a second jump
in the air, a wall to run along over a pit, a beam to slide under, a jump pad and a finish platform, with checkpoints
that a fall leads back to (`checkpoint.cpp`, `jump_pad.cpp`). Its controls are the project file's:

| | Keyboard and mouse | Gamepad |
| --- | --- | --- |
| Look, walk | mouse, WASD | right stick, left stick |
| Sprint (hold) | Left Shift | left stick pressed |
| Jump, also in the air and off a wall | Space | A |
| Slide (hold, at a sprint) | Left Ctrl or C | B |
| Give the cursor back, take it again | Escape | |

`aegis-test --headless --movement` plays the course from recorded input.

`scenes/firing_range.scene` shows what a shot leaves in the world ([`docs/effects.md`](../docs/effects.md)): a weapon held
in front of a fixed camera (`weapon.cpp`), which stays whole although it reaches into the wall beside it, a glowing target,
one that moves and one behind an additive shield:

```
build\windows-clang-debug\games\examples\Examples.exe --scene scenes/firing_range.scene
```

The left mouse button or `F` fires at the middle of the screen: a muzzle flash, a tracer, and where the shot hits sparks,
smoke and a bullet hole, which moves along with the moving target and has faded out after 8 s (`expire.cpp`). With the
`Weapon`'s `autoFire` above 0 it fires by itself, once in that many seconds. `aegis-test --headless --shots` fires it from
scripted input.

`scenes/target_range.scene` shows a target that waits, hides, flashes and gets a script while the game plays (`Target` in
`weapon.cpp`, beside the `Weapon` and the `Oscillator` it uses; [`docs/scripting.md`](../docs/scripting.md)). The camera is
fixed again, with one target in the line of fire and one beside it:

```
build\windows-clang-debug\games\examples\Examples.exe --scene scenes/target_range.scene
```

The left mouse button or `F` fires, and each shot leaves a red debug line for a second. A hit makes the target flash, the
third takes it down, and after 2 s it comes back and swings to and fro. `F5` saves and `F9` loads, also while it is gone.
`aegis-test --headless --targets` plays it from scripted input at three frame rates and through two save games.

`scenes/locomotion.scene` shows a character whose animation follows what it does ([`docs/animation.md`](../docs/animation.md)):
a Fox (`runner.cpp`) that stands, walks and runs by its speed, turns its head to look around without stopping, and raises
dust and a sound where each foot lands:

```
build\windows-clang-debug\games\examples\Examples.exe --scene scenes/locomotion.scene
```

| | Keyboard | Gamepad |
| --- | --- | --- |
| Walk | WASD or the arrow keys | left stick or the D-pad |
| Run (hold) | Left Shift | left stick pressed |
| Look around | Q | Y |

`aegis-test --headless --locomotion` plays it from scripted input.

`scenes/flow_menu.scene` and `scenes/flow_level.scene` are a small game with a flow of its own (`game_flow.cpp`): a main
menu and a level where a character walks to a goal against the clock. Start it in the menu:

```
build\windows-clang-debug\games\examples\Examples.exe --scene scenes/flow_menu.scene
```

- **Menu:** `Play` loads the level, `Quit` ends the game. `Fullscreen` and `VSync` take effect at once. `Rebind Jump` takes
  the next key, mouse button or gamepad button for the jump, in place of the first input of the same device; `Escape` keeps
  the old one. The menu shows the last run's time and the best one. It is used with the mouse, or with `Tab` and `Enter`.
- **Level:** the time runs from the first move (WASD, the left stick or a jump) to the green box, which leads back to the menu.
  `Escape` opens a menu with `Resume`, `Restart` and `Quit to menu`.

The last run is game state (`RunState`), so it ends with the game. The best time (`Records.json`), the settings
(`PlayerSettings.json`) and the bindings (`input.json`) are kept for the next one, beside the save games.
`aegis-test --headless --flow` plays through it, with files of its own.

How to write a script, from its fields to what a warning means: [`docs/scripting.md`](../docs/scripting.md).

A game's sources import only `aegis.game`: its game context (`GameContext`), the game module
(`GameModule`), and the world, scripts, assets and UI. What is where:

- **The nouns a script names are in `aegis::`**: the world's (`Entity`, `Transform`, `Camera`) and those that
  `aegis/engine/names.cppm` lists from other modules, such as `Script`, `RigidBody`, `AudioSource`, `Animator`, `AssetRef`,
  `Scene` and `Key`. So a source needs no import of `aegis.platform` for a key or of `aegis.serialize` for a prefab's type
  (`AssetRef<Scene>`). A type that isn't listed keeps its module's namespace (`world::Registry`).
- **What a script calls is grouped** by what it acts on, with its options and results: `physics::raycast` and `RayHit`,
  `audio::play`, `animation::crossFade`, `particles::play`, `ui::pressed`. So are the controls (`ui::Label`) and `math::`.

`aegis.game` names neither the device nor the frame graph, so an edit to the render modules rebuilds no game. A game that
wants its own passes imports `aegis.engine` in one file and sets them from `onStartup` (`Engine::setGraphBuild`, see
`GameContext`).

The game module's `registerTypes` lists the game's types, one call each on the `GameTypes` it gets: `component`, `script`,
`singleton` (a component a world has one of), `gameState` and `playerData`. The name is what scene files and save games
store. A type declares its fields with `AEGIS_FIELD` beside the members (`#include <aegis/reflect/field.h>`, before the
imports), and a script names the components it can't run without in its `describe`:

```cpp
class Beeper : public aegis::Script
{
public:
    AEGIS_FIELD(interval, .min = 0.0, .unit = "s") float interval{ 1.0f };

    static void describe(auto& type) { type.template needs<aegis::AudioSource>(); }
};

void registerTypes(aegis::GameTypes& types)
{
    types.script<Beeper>("Beeper");
}
```

While its entity has no `AudioSource`, none of the script's hooks is called, and a warning says so once; the editor adds the
component when it attaches the script. A wrong type ends the start with an error that names it. For what the calls
don't cover, `types.registry()` is the engine's `TypeRegistry`; the start doesn't see what its calls return.

A headless run (`--headless`) waits for its startup scene's assets before its first frame
(`AppDesc::waitForStartupAssets`, in `Engine::start`), so its frames show the whole scene from the first one and repeat
from run to run, and for those of each scene a script changes to; a windowed run draws while they arrive.

A run of a game starts with the player's settings (`PlayerSettings`): fullscreen or windowed, vsync, a frame limit and
six volumes, one for each bus. Without a file it is windowed with vsync on, so it runs at the display's rate, and plays
at full volume. The file is
`PlayerSettings.json` beside the save games: in the project's `.aegis/saved/` for a development run, in `saved/`
beside the pak with `--pak`, and in the user's folder for a shipped game (`docs/asset-system.md`, "Project layout").
Its `fields`:

```json
"fields": {
  "fullscreen": true,
  "vsync": false,
  "frameLimit": 30,
  "masterVolume": 1.0,
  "effectsVolume": 1.0,
  "musicVolume": 0.5,
  "ambienceVolume": 1.0,
  "voiceVolume": 1.0,
  "uiVolume": 1.0
}
```

A volume is a slider's position from 0 to 1, and one the file lacks is 1 ([`docs/audio.md`](../docs/audio.md),
"Volumes").

A game's options menu changes `playerData<PlayerSettings>()` in a script, applies it with
`applyPlayerSettings()` and keeps it with `savePlayerData<PlayerSettings>()`. The editor never applies
the settings, and a headless run only the volumes.

A game's script also lets the player choose the inputs of the project's actions and axes: `input().map()` lists them
(`actionNames`, `action`), `input().firstPressed()` gives the key or button to use, also while the menu captures the
keyboard, and `setActionBindings` takes the action's new list from the next frame on:

```cpp
if (const auto pressed = input().firstPressed())
    setActionBindings("Jump", { *pressed, aegis::GamepadButton::A });
```

`setAxisBindings` does the same for an axis, and `resetInputBindings` brings back the project's. The game doesn't save
them itself: the engine keeps what differs from the project in `input.json` beside `PlayerSettings.json`
(`docs/asset-system.md`, "Input bindings file"). In the editor a change lasts for one play.

On the command line `--present-mode` and `--frame-limit <fps>` win over the settings at the start. `mailbox` shows the
newest frame at each refresh, where the display has it, and renders as fast as it can (what the editor does by
default), `fifo` is vsync, and `immediate` shows each frame at once, with tearing (`AppDesc::presentMode`,
`Engine::setPresentMode`). The limit caps the frame rate in any mode, 0 for none (`AppDesc::frameLimit`,
`Engine::setFrameLimit`).

A windowed run has no pass/fail signal (validation errors only go to stderr), so verify RHI work with
`aegis-test` first (`tests/README.md`). `tools/capture-window.ps1` saves a windowed run as a PNG and
reports stderr's `[error]` lines.

## Shipping builds

The presets `windows-clang-shipping` and `linux-clang-shipping` build the `Shipping` type
(`cmake/AegisBuildTypes.cmake`): Release's flags, so no validation layers, plus `AEGIS_SHIPPING`. In
it the runtime `<Name>` is the game as it ships: it runs on `<Name>.pak` beside it, which the target
`<Name>-pak` brings up to date with `<Name>-Cook` before every build of `<Name>`, and links no importer
(the configure fails if anything pulls a decoder into it). It has no project folder (`--project` and
`--dump-asset` are refused), falls back to no folder of the build or source tree, and opens no
console on Windows: it keeps its save games, player data, log and pipeline cache in the user's folders instead
(`docs/asset-system.md`, "Project layout"). Its shaders come from `shaders/` beside it or
`AEGIS_SHADER_DIR`; the install lays the folder out ("Shipping a game" below). `<Name>-Cook` links the
importers and finds the project, but has no configured engine content, so the target passes
`--content`. It writes a model's new parts into its `.meta` sidecar, as the editor does, and logs a line
per sidecar it wrote: commit them. Building `<Name>` builds no editor source; `<Name>-Editor` and
`aegis-test` still build as targets of their own and link the importers; they save games into the project
and keep the pipeline cache as in every other build, where the build knows its folders (the test preset
names them through the environment, below). Release still runs on loose content, so release builds are
tested without a cook.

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

Every other build runs the game as it ships on request, with its asserts and validation:
`<Name> --pak <file>` runs on a pak `<Name>-Cook <file>` wrote instead of the project
(`--project` and `--dump-asset` are refused beside it), saving games and player data into `saved/` beside the pak and
keeping the build tree's pipeline cache. With tests on, `ctest -L game` does that for each game:
`game-<name>-cook` cooks `<build>/paks/<Name>.pak` and `game-<name>-pak` renders from it
(`tests/README.md`).

## Shipping a game

`cmake --install` of a Shipping build lays out each game as a folder that runs on any machine with a
Vulkan driver, without the source or build tree, the cache or the SDK. The `*-shipping` presets
install into `build/export/<preset>/`. To ship one game, build it and install its component, the
game's target name (`<Name>` of `aegis_add_game(<Name> ...)`, case-sensitive):

```
cmake --preset windows-clang-shipping
cmake --build --preset windows-clang-shipping --target Examples
cmake --install build/windows-clang-shipping --component Examples
build\export\windows-clang-shipping\Examples\Examples.exe --scene scenes/gameplay.scene
```

That lays out `Examples/` and nothing else. A plain `cmake --install` lays out every game, so build
them all first (`cmake --build --preset windows-clang-shipping`): a game left unbuilt has no
executable or pak, and the install fails on it rather than leave its folder half laid out.

Every scene under the project's `content/` ships, with what it reaches. To keep test and debug scenes out,
name them or their folder in `project.aegis`: `"cook": { "exclude": ["scenes/test/"] }`; `"include"`
beside it adds the assets that only code loads (`ProjectFile`, `aegis/engine/project_file.cppm`).

Building `<Name>` cooks only when something the cook depends on changed: the game's code,
`project.aegis`, or a file or folder under the project's `content/` or the engine's, added and
deleted ones included, whether or not a scene reaches it. The cook lists them in `<Name>.pak.d`,
which the build reads. The build also lists them itself each time ("Listing the content of
`<Name>`"), for changes Ninja misses: a file added on Windows, or one replaced by an older one. A
cook that writes into `content/` (a new file's sidecar, a model's new parts) makes the next build
cook once more. A file name with `;`, `^` or a backtick makes every build cook, since Ninja can't
read it from the list. Building `<Name>-pak` alone brings the pak up to date, and doesn't force a
cook: run `<Name>-Cook <pak> --content content` for that, or delete the pak.

Each game's folder, `build/export/<preset>/<Name>/`, holds the executable `<Name>` (with its runtime
DLLs, if any), its cooked `<Name>.pak` (the game's assets and the engine content it can use) and the engine's compiled
shaders in `shaders/`; copy or archive it as it is. Its symbols stay behind: Shipping compiles every
target with full debug information, and `<Name>` links with its symbols in a file beside it in the
build tree, `build/<preset>/games/<game>/<Name>.pdb` on Windows and `<Name>.debug` on Linux (`<Name>`
itself is stripped and names that file in its `.gnu_debuglink`). The install copies neither. Keep that
file with the build you shipped: only the symbols of that exact build resolve a crash or a player's
stack trace to source lines. A Windows debugger finds the PDB by the path `<Name>.exe` records; gdb
finds `<Name>.debug` beside the executable it runs, so for an installed `<Name>` copy the file
there or load it with `symbol-file`.

On Windows it needs no Visual C++ Redistributable:
Shipping links the C++ runtime statically, and the build of `<Name>` fails, naming the DLL, when the
executable imports one (`MSVCP*`, `VCRUNTIME*`, `ucrtbase*` or `api-ms-win-crt-*`;
`cmake/AegisCheckImports.cmake`, with the `llvm-objdump` beside the compiler, else `CMAKE_OBJDUMP`).
On Linux it links libstdc++ and libgcc statically too, and the build fails the same way when it lists
`libstdc++.so*` or `libgcc_s.so*` as `NEEDED`. It needs glibc no older than the build machine's (2.43
on Ubuntu 26.04, CI's) and these libraries from the system: each one the Shipping `Template` lists as
`NEEDED` (`objdump -p`):

| Library | Ubuntu package |
| --- | --- |
| `libc.so.6`, `libm.so.6`, `ld-linux-x86-64.so.2` | `libc6` |
| `libvulkan.so.1` | `libvulkan1` |
| `libX11.so.6` | `libx11-6` |
| `libXext.so.6` | `libxext6` |
| `libSM.so.6` | `libsm6` |
| `libICE.so.6` | `libice6` |

CI's `Linux (release)` job builds `linux-clang-shipping`, installs `Template` alone
(`--component Template`) and runs it from its folder in a bare `ubuntu:26.04` container, the build
machine's release, that installs exactly the packages above and Mesa's Vulkan drivers
(`tools/run-installed-game.sh`, which reads this table): a library
missing here that the image lacks fails it, and so does anything in the folder but `Template`,
`Template.pak` and `shaders/`. The run can't check every row: the image already has glibc, Mesa's
drivers bring `libvulkan1` and `libx11-6`, and `libsm6` brings `libice6`. Nor can it show that the
game needs no libstdc++ or libgcc_s, since the image has both; the build's `NEEDED` check does.
`Windows (release)` builds `windows-clang-shipping`; no CI job runs a Windows folder.
Nothing else installs: the subprojects under `external/` have their install rules turned off, and
installing another build type installs nothing, with or without `--component`. A shipped game
writes nothing beside itself: its save games, player data, log and pipeline cache go to the user's folders
(`%APPDATA%` and `%LOCALAPPDATA%`, or the XDG folders; `docs/asset-system.md`, "Project layout").
There is no archive or installer yet (no CPack).

A game outside this repository gets the same rules: it builds the engine as a subproject
([`docs/adr/0019-engine-is-a-subproject.md`](../docs/adr/0019-engine-is-a-subproject.md)) and
installs with its own preset's `CMAKE_INSTALL_PREFIX`. Its `CMakeLists.txt` includes the engine's
`cmake/AegisBuildTypes.cmake` right after its own `project()`, then adds the engine, then its game
(`tests/subproject/`, which CI's `Subproject (linux)` job builds, is one):

```cmake
cmake_minimum_required(VERSION 4.5)
project(MyGame)
include(engine/cmake/AegisBuildTypes.cmake)
add_subdirectory(engine)
aegis_add_game(MyGame SOURCES game.cpp PROJECT project)
```

The include gives the project's own targets the engine's four build types (Debug, Development,
Release and Shipping, and no other; a multi-config generator offers no Shipping), their flags, its C++ runtime and, on
Windows, the manifest that makes UTF-8 the code page of its executables; without it a Windows Shipping
link fails with LNK2038 ("mismatch detected for 'RuntimeLibrary'"), since Shipping links the runtime
statically and CMake's default is the DLL. What the game's targets need beyond that comes with
`aegis_add_game` and `Aegis::Engine` (C++23, module scanning, the std module's warning options), so
it holds whatever the project sets. `aegis_add_game` comes after the engine's `add_subdirectory`:
it reads what the engine's folders define.

## The samples submodule

The sample project (the examples' scenes and the assets the device tests load) is the opt-in
submodule `samples`, checked out at the `Examples` game's project folder:

```
git submodule update --init --checkout games/examples/project
```

Without it, configure skips the `Examples` game and the device tests that load samples, and `ctest`
runs `aegis-test` with `--no-samples`.

aegis-samples is asset storage, split off only to keep the heavy assets out of the engine
repository's GitHub storage, so a samples change takes no PR: commit it on top of its `origin/main`,
push it straight to `main` with `tools/push-samples.sh` (it only moves `main` forward), then bump the
`samples` pointer to that commit in the engine PR. The pinned commit is then already on `origin/main`,
where a PR branch's commit may never land; CI checks it (`tools/check-samples-commit.sh`). A new
source file in the samples gets a `.meta` sidecar: commit it there.
