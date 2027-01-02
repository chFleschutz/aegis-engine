# Asset system, scenes and worlds

Status: **decided** ([`0008-asset-sources-and-import-cache.md`](adr/0008-asset-sources-and-import-cache.md), 2026-10-19; formats 2026-10-20; sample project 2026-10-21; project layout
and external images 2026-10-22; derived sub-asset IDs, settings per part and the cache by key
2026-10-23).
Implemented so far (#130, #137, #236, #237, #238, #244): IDs, sidecars, the database, engine content, `AssetRef`,
`AssetLibrary`, the import cache for models (by key), external images as their own assets, derived
sub-asset IDs and settings per part (embedded images only); scene files and the pak are not. It fills in the boundaries of [`0007-engine-hosts-the-game.md`](adr/0007-engine-hosts-the-game.md): assets
referenced only by stable ID, one serializer for scenes and save games, a cook step for export.

**Today** loaders decode and upload in one step and create entities directly, nothing is cached
(shared glTF images load twice, A-CONTENT-04), an asset's identity is its path (`core::Asset`), and
fastgltf, stb_image and meshoptimizer run on every start.

**The model:** Godot's and Unity's sidecars and import cache, Bevy's typed references, one random ID
per asset and per part of a file. Not Unreal's committed binary packages: imported data depends on the
importer version, its settings and the platform, and Aegis pins vertex and meshlet layouts to the
shaders, so committed imports would need a migration on every layout change, live in git next to
their source, and need reimporting by hand.

**What is fixed and what is not.** Everything written into committed files or save games (IDs, keys,
headers, value encoding, paths) is specified here and pinned by golden-file tests, because changing
it breaks existing projects. Everything the cache or the pak holds is regenerated and stays TBD.

## Terms

- **World:** the live runtime object (registry, systems, scripts, clock). Never a file; several can
  exist (edit, play, preview).
- **Scene:** an asset, entities serialized in a `.scene` file. Never live.
- **Prefab:** not a type; a scene used as a template.
- **Instance:** the entities a scene produced in a world, below the entity holding the instance.
- **Level:** not an engine type; the scene a game instantiates as a world's root.
- **Save game:** a snapshot of a world and the game state through the same serializer; user data, not
  an asset.

Verbs: *load* a file into a `Scene`, *instantiate* a `Scene` into a `World`, *save* a world or
subtree to a `.scene`, *snapshot* and *restore* save games. Avoid "map"; "layer" stays the
app-level `LayerStack`, so render and collision groups are channels or masks.

## Project layout

Decided 2026-10-22. The layout is user-facing and every project depends on it, so the names below
are fixed; anything not listed belongs to the user.

```
my_game/
├─ project.aegis                  project file: name, startup scene, settings, last engine version
├─ CMakeLists.txt                 a few lines: the engine, then aegis_add_game
├─ CMakePresets.json              from the template
├─ content/                       the only scanned folder: everything with an ID
│  ├─ models/helmet/
│  │  ├─ Helmet.gltf              source, as exported (its name is kept)
│  │  ├─ Helmet.gltf.meta         sidecar: ID, import settings, sub-asset table
│  │  └─ helmet.material          native asset: carries its own ID
│  └─ scenes/level_1.scene
├─ src/                           the C++ game module; optional
├─ config/                        reserved: committed settings that outgrow project.aegis
├─ plugins/                       reserved: packages with their own content/ and src/
├─ engine/                        recommended path of the engine as a submodule
├─ .aegis/                        local, never committed
│  ├─ cache/                      import cache and index; safe to delete at any time
│  ├─ editor/                     per-user editor state (imgui.ini, cameras; see editor.md)
│  └─ saved/                      what development runs write: save games, player data, input.json, logs, screenshots
├─ build/                         CMake build trees and exports (build/export/<preset>/<Name>/)
├─ .gitignore                     /.aegis/  /build/  /CMakeUserPresets.json
└─ .gitattributes                 * text=auto eol=lf, Git LFS patterns for binary content
```

- **A shipped game writes to the user's folders, not to `.aegis/saved/`:** it has no project folder.
  Each folder is named after the game's target (`GameModule::name`, `Examples`), so renaming the
  project file's display `name` orphans nothing, and is made on its first write (`paths::userData`,
  `paths::userState`, `paths::userCache`):

  | What           | Windows                            | Linux (default)                                                      |
  | -------------- | ---------------------------------- | -------------------------------------------------------------------- |
  | save games     | `%APPDATA%\<game>\saves\`          | `$XDG_DATA_HOME/<game>/saves/` (`~/.local/share/<game>/saves/`)      |
  | player data    | `%APPDATA%\<game>\saves\`          | `$XDG_DATA_HOME/<game>/saves/` (`~/.local/share/<game>/saves/`)      |
  | log            | `%LOCALAPPDATA%\<game>\logs\`      | `$XDG_STATE_HOME/<game>/logs/` (`~/.local/state/<game>/logs/`)       |
  | pipeline cache | `%LOCALAPPDATA%\<game>\pipelines\` | `$XDG_CACHE_HOME/<game>/pipelines/` (`~/.cache/<game>/pipelines/`)   |

  The log, `<game>.log`, holds the last run's messages, which also go to stderr; the run before is
  kept as `<game>.previous.log`. Without a folder's variable (or `HOME`) the game logs that and runs
  without what goes there. Development runs (Debug, Development, Release) keep `.aegis/saved/`,
  stderr and `paths::cache()/pipelines`. The launcher names the two folders the engine writes to
  (`AppDesc::saveFolder` and `pipelineCacheFolder`: `useDevelopmentProject` for a development run,
  `launchGame` for a shipped game and a `--pak` run); the engine has no fallback, so a run whose
  launcher names none saves no games and keeps no pipeline cache. The editor and `aegis-test` of a
  Shipping build are development runs too: they save into the project and keep the pipeline cache
  where the build knows its folders (`AEGIS_PROJECT_DIR`, `AEGIS_CACHE_DIR`).
- **The engine owns only these names.** Any other file or folder at the root (`docs/`, `tools/`,
  `tests/`, `screenshots/`, `README.md`) is the user's; the engine never scans, writes or deletes
  it. Unlisted names stay free; a reserved name is not created until it is used.
- **`content/` is the only folder the database scans.** Scenes, materials, models, textures and
  later scripts all live in it, in folders of the user's choosing. The name matches the engine's own
  `content/` folder (both are mounted the same way) and stays clear of the `aegis-assets` library
  and the `aegis.assets` module. Inside it, dot-files and dot-folders are skipped, and files no
  importer handles (`README.md`, `LICENSE.md`, `.blend`, `.psd`) get no sidecar and are no assets.
- **Sources go in as they are, and importing is automatic:** the scan gives every file an importer
  handles its sidecar, and the editor imports it and reimports on any change; there is no manual
  import step to forget. Native files (scenes, materials) are the asset and are edited in place.
- **`project.aegis` has a fixed name,** like Godot's `project.godot`: `--project <dir>` finds it
  without a search, a folder can't hold two, and renaming a game doesn't rename the file. It holds
  the committed settings in sections; `config/` takes sections over only when they outgrow one file
  (per-platform overrides, files tools rewrite often), a versioned migration like any format change.
  Today it holds the game's `name`, `version` and `icon` (a PNG in `content/`), and the `input`,
  `physics` and `cook` sections (`ProjectFile`, `aegis/engine/project_file.cppm`), and has no version of its
  own yet; a project without one has the defaults. The name is the window title and the icon the
  window's icon; on Windows `aegis_add_game` also reads the file at configure time and compiles the
  icon (converted by `tools/make_icon`), the name and an `a.b.c[.d]` version into `<Name>` and
  `<Name>-Editor`.
- **`CMakeLists.txt` is at the root,** where presets, `cmake -S .` and IDEs look. The engine does
  the work through `aegis_add_game`, so the file stays a few lines:

  ```cmake
  cmake_minimum_required(VERSION 4.5)
  project(MyGame CXX)
  add_subdirectory(engine)        # or AEGIS_ENGINE_DIR; find_package(Aegis) later
  aegis_add_game(MyGame SOURCES src/game.cpp PROJECT .)
  ```

  `src/` is optional in the format: a content-only project (once scripting exists) runs on a
  prebuilt player.
- **The engine is a subproject** (a submodule at `engine/`, `FetchContent` or `AEGIS_ENGINE_DIR`;
  [`0019-engine-is-a-subproject.md`](adr/0019-engine-is-a-subproject.md)). The editor links the
  game module ([`0007-engine-hosts-the-game.md`](adr/0007-engine-hosts-the-game.md)), so a prebuilt,
  installed editor can't load a game's types until game modules are DLLs, and an installed package
  of C++ modules makes the consumer rebuild their BMIs anyway. A submodule also pins the exact
  engine version; `project.aegis`'s engine version becomes a check. An installed package
  (`find_package(Aegis)`, defining the same `Aegis::Engine`) can come with DLL game modules. The
  export is `cmake --install` of a Shipping build: one folder per game under
  `build/export/<preset>/`, or one game's alone with `--component <Name>` (`games/README.md`,
  "Shipping a game").
- **`.aegis/` is everything local:** `cache/` is regenerated and "clear cache" deletes only it;
  `editor/` and `saved/` aren't disposable, so they live beside it. A shipped game writes to the
  user's folders instead (see the shipped game's folders above).
- **The template's `.gitattributes`** keeps the files the editor writes LF on every platform, so
  sidecars and scenes don't show line-ending diffs on Windows, and lists binary content for Git LFS,
  the normal choice for a game project (not chosen for the engine repository, see below).
- **Paths are case-sensitive on every platform,** Windows included. The database rejects two paths
  that differ only in case, and importers check that every referenced file (e.g. a glTF's texture
  URIs) matches the case on disk, so a mismatch fails on Windows too instead of only on Linux. Paths
  are relative to `content/`, with `/` (`assets.id("models/helmet/Helmet.gltf")`): nothing outside
  it is an asset, so the prefix would carry nothing. Engine content is named through constants; if
  it is ever named by path, paths get a mount prefix (Unreal's `/Game/` and `/Engine/`).
- **Lowercase snake_case** is the convention for engine folders and files the editor creates; it is
  not enforced on imported files, whose names other files (a glTF's URIs) may depend on.
- **Engine content** (default textures, the checker texture, the default cube, a sphere and a plane of its size, the PBR and unlit templates, the neutral color lookup table) is a
  content folder in the engine repository, with normal sidecars and native files, mounted read-only
  next to the project and cooked like project assets. Code names its assets through constants
  (`assets::engine::white`); there are no reserved or special IDs. Its `editor/` folder holds what only the
  editor needs (the sky of its previews, `assets::engine::previewSky`, which `tools/make-preview-assets.py` writes with the
  sphere): the cook takes nothing from it unless an asset of the game names it.

### Sample project

The examples, `aegis-test`'s scene checks and the device tests share one sample project,
`aegis-samples`. It is a separate repository, because sample assets are large and the engine
repository should stay small, and is checked out as the submodule `games/examples/project/`. It replaces
`aegis-assets`, whose name also clashes with the `aegis-assets` library target (#180).

- **A project like any other.** It follows "Project layout": `project.aegis` once it needs settings,
  today's asset folders under `content/`, sorted by kind (`models/` with one folder per model, its
  files as exported; `materials/`, `environments/`), scene files under `content/scenes/` (today's
  `Scenes/`, which holds the examples; stress scenes in `stress/`, `aegis-test`'s in `tests/`), and
  the template's `.gitignore`. Folders the samples create are snake_case. The models' README
  screenshots move out of `content/` to a root `screenshots/`. One project for all examples, not one
  each: Sponza, the helmets and the sky are shared, and the examples become scenes in it.
- **Later, with its code:** the Examples game's `src/` and root `CMakeLists.txt` move into the
  sample repository (#167 or later), and the engine `add_subdirectory`s it when it is checked out;
  its `CMakeLists.txt` skips adding the engine when `Aegis::Engine` exists. The samples then test
  the layout and the subproject integration from outside the engine tree.
- **Sidecars are committed** in the sample repository, as in any project. IDs are random, so a
  sidecar that isn't committed gets a new ID on every clone, and scenes reference assets by ID.
- **Opt-in.** `.gitmodules` sets `update = none` for it:
  `git clone --recurse-submodules` fetches the libraries but not the samples, and
  `git submodule update --init --checkout games/examples/project` fetches them. The submodule pin ties every
  engine commit to the sample commit it was tested with.
- **Full history, not shallow** (#327): it is barely larger than the pinned commit alone (86.5
  against 86.1 MiB in November 2026), and a shallow copy can't be a `--reference` for worktrees and
  answers history questions (`git merge-base --is-ancestor <pointer> origin/main`) wrongly.
- **The engine never needs it.** The libraries, engine content and unit tests build and pass
  without it. CMake builds the examples and registers the device tests that load sample assets only
  when the samples are checked out and the engine is the top-level project; otherwise it prints how
  to opt in. An engine added through `add_subdirectory` never builds the examples.
- **The project root is a run-time input** (`--project`, #132's lookup order). The samples' path,
  fixed at configure time, is only the development default for the examples and `aegis-test`.
  Engine content stays in the engine repository and is mounted next to whichever project runs.
- **Opted in where the samples are needed:** CI (the device tests), and `tools/init-submodules.sh`
  with the `SessionStart` hook, so worktrees and agent sessions have them.

Not chosen: Git LFS in the engine repository (storage and bandwidth quotas, which every CI clone
draws on); downloading an archive at configure time (the pin moves into CMake, and sidecars can't be
edited and committed in place); a copy of the assets per example (shared assets duplicated).

## Identity

**`AssetId` is one `std::uint64_t`** for every asset and every part of a file (a glTF's meshes,
materials, textures): random for a file, derived from it for a part. In files it is exactly 16 lowercase hex digits, leading zeros included;
anything else is rejected on read.

- **64 random bits.** IDs are made on any machine without coordination; at 100,000 assets a
  collision has odds of about 3 × 10⁻¹⁰ (Godot uses 63 bits). 64 bits compare in one instruction and
  hash as they are. The scan and the cook reject duplicates, so a collision can't go unnoticed.
  A file's ID is generated with a `std::mt19937_64` seeded once from `std::random_device`.
- **Sub-assets get their own IDs,** not a sub-index next to the file's ID, so a reference is one ID
  whatever it points to. The importer derives the ID of a new part from the file's ID and the part's
  key, `XXH3_64(le(fileId) ‖ key)`, seed 0, the key as its escaped UTF-8 bytes, and records
  `key → id` in the sidecar. Every machine and branch that meets the same new part writes the same
  line, so merges are clean and a sidecar someone forgot to commit gives nobody other IDs (Unity
  derives model sub-IDs from hashes for this reason). Once recorded, an ID is data and is never
  recomputed. The table lists every part, so the scan finds a part by its ID without importing its
  file. The function is pinned by a test with known outputs, like the entity ID derivation.
- **The ID lives in the file when Aegis owns the format, in a sidecar when it doesn't.** One native
  file is one asset, so moving or committing it can't lose its ID (Unity's classic missing-`.meta`
  bug). Foreign files get `<file>.<ext>.meta` (full name plus `.meta`, so `Helmet.gltf` and
  `Helmet.png` don't collide); a `.slang` or `.lua` asset gets one too. The sidecar picks the
  importer; the extension only gives the default.
- **Duplicates are rejected:** a copied file brings its IDs along, and the scan gives the copy new
  ones, its parts' derived again from its new ID; the editor's "Duplicate" writes new IDs directly.
- **External images are their own assets.** A glTF that references an image file by URI references
  that file's `Texture` ID, resolved through the database relative to the model's folder; only images
  embedded in the model (data URIs, `.glb` buffers) are its sub-assets. One PNG then has one ID and
  one set of import settings, however many models and materials use it, and loads once (Unity,
  Unreal and Godot do the same). The model importer records the usage its materials imply (color or
  linear data) and warns, naming both files, when the image's settings disagree (a normal map
  imported as sRGB); the image's settings win, and the editor will offer to fix them. An image used both ways is imported once per setting
  only on request (not built). An image that isn't a texture asset of the same root is left out of
  its materials with a warning.
- **Files only another file can read are no assets.** A glTF's `.bin` buffers are bytes whose
  meaning is in the glTF's accessors: nothing references, loads or configures them alone, so they
  get no sidecar and no ID. They are dependencies of the model's import, part of its cache key, and a
  change to one reimports every model that reads it. The test for a file type: it is an asset if it
  means something on its own, can be shared or has settings.

```json
{
  "id": "a3f09c2e4b1d7788",
  "importer": "gltf",
  "importerVersion": 1,
  "settings": { "upAxis": "Y", "handedness": "Right", "scale": 1.0, "strictNames": false },
  "subAssets": {
    "StaticMesh/Helmet/0": "1f6b2c0d93ae5547",
    "Material/HelmetMat": "c4d8e1a07b2f9036",
    "Texture/Helmet_normal": { "id": "08e3f5b6a1c47d29", "settings": { "srgb": false } }
  }
}
```

The sidecar's `id` is the file's main asset (a glTF's `Scene`, a PNG's `Texture`).

An audio file's `settings` can say `"streamed": true` (written only when true), which makes it a
streamed clip: the clip keeps the file's bytes and each sound decodes them as it plays, so a
three-minute track costs its few MB of Ogg instead of 69 MB of samples, and starts without a
whole decode. With an audio device that decode runs on the audio thread: set it for a music track or
two, and leave short effects decoded. The import cache's key leaves it out, since the entry's bytes
don't depend on it.

**Sub-asset keys** match parts across reimports. Names come from the DCC tool, so a bad name never
rejects a file; it warns.
- A key is `<Type>/<name>`, plus `/<index>` for parts that are positions inside another part (a glTF
  primitive: `StaticMesh/<mesh name>/<primitive index>`).
- Embedded images use their glTF image name; a glTF skin is `Skeleton/<skin name>`, a glTF animation
  `AnimationClip/<animation name>`.
- A duplicate name gets `#<n>` by order of appearance (`Cube`, `Cube#1`), and an unnamed part is
  `#<index>` among its type (`Texture/#3`). References to both follow file order until the parts are
  renamed, which one warning per file says, with how many parts of each type it is about.
- `\`, `/` and `#` inside a name are escaped with `\`.
- The import setting `strictNames` turns the warning into an error.
- Entries for removed parts stay in the table, so a part that comes back keeps its ID.
- A part renamed in the source gets a new key and a new ID, and references to the old one fall
  back. Editing the old entry's key to the new name by hand keeps its ID. Nothing matches renames
  automatically: guessing by content or position goes wrong too easily.
- **A model's entities** are keyed the same way, as `Entity/<node name>` (`Entity/#root` for the
  root, plus `/<index>` for the entity of one primitive of a mesh with several, and
  `Entity/#pose/<skeleton name>` for a skeleton's own Pose entity when several skeletons share a node).
  A skinned model's joints get no entity (`serialize::modelScene`). Their IDs are the
  local entity IDs of the model's scene, derived like parts' and kept in the same table so they
  survive reimports; they are no assets, so the database leaves them out.

**Settings per part** (#244): an entry is the part's ID, or `{ "id", "settings" }` with the settings
a standalone asset of that type has, so an embedded image's color space (and later its size and
compression) is set in the model's sidecar like an external image's in its own. An embedded image
defaults to the usage its materials imply (base color and emissive sRGB, the others linear); the
model owns it, so nothing can disagree. Meshes and materials can take settings the same way later.
Extracting a part to a file of its own ("Extract material", "Extract textures") keeps its ID and
marks its key as extracted; it is an idea, not planned (#245).

**Sockets per skeleton** (#738): a skeleton part's entry can also hold its sockets, named attachment
points that a `JointAttachment` follows by name (`socket`) instead of repeating a joint and an
offset:

```json
"Skeleton/Fox": {
  "id": "35e129819b99264f",
  "sockets": [
    { "name": "Hat", "joint": "b_Head_05", "translation": [3, 13, 0], "rotation": [-0.70710677, 0, 0, 0.70710677], "scale": [28, 28, 28] }
  ]
}
```

- They are authored data, not import data: the skeleton's loader (`prepareSkeleton`) copies them
  from the sidecar onto the loaded `Skeleton`, so a socket edit needs no reimport, the import cache
  never holds them, and the pak gets them with the sidecar it stores beside the model. A changed
  sidecar reloads the model and its loaded parts like a changed model file.
- `writeSidecar` keeps them in their order and leaves out offsets that are the identity. Each
  offset is an array on one line and a rotation is `[x, y, z, w]`, as in scene files (the example
  puts the whole socket on one line to save room). A part without sockets stays its bare ID.
- A socket name repeated within a skeleton: the first is read, with a warning. A socket whose joint
  the skeleton lacks warns once per attachment, and the attachment stays where its Transform puts it.
- They sit under the part's key, so the sockets of a skin that a reimport removed stay, like its
  ID, and come back with it.

**Markers per animation clip** (#1264): a clip part's entry can also hold its markers, named moments
of the clip in seconds from its start (a foot landing, the moment a magazine is in):

```json
"AnimationClip/Walk": {
  "id": "13f8e274af63faeb",
  "markers": [
    { "name": "RearRight", "time": 0.694 }
  ]
}
```

- They are authored data kept like the sockets: the clip's loader (`prepareAnimationClip`) copies them
  from the sidecar onto the loaded `AnimationClip`, so the same holds for edits, reimports, the import
  cache and the pak.
- Markers may share a name or a time. The sidecar keeps the order they were written in (`writeSidecar`
  gives each value a line of its own); the loaded clip has them sorted by time.
- A time that is missing, negative or not a number fails the sidecar (`DecodeFailed`). A marker past
  the clip's end stays in the sidecar, since a longer export may come back, and is left out of the
  loaded clip with a warning.

**Finding an asset by ID** goes through an index, the one place paths exist:
- *Development:* the database scans `content/` and the engine content, reading sidecars and native
  headers into `ID → path (+ key)`. It keeps the index in `.aegis/cache/index` with each file's
  modification time and size, so a later start rereads only changed files. The editor rescans about twice a
  second (`AssetDatabase::rescan`, walked on a worker and applied on the main thread, which compares each source's and sidecar's stamp with the scan before and
  reports the sources changed, added and removed) and adds a file it wrote (`addFile`), so its own writes are no
  change. A removed and an added source with the same main ID (a source moved or renamed with its sidecar, or a
  native file) is a move (`SourceChanges::moved`): the index takes the new path and the IDs stay. Files that are no
  asset source (a glTF's `.bin`) are stamped too, in memory only, and reported as `SourceChanges::files`. Every entry
  carries its asset type: from the sidecar's importer, the sub-asset key prefix or the native header.
- *Shipping:* the cook writes a sorted ID table into the pak; no scan. Godot
  (`uid_cache.bin`), Unity (`Library/`) and Unreal (`AssetRegistry.bin`) do the same. The pak
  (`assets::PakWriter` and `assets::PakStore`, `aegis/assets/store/pak.cppm`, which has the layout) is one
  `<Name>.pak` beside the executable: a header, the entries sorted by ID (each with its type, root, path
  hint, key, its file's sidecar and its blobs), a sorted `{root, path, key}` table so lookups by path work
  as in development, a blob table and a string block, then the blobs, uncompressed and 16-byte aligned.
  A blob is what the import cache's entry holds (a model file's `model.json` followed by its mesh blobs
  and its embedded images' texture blobs, a texture's KTX2, an audio clip's or a native file's bytes);
  a model's parts have entries without blobs. Named blobs outside any root (`project.aegis`) sit in the
  path table under root `meta`. The tables are read once at open; each blob is a positioned read of its
  own, so any worker may load.
- The index (where every asset is) is separate from the library's cache (assets now loaded). An
  unknown ID is an error naming the ID and the reference's path hint, if any.

## Native files

JSON (see "Formats and libraries") with a common header:

```json
{
  "type": "Material",
  "id": "5b0e17d2c94af3a1",
  "version": 1,
  "template": "d569ac68e5f612cb",
  "alphaMode": "mask",
  "cullMode": "none",
  "parameters": { "roughness": 0.4, "albedoMap": "08e3f5b6a1c47d29" }
}
```

A material's optional `alphaMode` (`opaque`, `mask`, `blend`, `additive`, `premultiplied`) and `cullMode`
(`back`, `none`, `front`) pick its variant; each is written only when it is not the default (`opaque`,
`back`). Three alpha modes blend: `blend` covers what is behind by its alpha, `additive` adds its color scaled by
its alpha (a glow), and `premultiplied` expects a color already multiplied by its alpha, which the shader does
not do. All three are lit; a pure glow uses the unlit template, whose alpha is its map's. `template` names the PBR
(`d569ac68e5f612cb`) or the unlit template (`5a02a4a93dfb6c8d`) of the engine content. A glTF material's `BLEND` is `blend`.

A PBR material's `emissive` color stays between 0 and 1; `emissiveStrength` (1 when left out) multiplies it and its map,
so 8 glows far brighter than white and blooms. The unlit template's `intensity` (1 when left out) does the same for its
`color`. A glTF material's `KHR_materials_emissive_strength` becomes its `emissiveStrength`.

- **The header decides, the extension is for people:** the loader dispatches on `type` through the
  type registry; extensions are plain words (`.scene`, `.material`) for the browser and git.
- **`version` is per file type,** and every registered component type has its own version too. A
  file lists the component types it uses once in its header (`"types": { "PointLight": 2 }`), not on
  every entry.
- **Migrations form a chain:** each type registers one upgrade per version, from n to n + 1, run on
  load until the current version. A version newer than the engine knows is an error. A file type's
  chain is a `serialize::FileMigrations` that `serialize::upgradeFile` runs before the keys are checked
  (material files: `materialMigrations`, empty until version 2); a component's runs through its `reflect::TypeInfo`.
- **No engine version in asset files:** it would decide nothing the type versions don't, and every
  save after an engine update would change a line in every file. The project file records the
  engine version that last opened the project, for a warning when an older engine opens it.
- **References are `AssetId`s.** A path may sit next to one as a hint for diffs; nothing resolves
  through it.

**Registry names** are the keys of every file, so they follow the C++ names and stay explicit:
types in PascalCase, fields in camelCase without the `m_` prefix, enumerators as in the code. Aliases
for renamed types and fields exist before the first file is saved.

## Scene files

```json
{
  "type": "Scene",
  "id": "9d41c7e0a25b6f18",
  "version": 1,
  "types": { "Transform": 1, "MeshRenderer": 1, "SceneInstance": 1 },
  "entities": [
    {
      "id": "1c5e09b7f3a8d264",
      "name": "Helmet",
      "children": ["7a21e4c90d3b5f86"],
      "components": {
        "Transform": { "position": [0, 0, 1.5], "rotation": [0, 0, 0, 1], "scale": [1, 1, 1] },
        "MeshRenderer": { "mesh": "1f6b2c0d93ae5547", "material": "c4d8e1a07b2f9036" }
      }
    }
  ]
}
```

- **A flat list of entities, sorted by local ID,** like the ECS. Reparenting an entity changes only
  the two `children` lists involved.
- **`children` is the only hierarchy data** and holds the sibling order. The parent is derived on
  load, and the loader rejects an entity listed twice, a missing ID or a cycle.
- **Local IDs are random 64-bit IDs,** so two branches adding entities can't collide on merge.
- **World entity IDs:** a world's root scene keeps its local IDs, so an entity's ID in a level file
  is its ID in the running world. Entities of an instance derive theirs from the world ID of the
  entity holding the instance: `XXH3_64(le(holderId) ‖ le(localId))`, seed 0, both values as
  little-endian bytes, chained for nested instances. A script-spawned instance's holder is a new
  entity with a random ID, so its entities derive like any other. The function is pinned by a test
  with known outputs: changing it would break save games and overrides.
- **Save games are full snapshots** of a world (entities by stable ID, components with their state
  fields, the clock) with the game state (see "Save game files"), versioned and migrated like
  scenes, so they survive game updates. A snapshot doesn't pick up level content added by an update in places the player already saved; a missing
  asset falls back to the defaults with a warning.

**Scenes are prefabs.** There is no prefab type (Godot's model). An imported glTF is a scene too, so
levels, prefabs and models share one call, `instantiate(world, scene, parent = none)`. The entity
holding an instance carries `SceneInstance { AssetRef<Scene> scene; }`. A holder whose scene has failed to
load fails the load; one that names no scene (which older editors could save), or whose scene fails later in the
background, stays empty, with a warning.
1. A level is instantiated into an empty world; switching levels clears the world (or makes a new
   one). The project file names the startup scene; which scenes are levels is down to folders or tags.
2. **Nothing world-level outside entities.** No scene settings section: sky, gravity and the active
   camera are components. For singletons the first wins and duplicates warn.
3. **Overrides** (#142): `(localId, component, field) = value` entries next to the instance, in the
   holder's `"overrides"`, grouped by the entity's local ID and then by component like `"components"`:
   `"overrides": { "7a21e4c90d3b5f86": { "PointLight": { "intensity": 300 } } }`. Their types are in the
   header's table and go through migrations like whole components. Instantiating applies the child
   scene, then the overrides. They reach only the entities of the instance's own scene (a nested holder
   included), not those of the instances it holds, and only component fields (no names or scripts). An
   override whose entity or component is gone from the child scene is skipped with a warning and kept;
   one whose field is gone from its type fails the load, as a component's would. A SceneInstance cannot
   be overridden.
4. **Unpack** copies an instance's entities into the parent scene and drops the link and its
   overrides; one level, so the instances it holds stay instances.
5. **Cycles** fail at load with the chain in the error; the editor refuses to create them.

## Save game files

```json
{
  "type": "SaveGame",
  "id": "0000000000000000",
  "version": 2,
  "types": { "Ball": 1, "RunState": 1, "SceneInstance": 1, "Transform": 1 },
  "time": { "elapsedSeconds": 12.5, "frame": 750, "steps": 749, "stepRemainder": 0.004, "timeScale": 1 },
  "gameState": { "RunState": { "level": 3, "score": 1200 } },
  "entities": [
    {
      "id": "3b0f5e2a9c1d4e77",
      "name": "Ball Prefab",
      "children": ["8c2d41f07e9a3b15"],
      "components": { "SceneInstance": { "scene": "5d2c8e41a7f09b36" }, "Transform": { ... } }
    },
    {
      "id": "8c2d41f07e9a3b15",
      "name": "Ball",
      "children": [],
      "components": { "Ball": { "mass": 2, "velocity": [0, -3, 0] }, "Transform": { ... } },
      "member": { "holder": "3b0f5e2a9c1d4e77", "localId": "7a21e4c90d3b5f86" }
    }
  ]
}
```

`serialize::snapshot` captures a running world and the game state as a `SaveGame`, `writeSaveGame` and
`parseSaveGame` turn it into this file and back, and `serialize::restore` brings it back into an empty
world. Where save games live and how a game asks for one is the engine's (#719).
- **Written like a scene file,** with its own type and layout version (`saveGameVersion`, upgraded
  through `saveGameMigrations`) and the same types table, so component migrations upgrade a save
  game too. The ID is zero: a save game names no asset.
- **`time`:** the world's elapsed time, frame and fixed step counts, the time gathered towards the
  next fixed step and the time scale. A restore sets them all; unlike a scene load, the time scale
  comes back as saved.
- **`gameState`** (since version 2): each type registered with `scripting::registerGameState`, by name,
  with every field as a component's, state fields or not, since no scene file has the others. Player
  data is left out: a best time must not go back with an old save game. A restore sets the fields of
  the engine's own instances last, once the entities exist, so a restore that fails leaves the game
  state alone. A field the file lacks gets its default; a type the file lacks stays as it is, and so
  does all game state for a file from version 1. The game's `setupWorld` still sees the game state
  from before the load; scripts see the loaded one from their `onCreate` on.
- **`entities`:** every entity of the world, sorted by stable ID, as a scene file writes them but
  with their state fields. Unlike a scene file it holds the entities of scene instances, written
  whole (not as differences from their scene): each has `member`, the stable ID of its holder and
  its local ID in the holder's scene, and `children` lists every child, members included. A holder
  keeps its `SceneInstance` and overrides; a restore never instantiates its scene again, since its
  members are in the file. A holder whose scene was still pending has `"pending": true`, and its
  entities are created once the scene has published.
- **Before a snapshot,** each system writes the live state it keeps outside components (a dynamic
  body's velocity) into state fields (`System::onSnapshot`).
- **Not saved:** events and the commands scripts queued (`World::defer`); whoever snapshots picks
  the moment. Scripts get `onCreate` again after a restore, as after a scene load, so a script keeps
  in state fields what its `onCreate` must not redo.
- **Strict like a scene file:** a type or field the game no longer registers fails the load, game state
  too, before the world is touched; a missing asset falls back with a warning. A restore into a world
  with entities fails (`NotEmpty`), and a failed restore leaves nothing behind.

## Player data files

```json
{
  "type": "PlayerData",
  "id": "0000000000000000",
  "version": 1,
  "types": { "Progress": 2 },
  "fields": {
    "level": 3,
    "bestSeconds": 41.5
  }
}
```

What a game keeps between its runs (a best time, the player's settings, which the engine registers
itself as `PlayerSettings`): one file per type registered with `scripting::registerPlayerData`,
`<type>.json` beside the save games. `serialize::writePlayerData` and `readPlayerData` turn one object
into this file and back; the engine reads the files when a run or a play in the editor starts and
writes one when a script asks (`Script::savePlayerData`).
- **Written like a component in a save game,** state fields included, with its own type and layout
  version (`playerDataVersion`) and the one type in the types table. The ID is zero.
- **Lenient, so a player keeps their file across versions of the game:** a field the file lacks keeps
  its default, and one the type doesn't have is skipped with a warning. An older version of the type
  goes through its migrations, and a type without a file under its name tries its earlier names. A
  newer version of the type fails, since its fields may mean something else: raise the version only
  when a field's meaning changes, not to add one.
- **A file that doesn't read** gives the defaults, with a warning naming the file and line. It stays
  until the next save replaces it.

## Input bindings file

```json
{
  "actions": {
    "Jump": ["J", "GamepadA"]
  },
  "axes": {
    "MoveY": [
      {
        "axis": "GamepadRightY",
        "scale": -1
      }
    ]
  }
}
```

The inputs the player gave the project's actions and axes: `input.json` beside the save games, in the format of the
project file's `input` object (`writeInputBindings`, `readInput` in `aegis.project_file`). No player data can be named
`input`.
- **Only what differs from the project's,** each action or axis with its whole list, so a change to the others in the
  project file reaches the player. When nothing differs any more, or a script resets the bindings, the file is removed.
- **Lenient by entry:** an action or axis the project no longer has, or one that names an input this build doesn't know,
  is skipped with a warning and keeps the project's inputs; the next change writes the file without it. A file that
  doesn't read otherwise is ignored with a warning, and stays until the next change or reset. Its
  dead zone, if someone writes one, is ignored: that stays the project's.
- **The runtime's alone:** it is read at the start and written at the safe point after a script changes a binding
  (`Script::setActionBindings`, `setAxisBindings`, `resetInputBindings`), but not in the editor (`editor.md`,
  "Worlds and play-in-editor").

## Values

Chosen for readability and for catching mistakes, independent of the math library:
- **Vectors and colors** are JSON arrays. Colors are linear; the editor's color picker converts to
  and from sRGB.
- **Rotations** are quaternions, `[x, y, z, w]` (glTF's, Unity's, Unreal's and Godot's order).
  Euler angles exist only in the editor.
- **Units:** meters, radians, seconds. Degrees exist only in the editor. Centimeters would not add
  precision (floats are relative: at 1 km the spacing is about 0.06 mm in any unit), and physics
  engines are tuned for meters; large worlds need doubles or origin rebasing instead.
- **Coordinates:** right-handed, Z-up. Importers convert at import time, per import settings (up
  axis, handedness, scale), baked into the data: every node transform changes basis
  (`T' = C · T · C⁻¹`), and a handedness change also flips the triangle winding. glTF is Y-up and
  right-handed by its spec; the settings matter for OBJ and future formats.
- **Enums** by name; **floats** as the shortest text that round-trips.
- **Asset references** as the asset's ID, 16 lowercase hex digits; `null` for none.
- **Entity references** (`EntityRef`) as the entity's stable ID, written like an asset reference's;
  `null` for none. The ID is kept when its entity is gone: the field then finds nothing.

## Asset types

The C++ type name is the asset type: the registry name, the header's `type` and the sub-asset key
prefix. `…Data` names CPU import data (`ImageData`, `MeshData`, `ModelData`); the plain name is the
runtime asset an `AssetRef<T>` points to. Components are named for their role, not after the asset
they hold.

| Type | From | Notes |
|---|---|---|
| `Texture` | `.png` `.jpg` `.hdr`, later `.ktx2`, or an embedded image | 2D and cube; sidecar (or the model's entry) holds sRGB, mips, sampler |
| `StaticMesh` | sub-asset of `.gltf` `.glb` `.obj` | vertices, indices, meshlets; a skinned mesh's vertices also carry four joints and weights each (`MeshData::skinWeights`) |
| `Skeleton` | sub-asset of `.gltf` `.glb` (a skin) | joints in palette order (a parent first): name, parent, bind pose, parent offset (the non-joint nodes between a joint and its parent), inverse bind matrix and the radius of their weighted vertices; read from the model's import, no device |
| `AnimationClip` | sub-asset of `.gltf` `.glb` (an animation) | duration and channels: the target node's name, the property (translation, rotation, scale), the interpolation (step, linear, cubic spline) and the keys as the file stores them, node-local; read from the model's import, no device; its markers come from the sidecar |
| `Material` | `.material`, or a glTF sub-asset | parameter values for a template (today's `MaterialInstance`) |
| `MaterialTemplate` | `.template` in engine content (PBR, unlit) | its surface shader and parameter list, checked against the shader's reflected block (`shaders/modules/README.md`); no project templates until game shaders are content (#372) |
| `Environment` | `.hdr` with the environment importer (the `.hdr` default) | sky cube, irradiance, prefiltered maps |
| `Scene` | `.scene`, or a glTF/OBJ import (the file's main asset) | entities; also prefabs and models |
| `AudioClip` | `.wav` `.ogg` (Vorbis), the `audio` importer | the file's bytes kept unchanged in the cache, decoded into memory (32-bit float, the file's rate and channels) by `audio::decodeClip` on load, or kept as they are by `audio::openClip` if the sidecar says `streamed`; no fallback, a missing clip is silent |
| `UiDocument` | `.ui` | a control tree as data (`serialize::UiDocument`), checked against the registered controls; a `UiCanvas` instantiates it, and the engine's loader is registered by `registerUiAssetLoaders` (`aegis.game`); format: [`game-ui.md`](game-ui.md) |
| `Theme` | `.theme` | style properties per control type and variation (`ui::Theme`); its loader requests the fonts and textures it names; format and properties: [`game-ui.md`](game-ui.md#themes-theme) |
| `Font` | `.ttf` `.otf`, the `font` importer | the file's bytes read into `ui::Font` (metrics and a signed-distance glyph atlas), on a worker for a request (#770); a broken font falls back to the engine content's Inter |

- A glTF needs no runtime `Model` type: it imports as a `Scene` with mesh, material and texture
  sub-assets. `ModelData` exists only inside the importer.
- The BRDF LUT doesn't depend on the environment: it is engine content (or renderer-owned), not part
  of `Environment`.
- Environment baking needs the GPU (`render_passes::Ibl`). The engine hands it to the GPU assets as
  `GpuAssetsDesc::bakeEnvironment`, so loading assets doesn't link the render passes. It stays at
  load time for now and can move into the editor's import later; the type doesn't change. The baked
  maps are not cached: every load bakes again, without the CPU waiting for it (#783, under *Upload
  budget* below).

**Not assets:** the project file, save games and editor settings (user data), engine shaders (built
from `shaders/`), C++ scripts (attached by registered name).

**Later, with their features:** `Shader` (`.slang`, compiled by the asset pipeline: #372),
`Script` (a VM language, with a sidecar), `Font` (`.ttf`, to an atlas),
`InputMap` (`.input`, from `KeyBindings`).

## Code structure

- **Import** (CPU, no rhi, no scene): source bytes → `ImageData`, `ModelData`, `TextureData`. Tested with doctest.
  The decoders are a library of their own, `aegis-assets-import` (module `aegis.assets.importers`,
  `aegis/assets/import/`): glTF and OBJ import, image decoding, mesh preprocessing and CPU mips, the only target
  that links fastgltf, tinyobjloader, stb_image, meshoptimizer and MikkTSpace (`tools/check-confined-uses.sh`).
  The import cache reaches them through one seam, **`assets::Importer`** (`aegis.assets.store`'s `:importer`:
  `importModel` and `importTexture`), whose one implementation is `assets::importer()`. Everything else, the
  data types they produce included, stays in `aegis-assets-data` and `aegis-assets-store`, so a shipped game, which
  passes no importer, links no decoder.
- **Database** (CPU, development builds): scans the project and engine content, owns sidecars, the
  index and the import cache.
- **Store** (`assets::AssetStore`, `aegis.assets.store`): where the library finds an asset by ID and reads
  its imported data (`ModelData`, `TextureData`, audio bytes) and its native files' bytes. The development
  store (`assets::ProjectStore`) is the database plus the import cache; a shipped game's is the pak (#747).
- **Library** (`AssetLibrary`, runtime): `load<T>(AssetId)` → `AssetRef<T>`, deduplicated by ID,
  creating GPU objects from imported data. It reads every asset through its store: the project
  (importing on a miss) or, in a shipped game, the pak.
- **Who creates the store:** the launcher, not the engine. `AppDesc::assetStore` is a factory
  (`AssetStoreFactory`) that `Engine::create` requires and calls with the folders it picks
  (`AssetLibrary::Sources`); the game's launcher (`launchGame`, and `cookMain` for `<Name>-Cook`)
  and `aegis-test` give it `openProjectStore`, the development store's, and a shipped game's gives the pak's (`useCookedPak`, for the
  runtime flavor of a Shipping build: `LaunchFlavor::shipped`). The importer is a
  launcher parameter too: `aegis/launch/main.cpp` passes `&assets::importer()` to `runGame` /
  `editor::runGame` / `runCook` (null in a shipped game, which links no importer),
  which hand it to `openProjectStore` (a `ProjectStore` or `ImportCache` without one fails a miss with
  `FileNotFound`); the game's code never chooses it. The launcher also reads the project file and hands it over
  parsed (`AppDesc::projectFile`), so the engine reads no file of its own; `--dump-asset` opens its own read-only
  `ProjectStore`, without an importer, in the launcher.

**`AssetRef<T>`**, not `AssetHandle` (`…Handle` means a pooled rhi resource): the ID plus a shared
slot `{state, T}`, pending, ready or failed. The serializer writes only the ID, and the cook step finds
dependencies through `AssetRef` fields in the registry. References are hard (they load with their
owner); soft references, loaded on demand, are a later extension. A **load** returns a ready or failed
slot; a **request** returns at once and the asset is **published** into its slot later, at a safe point
(see "Requests" below). The slot lets a request publish and a hot reload swap contents.
- **Pending:** skip the draw; during a hot reload, keep drawing the old contents. A placeholder for a
  frame or two would look like flicker. A slot reserved pending (`AssetCache::reserve`) that a fill
  readies later is reported by `AssetLibrary::takeReadied`: the engine then reads the worlds' static
  sets again (for a mesh or material), a collider waiting for its collision mesh gets its body, an
  `AudioSource` waiting for its clip starts, and a pending `Sky` is lit by the default environment
  meanwhile. A `Sky` that names no environment keeps none, in the world and in its scene file, and is lit
  by the default environment too (`skyEnvironment`, `aegis/render_bridge/`).
- **Failed or missing:** a loud fallback from engine content, logged once: the default cube for a
  mesh, a magenta and black checker for a texture, the default material with that checker for a
  material.

### Working with it today

- **Where things live:** `aegis::AssetLibrary` (`aegis/asset_library/asset_library.*`, target
  `aegis-asset-library`) loads assets by `AssetId` and caches them by ID; components store
  `AssetRef<T>` (`MeshRenderer`, `Sky`). It finds and reads assets through its `assets::AssetStore`
  (`AssetLibrary::store()`), in development the one `openProjectStore` opens (`assets::ProjectStore`, `AssetLibrary::projectStore()`),
  whose `assets::AssetDatabase` scans two roots: the project content (`paths::projectContent`, the samples for now, the
  only project folder scanned; dot-files and dot-folders are skipped; `AssetStore::projectRoot`) and the engine content
  (named in code as `assets::engine::white`, ...; `AssetStore::engineRoot`). Nothing but the development store and the
  editor reads an asset's file by its path or uses the `ImportCache`: native files are read with `AssetLibrary::read(id)`
  (`AssetStore::read`), the material templates by their IDs (`loadEngineTemplates`), and the UI's default font is the
  engine's font asset (`assets::engine::defaultFont`), which the engine gives `ui::ControlTree::setDefaultFont`. The
  editor's operations (rescan, `addFile`, a model's new parts, sidecar writes, a model's dependencies for hot reload,
  `--dump-asset`'s `ProjectStore::dump`) are the development store's: with another store
  `projectStore()` is null, `rescan` and `addFile` fail with `Unsupported`, and the rest do nothing.
- **Asset types and their loaders:** each asset type (a C++ type with `static constexpr std::string_view
  assetType`) loads through the asset loader registered for it in the library's `AssetCache`
  (`aegis/asset_library/asset_cache.cppm`): `load` makes the asset from its ID, `fallback` is what a failed one
  holds. The library registers the engine's types that need no device (`Material`, `AudioClip`, `CollisionMesh`,
  `Skeleton`, `AnimationClip`, `Scene`) and needs no device itself, so its importers don't import `aegis.rhi` through it, a game
  included (it imports only `aegis.game`). The GPU types
  (`Texture`, `StaticMesh`, `Environment`, `Model`) come from `registerGpuAssets` (`aegis/asset_library/gpu/`, module
  `aegis.asset_library.gpu`), which the engine calls with its device: it creates the `DefaultAssets`, registers their
  loaders, which build on the library's bookkeeping through `AssetLibrary::loaders()` (`AssetLoaderContext`: a model's
  sidecar and parts, a part's owner), and gives the library its material templates (`templates()`), the fallback
  material's look, the black default environment, the upload budget and the device's idle before a reload. A new type
  is one `AssetLibrary::registerLoader<T>` call
  (a game makes it in its `onStartup`), then `load<T>(id)`. `resolve` requests every `AssetRef` field of a component
  or script through its asset type's loader (`reflect::FieldInfo::assetSlot`, `AssetCache::requestSlot`), so a field
  of a new type loads from a scene file like the engine's; the canvas system does it for the controls of every
  canvas in every update, so an asset that a script sets by ID there loads too. The library gets the type registry its scene files are
  read against when it is created (`AssetLibrary::create`), so a `serialize::Scene` loads like any other type. Each engine loader of a file is a `prepare…` step and an
  `upload…` step (`AssetLibrary::Impl`, the
  GPU module's `GpuLoaders`, `assets::prepareModel` and `assets::Loader::upload`): the prepare does the CPU work (the store's loads, decoding) on copies of the
  entry and a model's sidecar, and never calls the device, fills a slot or writes the database or a
  sidecar; the upload creates the GPU objects and registers a model's parts. Those loaders have no load step of
  their own (`AssetLoader::load`): a load is a request that finishes at once (#781), below. A loader whose upload is
  one step builds its job with `stagedJob` (`aegis/asset_library/staged_loader.cppm`) from a `StagedLoad`: `source`
  copies what the job reads out of the store on the main thread, `prepare` does the CPU work on that copy, `request`
  names what the upload waits for, and `upload` gets the entry, found again by ID. A texture file, an audio clip, a
  material file, a font and a model's CPU parts (`CollisionMesh`, `Skeleton`, `AnimationClip`) load that way; a model and an
  environment, whose uploads run in stages, and a scene, which has no CPU work, build their jobs by hand.
- **Loader errors:** every step of a loader returns an `AssetLibraryError` (`Loaded<T>`, `AssetJob::run`,
  `AssetLoader::load`, `prepare` and `update`): `makeError(code, cause, "<context>")` with the cause it got from the
  asset, serialize or reflect module and the file's path in the context, never the cause's text
  (`docs/adr/0001-one-error-type-per-module.md`). A cause of a module the library's interface does not import (audio,
  ui, the environment baker's text) goes into the message where it arises. The cache turns the error into text once
  (`AssetCache::fail`, a reload's `applyReload`): `describe(error)` is the failed slot's message and the logged line,
  so a slot's message starts with its code ("NotFound: no asset has this ID"). `AssetSlot::missing` says whether that code was
  `NotFound`: the project has no such asset or its model no such part, which a broken file leaves open. A game's loader returns
  `makeError(AssetLibraryErrorCode::…, "…")`.
- **Requests:** `AssetLibrary::request<T>(id)` returns at once; the `jobs` `AssetLibrary::create` takes (a `core::JobSystem`,
  the engine's) is the switch. Without one, a request is a load. With one, a known ID gives its slot as it is, and an
  unknown one gets a pending slot (`AssetCache::reserve`) and its loader's `prepare` hook (`AssetLoader::prepare`)
  runs on the main thread: it takes copies of what the CPU work reads from the database and gives an `AssetJob`, whose
  `run` the job system runs as a **job** on a worker, at most one per type and ID. The job hands back an `AssetUpload`.
  `AssetLibrary::update()`, at the frame's safe point before `takeReadied`, polls the jobs and, in the order they were
  requested, runs the finished ones' uploads on the main thread (ADR 0014): the upload finds its entry again by ID,
  since `addFile` or a rescan may have changed the database meanwhile, and fails if it is gone. That publishes the slot,
  ready or failed with the loader's fallback, and `takeReadied` reports it to the users that skipped it.
  - *Load queue:* the cache's requests in flight are its `LoadQueue` (`aegis/asset_library/load_queue.cppm`, bodies in
    `load_queue.cpp`), one `PendingLoad` each, whose state is `Queued` (its job waits for room, below), `Running`
    (its job runs), `Prepared` (its job finished),
    `Waiting` (its `request` step ran; it waits for those assets to publish), `Staging` (an update with a budget
    uploads its parts) and `Done` (published or dropped). A request with no CPU work gives `AssetJob::upload` instead
    of `run`: it starts no job and enters the queue `Prepared`.
  - *Loads in flight (#785):* at most `AssetLibrary::Desc::loadsInFlight` requests (default twice the job system's
    workers) are `Running`, `Prepared` or `Staging` at once, so opening a large scene neither holds most of its decoded
    data at once nor keeps every worker busy until its last job. The rest wait `Queued` in request order with their
    slots pending, and `update()` starts them as room frees. It is a count, not a byte limit: a job's output size isn't
    known before it runs. A `Waiting` request takes no room, since the requests it waits for may still be queued.
    There are no priorities: a model's external textures queue behind the requests made before them, and right
    behind their model.
  - *Models and parts:* a model's request reserves the slots of the parts its sidecar names (its file's entries in the
    database), and its upload fills them; a part it leaves pending fails with its fallback (or, held by nothing, is
    erased). Requesting a part requests its model; a part that request does not reserve (its model published already)
    waits for the model in the queue with no job, and takes what the model's upload filled. An upload can wait:
    `AssetUpload::request` runs once the job is done, requests what the upload takes and names it, and the upload
    runs once those have published. A model's external textures are requested that way,
    so its upload (`assets::ModelUpload`: textures, then meshes, then materials) finds them published.
  - *Early requests (#786):* what an upload will wait for and the prepare step knows already goes in
    `AssetJob::early`: the cache requests it right after it queues the job, so it loads beside the job and queues
    behind it, and the request holds it until it publishes or is dropped. A model's request reads its external images'
    URIs from the store without importing the file (`AssetStore::modelImages`: the development store parses a `.gltf`'s
    JSON or a `.glb`'s JSON chunk, no buffer, through `Importer::modelImages`; a pak reads the cooked `model.json`; an
    `.obj` has none, its import reads no `.mtl`) and maps them to texture IDs as the import's are mapped
    (`assets::externalTextures`, `AssetLoaderContext::externalTextures`). So on a cold open the textures decode while
    the model imports. Its request step still resolves the imported images (with their sRGB warnings) and names the
    textures its upload waits for, which are in flight already; a texture only the parts the import leaves out use is
    requested too, and dropped or collected once the model is done.
  - *Material files:* the job reads and parses the file, resolves its template and converts its values
    (`detail::prepareMaterialFile`), keeping each texture as the ID it names. Its `request` step requests those textures
    and its upload creates the `Material` once they have all published (a failed one gives the checker), so a material is
    never published with some of its textures missing.
  - *Upload budget (#598, #784):* one `update()` uploads up to `GpuAssetsDesc::uploadBudget` bytes (default 64 MB,
    the staging ring's size), counting the staging bytes it queued (`rhi::Device::queuedUploadBytes`), and for up to
    `GpuAssetsDesc::uploadTime` (default 4 ms, wall-clock), since the bytes don't bound the CPU time of the uploads
    they let through. Once either is reached it stops, and the jobs left go on in the next update. A model uploads one
    part per `AssetUpload::stage` call (`assets::ModelUpload`: its textures, then its meshes, then its materials, one
    at a time). It resumes where it stopped and publishes once its last part is done, so its slots leave Pending
    together. The first upload of an update goes whatever its size and time: a part larger than the budget uploads
    whole, and is logged at info. `load` and `waitForAssets()` ignore both limits, so headless runs and reference
    images are the same on every machine.
  - *GPU work (#783):* an upload that waits for the GPU says so with `AssetUpload::ready`, and `update()` skips it,
    as one that waits for other assets, until it is ready. An environment's one part (its stage step) creates the
    equirectangular texture and starts the bake (`render_passes::Ibl::bake`: the cube, its mips, the irradiance and
    the prefiltered maps in one command buffer, one submit through `render_graph::submitPending`), and the environment
    publishes in the first update after the GPU is done; meanwhile its `Sky` is lit by the default environment. The
    budget doesn't count the bake, only the equirectangular texture's bytes. Waiting for its bake, the request stays
    `Staging` and takes room among the loads in flight, which bounds the textures held by bakes in flight; it waits for
    no queued request, so the room it holds cannot keep its bake from finishing. A load, a reload and `waitForAssets()`
    run the upload at once, which starts the bake if no update did and waits for it. A request dropped while its bake
    runs waits for it as it goes (at most one bake's GPU time).
  - *Worker threads:* the engine's `core::JobSystem` has one worker fewer than `core::defaultJobThreads()` (at least
    one), so the main thread keeps a core while a load runs (#784). They run at normal OS priority: Windows gives
    lower ones hardly a core while other programs' normal threads take them all, so on a busy PC an open that isn't
    in the foreground would stall (#999).
  - *Dropping:* jobs are never cancelled. A finished job whose slots nothing outside the library holds (a world reset
    while it ran) is dropped by `update()`: it uploads nothing and its pending slots are erased, so a later request of
    the ID starts a fresh load. A queued request nothing holds is dropped the same way before its job ever runs. The
    library holds a running job's slots, so `collect` leaves them.
  - *Scene switches:* `Engine::loadScene` resets the world, instantiates the new scene (which requests its assets)
    and only then collects, so the assets both scenes use keep their slots and are not loaded again; what only the
    old scene used goes. `Engine::newScene` (an empty scene) collects right after the reset.
  - *Model scenes (#650):* a model file's scene (a `SceneInstance` of a `.gltf`, `.glb` or `.obj`) is requested too.
    It starts no job (`AssetJob::upload`); its upload's `request` step requests the model, and its upload builds the scene from the
    published model (`serialize::modelScene`), so the scene publishes right after the model's last part. Meanwhile its
    holder exists without the instance's entities: `serialize::instantiate` marks a holder whose scene is pending with
    `serialize::PendingInstance` (not registered, so never saved), and at the safe point, after `takeReadied`, the
    engine creates the entities of the marked holders whose scenes have published, in every world
    (`serialize::placePendingInstances`): the same derived IDs and overrides as at once. Members are never saved or
    recorded, so the editor's selection, undo and dirty state don't notice; Unpack refuses a holder that still waits.
    A model whose scene is already loaded, or whose model has published, instantiates at once: code that edits an
    instance's entities in the frame it adds it loads the model first (`loadModel(id)`, as `aegis-test`'s checks do). An `EntityRef` of a
    prefab that names a member of a model instance it holds stays unmapped while that model is pending (it finds
    nothing).
  - *Loads (#781):* `load<T>` of a type whose loader has `prepare` runs a request's steps at once: the prepare step,
    its early requests, its job's `run` on the calling thread (never behind other requests' jobs), the `request` step, whose assets it
    finishes first (a material file's textures, a model's external textures), then the upload with no budget. A
    reload at once (`AssetCache::reload`) runs the same steps and gives the slot it had the new contents. Neither reports
    what it made to `takeReadied`: no user saw it pending. A part an upload leaves pending that nothing outside the
    cache holds is erased instead of failed, so a load or reload of a model leaves no slot for a part its import lacks.
    `AssetLoader::load` stays for what a prepare step gives no work for (scene files) and for types without one.
  - *Waiting:* `load<T>` of an ID whose job is in flight waits for it and publishes it at once, out of order, so
    callers that need the asset now (`applyMaterialFile`, the tests) are unchanged; a hot reload of it publishes after
    it (a reload at once waits for it, then reloads), and a load of an ID whose reload is in flight returns its slot as
    it is; a queued one runs its job on the calling thread, never waiting for room, and the queued requests a
    load's upload waits for start on the workers past the limit. `waitForAssets()` runs `update()` until no request
    is in flight, queued ones included. `Engine::loadScene` returns once the entities exist (#597), so a window draws
    while the assets arrive; a headless run (the launcher's, `aegis-test`) waits for its startup scene in
    `Engine::start` (`AppDesc::waitForStartupAssets`) and for each scene a script changes to, and the editor's open
    action after loading, through `Engine::waitForAssets()`, which also does the safe point's work (the static sets,
    the pending instances' entities), so its frames and screenshots see every asset and entity.
  - *What stays synchronous:* scene files, material templates (engine content), UI documents and themes (parsing them
    is cheap; a theme requests its fonts, which render their glyphs on a worker), a game's type whose loader has no
    `prepare`, and a model file opened as a level's root scene (it has no holder to wait under). Uploads run on the
    graphics queue (the transfer queue is #391); a load uploads all of an asset's parts at once.
- **Hot reload (#143):** the editor rescans about twice a second: `AssetLibrary::beginRescan` walks the folders
  on a worker (`AssetDatabase::walk`, which stamps the files and touches no database), and once the walk is done
  `finishRescan` takes it into the database at the frame's safe point (`AssetDatabase::apply`: it writes the
  missing sidecars, reads only the files whose stamps changed, and drops a walk that began before one of the
  database's own writes, `addFile` or new parts, by its generation; the walk begins again). The editor gives the
  changes to `AssetLibrary::reload`, which loads each changed source's loaded assets again through
  their loaders into the slots they had, so every `AssetRef` sees the new contents. A
  texture keeps its object and bindless descriptor (the loader's `update` hook, `Texture::adopt`), so materials
  need no update; a mesh or material gets a new object, and the editor has the worlds read their static sets
  again (`ReloadResult::resync`). A model's loaded parts get the new import's parts by key; a part it lost, a
  removed source and a source that fails to import fall back with one warning and come back with their IDs.
  A changed file that is no asset (a glTF's `.bin`) reloads the loaded models whose manifests list it, and a moved
  source reloads nothing, since its slots are named by ID (unless it changed too). A source moved without its sidecar
  gets a new one with new IDs and its old IDs fall back.
  A source nothing loaded only updates the index; a loaded scene file and a loaded model's node tree are not read again
  (the scene loader's `AssetLoader::reloads` is off)
  (placed scenes are not updated entity by entity; the editor's Save asks before it overwrites a change of the open
  scene's file, `docs/editor.md`). A scene that failed is loaded again into its slot (`AssetCache::retryFailed`, #1295):
  a scene file's when the file changes, a model file's once its model's reload has published, so a model placed after
  its file is fixed has its nodes. An instance placed as the cube before stays the cube until it is placed again or its
  level is loaded again.
  - *In the background (#813):* a reload of a type whose loader has `prepare` is a request of its slot
    (`AssetCache::requestReload`): its prepare step runs at once, its job on a worker, and `update()` publishes it at
    the safe point through the same upload budget, so saving a large glTF or a texture no longer stalls the frame. Its
    slot stays as it was, ready or failed, never Pending, so the old contents keep drawing until then; publishing gives
    it the new contents as a reload at once does (`update` hook, new object or fallback), and the device idles once per
    `update()` that publishes reloads (`setBeforeReload`, `Gpu::beforeReload`; again when a model's reload leaves
    loaded parts to fall back after the update; not for a failed scene's retry). A reload is a request in flight: it
    publishes in request order, counts toward the loads in flight, shows in the editor's "Loading N assets", and is
    dropped once nothing outside the cache holds its slot, its object or (a model's) its loaded parts. A newer reload
    of a slot supersedes one in flight, which publishes nothing once its job is done, so two quick saves publish only
    the second; a reload of a slot whose first request is in flight publishes after it. A model file's parts are
    handled once its model's reload publishes (`reloadParts`): the parts its upload filled (`registerParts` records
    them by the model's ID) are reported, the GPU parts it lacks fall back at once, and a part's skeleton, clip or
    collision mesh reloads in the background on its own; a model whose slot was collected while parts of it are loaded
    is requested instead, and its upload fills them. `reload` returns what changed at once: the IDs that left the
    database (`SourceChanges::gone`), which fall back and supersede a reload in flight, and the types loaded without
    `prepare` (a scene file that had failed; a game's types). `AssetLibrary::takeReloaded` gives what published since,
    apart from `takeReadied` (a reloaded slot never left Ready); the editor takes it every frame (`pollAssets`), one
    frame after the safe point that published it, so its static instances draw the old mesh object for that frame.
    `waitForAssets()` waits for the reloads too.
  `aegis-test --hot-reload` checks it on a temporary project, waiting for the reloads (`Engine::waitForAssets`).
- **Testing it:** `AssetLibrary::create(store, types)` makes a library with no device, on the development store
  (`openProjectStore(sources, &assets::importer())`) or another (the tests' `MemoryStore`): scene files, audio clips and a game's types load
  as usual, the GPU types fail with no fallback. `tests/asset_library/asset_library.test.cpp`
  covers each operation through it on temporary projects; what needs a device (the GPU types' loads,
  `createMaterial`, `copyMaterial`) is `aegis-test`'s `verifyAssetLibrary`. Logic of a GPU loader that needs no device
  goes into an `aegis::detail` function of its own partition (`:model_parts`, `:material_file`) with its own tests.
- **Four modules, four targets:** `aegis.assets.data` (`aegis/assets/data/`, target `aegis-assets-data`) is
  the CPU side that everything names: IDs, references, sidecars, material template files, the loaded `Model` and
  the data of each asset type. `aegis.assets.store` (`aegis/assets/store/`, `aegis-assets-store`) is what reads
  that data: the database, the asset store and the development store, the `Importer` interface, the import cache,
  the pak, the mesh and texture blobs they hold (`:mesh_blob` and `:texture_blob`; the texture blob is the only
  code that uses libktx, which only `aegis-assets-store` links) and `prepareModel`. It re-exports
  `aegis.assets.data`; only the asset library, the importers, the engine, the editor and their tests import it,
  and games get it through `aegis.game`, so an edit to a store interface rebuilds about a third of what an edit
  to `aegis.assets.data` does (the world, the UI, the scripts, the physics and the render passes name no store).
  `aegis.assets.importers` (`aegis/assets/import/`, `aegis-assets-import`) holds the decoders behind `Importer`;
  the launchers, the tests and `aegis-test` (whose `tests/device/loaders.cpp` loads models, textures and
  environments by path) link it. None of the three imports `aegis.rhi`, only `aegis.rhi.types` (target
  `aegis-rhi-types`), so rhi edits don't rebuild them and they link no GPU library. `aegis.assets` (`aegis/assets/`,
  `aegis-assets`) re-exports `aegis.assets.data` and adds what needs a device (`Texture`, `StaticMesh`, `Material`,
  the loader's upload); it imports no store. New code that needs no device goes in `data/`, or in `store/` when it
  reads a store or is the form a store keeps an asset in (a blob format).
- **Naming GPU assets without the GPU:** `aegis.assets.data` declares `StaticMesh`, `Material`, `Texture` and
  `Environment` (`:asset_types`, `extern "C++"`, see `docs/agent-notes.md`), so the world's components, scene
  files, scripts and the editor's documents hold `AssetRef<StaticMesh>` and link `aegis-assets-data` only.
  `AssetTypeName<T>` names an asset type without its definition. The world, serialize and editor tests
  forbid `vulkan-module` and VMA with `aegis_forbid_links` (`cmake/AegisLinkCheck.cmake`).
- **Code names assets by path inside the library:** `assets.id("models/basic/cube.obj")` (an
  `std::expected`: an unknown path is `NotFound`), then `aegis::instantiate(context, id)` for a model or
  scene file, or `assets.loadEnvironment(id)`. The
  folders come from `aegis.paths` (lookup order in `aegis/paths/paths.cppm`); there is no other
  `-D` path to add. `aegis-test`'s fixture shader (`AEGIS_TEST_SHADER_PATH`) is the one exception.
- **Configure-time paths:** `AEGIS_SHADER_DIR`, `AEGIS_PROJECT_DIR`, `AEGIS_CONTENT_DIR` and
  `AEGIS_CACHE_DIR` are absolute, so moving or renaming the source or build tree breaks loading until
  you re-run configure or set the environment variables of the same names.
- **New source files get a sidecar:** the database writes a `.meta` with new IDs next to every source
  file that has none (a scene file carries its ID inside). A new source therefore shows an untracked
  `.meta` in the samples: commit it there, since scenes reference assets by ID.
- **Who writes a sidecar:** the database for a new source, the library as it records a model's new parts, and the editor's
  Save for the sockets (`ProjectStore::writeSidecar`) and the import settings (`AssetLibrary::saveSidecar`) edited there.
  All of them record the write in the database, so no rescan reports it: `saveSidecar` therefore reloads the file itself,
  as a changed source. None writes over a sidecar that is not in the written form (`FileSidecar::keepReason`).
- An image file a model names by URI is no sub-asset but its own texture asset.
- **Loaded assets are shared:** editing one (a material's parameters) changes every user, so code that
  changes one object's material gives it its own first (`assets.copyMaterial(ref)` / `createMaterial`).
- Sidecars and the index use glaze (`external/glaze`); include it only in `.cpp` files.

## Import cache and cooking

- **Cache:** in `.aegis/cache/`, keyed by an XXH3 hash of source bytes, settings, importer version,
  platform and, for a model, the file's name without its folder and extension (#1123: it names an OBJ's mesh and a
  glTF model without a scene name), so a changed importer invalidates its own entries. It holds the cooked format: one format
  for development and shipping. A game's import cache is in its project (`.aegis/cache/imported/`),
  or in `$AEGIS_CACHE_DIR/imported/` when that is set; runs without a project (`aegis-test`) use
  `<build>/.aegis/imported/` (`paths::cache()`). The index is still `.aegis/index`.
- **Layout (#137, by key in #238):** `.aegis/cache/imported/<key>/`, one folder per import result
  named by its key (#137 named it by asset ID, one version per file): `model.json` (the key, the
  files the import read besides the source, the node tree, materials, images, skeletons, animations and
  the blob of each primitive), `mesh-<m>-<p>.mesh` per primitive, `image-<i>.bin` with an embedded image's encoded
  bytes and the empty use marker `used`; a texture entry holds `texture.ktx2` and `used`; an audio entry
  holds the source's bytes unchanged as `audio.bin` and `used` (#465: no transcoding yet); the
  manifests are in `manifests/<source key>.json`. Switching branches back and forth reimports nothing, and two checkouts that point
  `AEGIS_CACHE_DIR` at one folder share it. Entries hold no asset IDs, so identical files share one,
  models only if they have the same name.
  An external image is an asset of its own: the entry keeps its URI, and changing the image reloads
  the texture, not the model.
- **Textures (#169)** are entries of their own, keyed by the image's bytes and its settings, for
  external and embedded images alike, so changing a texture setting reprocesses that texture only.
  A model entry keeps an embedded image's encoded bytes, which give the texture's key; a load reads
  the KTX2 and decodes nothing. A miss decodes the image and makes a full mip chain on the CPU (2x2
  averages, in linear space for sRGB data); an environment's `.hdr` becomes an RGBA32F texture with
  one mip, and the cube and its maps are still made on the GPU at load. Entries have no manifest:
  they depend on no other file.
- **Lookup in two steps:** the key covers the files the import read besides the source, known only
  after an import. A first key from the source bytes and name, settings, importer version and platform names
  a small manifest listing those files; their contents then give the entry's key. Both are checked
  on every load, so a changed source, buffer or setting reimports. Identical sources of one name in two folders
  with the same relative buffer paths share the manifest.
- **Parallel import (#259):** a miss imports a glTF's parts on the engine's `core::JobSystem`
  (the `jobs` `AssetLibrary::create` takes; a cook has one of its own): its embedded images decode in jobs and its primitives' meshes are
  preprocessed with `parallelFor`. The results are put together in import order and the entry is
  written on the calling thread, byte for byte what a sequential import writes; without a job system
  the import runs on the calling thread.
- **Publishing:** an entry is written to a staging folder and renamed into place; if a folder with
  that key exists, it is complete and the copy is discarded (unless this load found it damaged: then
  it is replaced). Entries never change once written, so a second process never reads half an entry.
- **Eviction:** each use touches a marker in the entry (file access times are unreliable and often
  off on NTFS); entries unused for some time or past a size limit are deleted, and a delete that
  fails because another process has the file open is skipped: the entry is renamed aside before it
  is deleted, so it goes whole or not at all. Each `AssetLibrary` start evicts entries unused for 30
  days, then the least recently used ones until the rest fit in 8 GiB (`ImportCache::EvictDesc`);
  manifests unused for 30 days and staging folders left for an hour go too.
  "Clear cache" deletes everything. A shared cache (a network folder or server keyed the same way)
  needs no format change later.
- **Reimport:** the editor polls the project; a start without the editor checks the keys. The unit
  of reimport is a file: its parts are matched by key, matched parts' slots get the new contents,
  removed parts fall back and new parts are added (hot reload, #143). The manifest maps a changed
  `.bin` to the models that read it (`ImportCache::dependencies`, `assets::modelsReading`, #539).
- **Cook** (`<Name>-Cook <pak>`, #134, an executable of its own since #921): follow `AssetRef`s from every
  scene of the project
  (`collectCookSet`, through the type registry's `AssetRef` fields, so a game's components count),
  take the engine content except its `editor/` folder, what `project.aegis` lists under `cook.include` (assets only code
  loads by path) and its `icon` (`cookIncludes`, so a shipped game shows its window icon), leave out the scenes and
  folders under its `cook.exclude` (`cookRoots`, #929: test and debug scenes), import
  what the cache lacks, copy native files as they are (compiling them to binary is #752), and pack
  them with an ID table (`PakWriter`), `project.aegis` as a named blob. No window, device or GPU: the
  types come from `registerEngineTypes` and the game's `registerTypes`. `--content <dir>` names the engine
  content (`AppDesc::engineContent`), which a Shipping build has none configured for. One walk collects and packs
  (`cookPak`), so each model loads once, its load dropped before the next asset's. The pak is written as it is
  cooked: each blob goes to a temporary file beside the pak (`<pak>.blobs.tmp`), so memory holds one asset and
  the tables, not the pak. A part a model's import gives that its sidecar lacks is recorded in the sidecar as a load
  records it (`detail::recordModelParts`, which both call), before the walk takes the model's parts and packs its file, so a model
  cooks without the editor having opened it. The cook then changes the project's sources: `cookGame` returns the
  sidecars it wrote (`CookReport`) and the launcher logs them, to be committed. It fails on a sidecar it must keep
  (hand edits, the engine content), and on a material file the game could not load: one whose template ID names no
  material template, or with parameters its template cannot take, a failure for each that names its line
  (`detail::materialFileParameter`, the load's own check, #1261). `cook.exclude` only takes away starting points: an asset it names that the game
  still reaches is cooked, with a warning in the `CookReport`, and a file that `cook.include` names ships from an
  excluded folder. Excluding the game's startup scene, or a path no asset of the project has, fails the cook.
  The same project and cache give the same bytes, and a cook that changes nothing leaves the pak as it was. Importers then leave the shipped executable. Each cook also writes a depfile,
  `<pak>.d` (`depfileText`): `project.aegis` and every folder and file under both content folders, not only what the
  walk read, so none is missed (a glTF's `.bin`, say). A Shipping build cooks again only when one of them or the cook's
  executable changed (#923, `cmake/AegisGame.cmake`); it also lists them itself on every build, for the changes
  Ninja misses in their write times (`cmake/AegisListFiles.cmake`).
  Outside Shipping, `<Name> --pak <file>` runs the game on a cooked pak (`useCookedPak`) with validation on, and
  the device tests `game-<name>-cook` and `game-<name>-pak` cook each game's pak and render it (#917).

## Formats and libraries

**Text: JSON through glaze,** for scenes, materials, sidecars and the project file.
- **Stable output:** pretty-printed, one key per line, a fixed key order, entities sorted by local
  ID. Saving an unchanged world gives the same bytes, and diffs stay small. Comments and trailing
  commas are accepted on read (JSONC), never written.
- **Two paths:** fixed-shape files (sidecars, the project file, import settings) bind structs through
  glaze's reflection. Scene files go through the type registry as a generic tree, since component
  types are known only at runtime.
- **Asset references:** `reflect::FieldKind` gains an `AssetRef` kind, written as the ID; the cook
  step finds dependencies through it (#130 adds it, #131 serializes it).
- **Why not YAML:** implicit typing traps hand edits, glaze's YAML covers less than its JSON (no
  documented generic tree or error locations), and editor saves drop comments in either format.
- The format is chosen in one place in the serializer. glaze's templates are heavy: include it only
  in `.cpp` files. Its errors carry their location, which gives #131's line numbers.

**Binary (cache and pak):**
- **Textures (#169):** KTX2 (mips, cubes, arrays, the `VkFormat`, zstd), readable by standard tools,
  written and read with libktx; the cache key is in the key/value data (`aegis.cacheKey`). RGBA8
  (UNORM or sRGB) and RGBA32F for now; block compression comes later as texture settings.
- **Meshes (#137):** own blobs, a 64-byte header `{magic "AEGM", type, version, cache key, counts,
  bounds}`, then the vertices, indices, meshlets, meshlet vertices and meshlet primitives as
  `StaticMesh` uploads them, each starting at a multiple of 16 bytes. Little-endian and uncompressed
  for now; meshoptimizer's vertex/index codecs and zstd come later, under a new version.
- **Model entries** are JSON (glaze) until models load as scenes (#140).
- **Cooked scenes and save games** stay JSON at first; glaze's BEVE is the binary option.
- **Debugging:** `<Name> --dump-asset <id>` (or `<Name>-Editor`) prints a cache entry as text (#137), found
  through the asset's current key: a model, a mesh, or a texture (a texture file, an environment or
  a model's embedded texture).

**Libraries,** as submodules under `external/` (of KTX-Software only the files libktx needs, see `tools/update-ktx.sh`),
linked `PRIVATE`, all usable without exceptions:

| Need | Library |
|---|---|
| JSON | glaze (yyjson is the fallback if glaze's templates fight Clang modules) |
| Hashing | xxHash (XXH3_64: cache keys and entity ID derivation) |
| Compression | zstd (also libktx's supercompression) |
| Textures | KTX-Software (libktx: KTX2 reading and writing); a BC7 / ASTC encoder later (#269) |
| Mesh compression | meshoptimizer (already a dependency) |
| Tangents | MikkTSpace (meshes without authored tangents) |
| File watching | none: the editor polls the stamps the scan reads (#143), which is portable and cheap at a project's size |
| Decoding | stb_image, fastgltf, tinyobjloader (kept; importers only, so they leave shipped games) |
| Audio | miniaudio (device, mixing, WAV), with stb_vorbis for Ogg Vorbis; in `aegis.audio`, which also decodes clips at load |

No library for random IDs (`std::mt19937_64`), the pak (a sorted table plus positioned reads) or a
job system (not before loading goes async). First check: one `.cpp` that includes glaze and does
`import std;` builds on `windows-clang` and `linux-clang` (libstdc++ 15).

## Changes and order

Renames:
- `scene::Scene` → `World`, and `aegis.scene` → `aegis.world`, mechanical, right after 6.2 (#80):
  6.14 (#138). `Scene` becomes the serializer's asset type (6.10, #131).
- 6.15 (#139): the `Mesh` and `Material` components merge into
  `MeshRenderer { AssetRef<StaticMesh> mesh; AssetRef<Material> material; }` (every pass views both
  anyway, and the signals of [`0002-static-dynamic-hybrid.md`](adr/0002-static-dynamic-hybrid.md) then watch one component); `MaterialInstance` → `Material`; the
  `Environment` component → `Sky { AssetRef<Environment> environment; }`, without the BRDF LUT.
- `Engine::loadModel` / `loadTexture` / `loadEnvironment` → `AssetLibrary` calls by ID (#130);
  `core::Asset` goes (#75).

Order:
1. #72 → #73 (defines the sub-asset keys) → #74 → #75; #138 after #80; #139 after #74.
2. 6.9 (#130): IDs, sidecars, the database and engine content, `AssetRef`, the library cache
   (closes A-CONTENT-04).
3. 6.13 (#137): the import cache; then derived sub-asset IDs (#236) → settings per part (#244),
   and the cache by key (#238) before KTX2 textures (#169).
4. 6.10 (#131): scene files.
5. 6.16 (#140): scene instances with derived entity IDs; models load as scenes.
6. Export (#134): cook and pak.
7. Later: material files (#141), overrides and unpacking (#142), hot reload (#143), all done. An idea, not
   planned: extracting parts to their own files (#245).

**Golden files:** a small scene, a material and a sidecar under `tests/`, with tests that must keep
loading them unchanged (#130 for the sidecar and IDs, #131 for scene and material files). An
accidental format change then fails CI instead of breaking a project.

## TBD (cheap to change, decided when built)

- Blob formats other than meshes.
- Blob compression settings; where per-platform texture compression runs (import or cook).
- The library's internals and when loading becomes async.
- glaze or the yyjson fallback (the files stay JSON either way).

## Open

- `.blend` import through headless Blender, which every importing machine would need.
- Overrides of nested instances (a path of local IDs) and of scripts; a `.prefab` extension for the
  browser (same format either way).
- Soft references and streaming.
- Game shaders: content (imported and compiled by the asset pipeline, as material shaders would be)
  or source (`src/`, compiled by CMake through `aegis_add_shaders`, as the engine's are). The engine
  templates' surface shaders are source for now (#252); #372 decides the run-time path.
