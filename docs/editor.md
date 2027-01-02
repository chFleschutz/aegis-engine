# Editor: architecture, features and implementation plan

Status: **M10 is done**: every E- and R-item has merged, and [M28][m28] works on the editor workflow. It plans the
editor that M9 ([`0007-engine-hosts-the-game.md`](adr/0007-engine-hosts-the-game.md)) splits off and M10 builds.
It builds on the launcher, the type registry and play-in-editor of that ADR, and on
[`asset-system.md`](asset-system.md) ([`0008-asset-sources-and-import-cache.md`](adr/0008-asset-sources-and-import-cache.md): asset IDs, scene files, `World` vs `Scene`). It fixes how the editor is
built, what it does in M10, and which runtime features have to exist first.

Plan items are numbered here so the issues can refer to them: **R1–R14** are runtime prerequisites,
**E1–E9** are editor steps. **Each step's scope lives in its issue**; this document holds the design
the issues cite and links them, and doesn't repeat their content lists.

## Goals

- The editor is a library that only `<Game>-Editor` links. The runtime has no editor code, no `#ifdef`
  and no editor hooks beyond one generic interface (R4).
- Game types need no editor code: the inspector, the Add menus, undo, copy and play-in-editor all go
  through the type registry and the serializer.
- Each frame the editor reads and writes the world at one safe point, never during rendering.
- The logic is testable without a GPU or ImGui. Commands, undo, selection, the property model and the
  play session are pure code with doctest coverage. The ImGui layer stays thin.

## Status

The code is the reference for the current state; this section only says which plan items are done.

- **Done:** every editor step, E1 to E9: E1 ([#83]: R3, R4, R8; the action registry, theme, fonts and Reset Layout came with E8), E2 ([#200]), E3 ([#133]), E4 ([#165] fields, [#201] structure), E5 ([#166]), E6 ([#202]), E7 ([#203]), E8 ([#204]) and E9 ([#205]). Every runtime prerequisite, R1 to R14: R1 and R2 ([#191]), R5 ([#192]), R6 ([#193]), R7 ([#194]), R9 ([#195]), R10 ([#196]), R11 ([#197]), R12 ([#198]), R13 ([#199]), R14 ([#132]). From the nice-to-have list: native material files ([#141]), prefab overrides and unpacking ([#142]), asset hot reload ([#143]) and copy and paste of entities between scenes ([#583]). From the UX review ([`plans/editor-principles-review.md`](plans/editor-principles-review.md)): UX-1 to UX-5, UX-8 and UX-10 ([#307] to [#312]), log lines linked to their subject (UX-9, [#315]), context menus on asset rows, the viewport and console lines (UX-7, [#313]) and entity reference fields (UX-13, [#637] to [#639]).
- **Open,** in the [M28 milestone][m28]: the command palette (UX-6, [#314]) and multi-edit (UX-12, [#582]).
- **Not planned yet:** the rest of the nice-to-have list below and of the UX review (UX-11 and UX-14 to UX-17); each gets an issue once it is planned.

The editor started from about 900 lines of legacy code attached as a `core::Layer`, with its UI built
inside the render graph, selection by `world::Entity` and hand-written type lists. E1 replaced the
layer with the shell, moved the UI to the safe point and keyed the selection by `StableId`; E3 ([#133])
replaced the hand-written type lists and `ComponentTraits` with the type registry.

## Architecture

### Libraries and dependency direction

```
<Game>-Editor  (launcher, editor flavor, #132)
 └─ aegis-editor        ImGui layer: EditorShell, panels, widgets, theme, gizmos   (imgui, imguizmo)
     └─ aegis-editor-core   pure model: EditorContext, selection, commands + undo,
                            property model, hierarchy model, play session, editor camera math
         └─ runtime: aegis-engine (Engine, Presentation, Shell), aegis-world, aegis-reflect,
                     serializer (#131), aegis-asset-library / aegis-assets, aegis-core
```

- **Dependencies only point down.** No runtime library imports `aegis.editor*`. A game's own editor
  code (custom drawers, later) sits next to the game module and links `aegis-editor`, only into
  `<Game>-Editor`.
- **`aegis-editor-core` never includes ImGui and never touches the GPU.** It gets its own test
  executable, `aegis-tests-editor`, which links only that library. The world it edits is a plain
  `World` (no device), exactly as in `aegis-tests-world`.
- **The editor reaches the runtime only through public APIs:** `World` / `Registry`, `TypeRegistry`
  plus `ComponentStorage` (R1), the serializer (R9), `AssetLibrary` / `AssetDatabase` (R10), the
  `Shell` hooks and render views (R4, R5), and read-only introspection (`FrameGraph`, `Profiler`). It
  never names `vk::` types. ImGui textures come from `Presentation` (R6).
- **New code style.** The editor is rewritten, so it uses the new style: a `.cppm` interface plus a
  `.cpp` implementation, partitions, `std::expected` and `[[nodiscard]]`. ImGui and ImGuizmo headers
  appear only in `.cpp` files, which keeps module interfaces free of third-party headers (AGENTS.md,
  "keep std-using headers out of interface fragments") and stops a panel edit from rebuilding its
  importers.

### Module layout

```
aegis/editor_core/                aegis-editor-core, module aegis.editor.core (no ImGui)
├─ context          EditorContext: project, edit/play worlds, selection, undo stack, play state
├─ selection        set of StableIds + the active one; drops entities that no longer exist
├─ selection_edits  the edits of the selected entities the menus and shortcuts run (Duplicate, Delete, Copy, Cut,
│                   Paste, Unpack), on the context's EditWorld (EditorContext::edits); failures are returned
├─ commands         Command interface; SetField, Rename, Create/Destroy/Duplicate entity,
│                   Add/Remove component, Attach/Detach script, Reparent
├─ undo_stack       history, merging of continuous edits, the saved marker (dirty flag)
├─ scene_document   SceneDocument: the current scene file, the action waiting on the unsaved-changes
│                   prompt or Save As, autosave timing and recovery
├─ property_model   TypeInfo/FieldInfo + metadata -> rows {label, widget, limits, unit, readOnly}
├─ inspector        the components and scripts an entity shows and can add; field writes + change hook
├─ hierarchy_model  entity tree as rows in sibling order, with the name filter; pure
├─ play_session     Edit -> Playing <-> Paused -> Edit, step
├─ editor_camera    fly/orbit/pan/dolly/focus math -> view, projection and picking rays
├─ picking          ray against bounding spheres, icon hits in screen space
├─ frame_time_history the last 300 frames' frame, CPU and GPU times, and each GPU pass's average and
│                   maximum by name, for the Profiler panel and the status bar
├─ ui_document      the edited UI documents as live control trees (never drawn here), their saved text,
│                   the selected controls and the rules of a control's name
├─ theme_overrides  the inspector's Theme Overrides section as data: set overrides, the Add menu's names,
│                   the values' and style boxes' fields as registered types
├─ graph_resources  the Renderer panel's rows of the frame graph's resources (one per resource, sizes as
│                   created now), their sort and total, the pass list's scope groups, megabytes as shown
├─ canvas_size      the sizes the UI document editor draws its document at, and how its image fits the window
├─ settled_extent   a viewport's or preview's render size, applied once its size on screen settles
└─ preview_view_pool which preview each preview view of the frame graph shows

aegis/editor/                     aegis-editor, module aegis.editor (ImGui in .cpp only)
├─ editor_shell     implements Shell; owns the session, the viewport and the workspace; menus, bars and popups
├─ session          EditorSession: the context, the open scene's saves, autosaves and recovery, play, hot reload,
│                   the recent scenes and the preferences, without ImGui; saveAssetFile and createAssetFile, the
│                   editor's writes of asset files
├─ workspace        the panels, the open asset editors and where they sit: dockspace, column and rail, drawer and
│                   pins, full viewport
├─ asset_editor     AssetEditor, the window of one open asset, and the factory type that opens it
├─ asset_editors/   the built-in asset editors: material, skeleton, texture, model and mesh, UI document
├─ control_image    a canvas's controls in an image on screen: picking and outlining them, for UI mode and the UI
│                   document editor
├─ preview_scene    PreviewScene, an asset editor's preview in a world of its own, and PreviewViews, the frame
│                   graph's views they show in
├─ actions          action registry: id, label, shortcut, enabled(), run()
├─ theme            colors, sizes, fonts and icons in one place (theme.h: tokens)
├─ edits            the edits the menus and panels share that need the engine or log (undo, redo, the controls'
│                   delete and duplicate, instantiate)
├─ widgets          the widgets the panels and bars share: bar buttons, hints, search fields, icons, Create menu,
│                   and the property grid (property_grid.cpp)
├─ statistics       the summary numbers of the Statistics panel and the stats overlay, and their check
├─ viewport         scene view: editor camera input, ImGuizmo inside the image rect, icons, picking
├─ view_modes       the view-mode menu's names of the lighting view modes, and the lighting settings it sets
├─ texture_preview  the frame-graph texture the Renderer panel previews: its inspection pass and the rebuild it asks for
└─ panels/          hierarchy, inspector, content, console, renderer, profiler,
                    statistics, project settings
```

`Panel` is a small interface (`name()`, `draw(EditorContext&)`, `open` flag). It says where it sits with one
`Placement` (dock, column, drawer, float, dialog) and which menu lists it with `Menu`; the `Workspace` begins and ends
its window, and `draw` draws only its contents. A drawer panel declares its toggle action and its status-bar button
(with the console's counts as `StatusBadge`s), so the shell names no panel. Panels never call each
other: they share state only through `EditorContext` (selection, active world, play state) and act
through commands and actions. An open asset's window is no panel but an `AssetEditor` ("Asset editors" below): there is one per open
asset, and no menu lists it. Menus, toolbar buttons and keyboard shortcuts all trigger the same
`Action`, so each behavior is written once, and the command palette lists them.

A new panel or command comes with an editor script, which clicks and types its way through it and checks what it did to the
world (`aegis-test --editor`, [`tests/README.md`](../tests/README.md), "Editor scripts").

### The runtime-to-editor contract: `Shell`

The engine has one extension point (R4, [#83]). A **shell** decides, each frame, what the app shows around
the game: its UI, which worlds update and render, and who receives input. The launcher picks it: the
runtime flavor keeps `GameShell` (the engine's default, `runGame`), the editor flavor installs
`editor::EditorShell` (`editor::runGame` in `aegis.editor.launch`) through `Engine::start`, which creates the
shell before the game's `onStartup`. `Shell`, `GameShell`, `ShellReply` and `FrameContext` live in
`aegis.engine`, next to `Engine` (`aegis/engine/engine.cppm`).

`Engine` itself creates the services, starts the game and runs the frame's steps in order. Three parts of its
own hold the input, the player's data and the worlds, and neither a shell nor a game sees them; `Engine`'s
functions for their jobs forward to them:

- `InputRouter` (`aegis/engine/input_router.cppm`): the one input the game reads, the window's or the headless
  one, and who gets it each frame (the shell's capture, the canvases, then the scripts).
- `PlayerStore` (`player_store.cppm`): the game state with its player data, and the rebindings, in memory and
  in the save folder.
- `WorldHost` (`world_host.cppm`): the worlds, and everything that replaces a world's entities (a scene, a
  scene change, a save game load, a reset), with what the worlds' scripts spawn, save and change scenes through.

Each is an implementation partition of `aegis.engine`, which `engine.cppm` only forward-declares: an edit to
one rebuilds the engine's own files, not what imports `aegis.engine`.

The shell answers the engine through one value per frame, its **shell reply** ([#836]): `onFrame` fills
`frame.reply`, which starts from the defaults each frame, and the engine calls no other `Shell` function
during a frame (`buildGraph` only on a rebuild of the frame graph). Something new the shell decides is a field
of `ShellReply`.

```cpp
struct ShellReply
{
    std::vector<WorldUpdate> updates;         // frame.update(world, mode): the worlds that update; none by default
    world::World* render{ nullptr };          // frame.render(world): the world that renders, in every view that
                                              // names none of its own; none: the main world
    InputCapture capture;                     // The input the game doesn't see; none by default
    std::optional<math::Float2> gameCursor;   // In the pixels of the view that shows the game, which its canvases
                                              // point with; none by default
    CanvasFilter shownCanvases;               // All (the visible ones, the default), None, or Only one, even a
                                              // hidden one (UI mode's)
    std::vector<RenderView> renderViews;      // Each into a target of its own (R5), one that names a world
                                              // (RenderView::world) drawing that one; none: the main camera onto
                                              // the window
    std::uint64_t graphRevision{ 0 };         // The revision of what buildGraph declares: stepped when the state its
                                              // passes depend on changes, set in every reply; a change rebuilds the graph
};

class Shell
{
public:
    // At the end of Engine::start: after the game's types, its onStartup and its startup scene have loaded.
    // 'first' is the reply the first frame reads before its onFrame (the views run() builds the graph with).
    virtual auto onStartup(Engine& engine, ShellReply& first) -> std::expected<void, EngineError>;
    // The safe point: input has been read and the ImGui frame is open; no world is being updated or rendered.
    // frame.update(world, mode) picks the worlds that update this frame: Play runs every system, Edit only
    // those that opt in (System::runsInEdit), R8. frame.render(world) picks the one that renders. The shell
    // sets the rest of frame.reply here too.
    virtual void onFrame(FrameContext& frame) = 0;
    // At the safe point before onFrame, for each world whose scripts asked to end the game: ends the run by default,
    // stops play in the editor.
    virtual void onQuitRequested(FrameContext& frame, world::World& world);
    // The window's close request, outside the frame: false keeps the window open (E5, unsaved changes).
    virtual auto canClose() -> bool;
    // The shell's passes for one main view, after the game's, on every rebuild of the frame graph (the editor's overlays):
    // the reply's views (their names) or its graphRevision changing.
    virtual void buildGraph(render_graph::GraphBuilder& graph, const render_passes::DefaultPassesDesc& desc,
                            const render_passes::ViewContext& view);
    // First in the engine's teardown, while the worlds, the frame graph and ImGui exist.
    virtual void onShutdown();
};
```

With several worlds (R7, [#194]) the shell decides which worlds tick, each by its own clock: `GameShell`
the main world in `Play`, `EditorShell` the edit world in `Edit` or the play world in `Play`. A world it
doesn't update stands still, clock included, and begins with its first update. The main world renders
unless the shell renders another.

### Frame loop (owned by `Engine::run`)

`Engine::run` loops over `Engine::frame`, which runs steps 1 to 5 once and returns a failure as an
`EngineError` that `run` logs.

```
1. platform     window events; input update. Capture flags come from the last frame's reply (viewport focus), not raw
                ImGui flags; the frame graph follows the views (RenderView names and extents) and the graph
                revision of the last frame's reply (the first frame: the reply onStartup filled, which the graph
                was built for): rebuilt when the names, which views have a world of their own or the revision
                changed, once for all, else resized when an extent changed. A minimized frame stops here and keeps that reply, rebuilding nothing
2. UI + edits   Presentation: ImGui NewFrame
                what the worlds' scripts asked for last frame: player data saves, then rebindings, then the
                player's settings (not in the editor), then quits (shell.onQuitRequested), then scene changes, then save game loads
                shell.onFrame(frame)    <- the editor builds its UI and applies edits directly (safe point),
                                           and fills this frame's reply, which the rest of the frame reads
                Presentation: ImGui::Render() -> draw data ready
3. simulate     the capture again (a shortcut's key stays from the game); the reply's cameras and canvas input;
                the worlds in the reply's updates: deferred commands, then the phases
4. render       the shown world, and each world a view names; each view's passes, in its scope, through its camera into its target: the game's
                scene passes, the shell's (Shell::buildGraph: world overlays such as a DebugLinePass), then the
                game's canvases over both (a view with a world of its own: the engine's scene passes, then that
                world's canvases); the UI pass then records the ready draw data onto the swapchain image
5. present
```

- **Why edits come before the update:** an edited `Transform` propagates (TransformSystem) and renders
  in the same frame. If the edit came after the update, the frame would show the old state, and a
  static entity marked dirty would wait a frame.
- **Why this is safe:** frames in flight hold GPU copies only. The passes read the registry while the
  frame graph records (step 4), so between steps 2 and 4 nothing reads CPU state. `World::defer` stays
  for scripts and systems, but the editor no longer needs it.
- **What changes in the render graph (R3):** `UiPass` stops calling the build callback and only records
  the draw data. In headless mode `Presentation` sets `io.DisplaySize` to the target size and runs no
  platform backend. That gives a headless editor run with a screenshot (E9's smoke test and the design
  review in E8).

### Worlds and play-in-editor

- **Edit world:** instantiated from the open scene file. It never runs scripts. In `Edit` mode only the
  systems that opt in run (TransformSystem, CameraSystem, AnimationSystem, ParticleSystem), so moved entities update and nothing
  plays; an Animator shows its clip at its time, 0, the pose the game starts with, and an
  AnimationLayer adds nothing to it. Particle emitters are the exception: they play as a preview, and start over when they
  are done or one of their fields is edited.
- **Play world:** Play captures the edit world with `serialize::saveScene` (in memory, no text) and
  instantiates that `Scene` into a new `World` (`Engine::createWorld`), which gets the engine's and the
  game's systems (R7) and its own clock, and begins with its first update in `Play`. Stop destroys it. Pause stops updating it; Step runs one fixed-step
  frame. Instances come back through their holders' `SceneInstance`, as they do when a file loads.
- **Game state:** Play first resets the game's state to its defaults (`Engine::beginPlay`), so each play starts as a
  fresh run does. Player data is read from its files again: what a play saved is in the next one (and in a development
  run of the game, which uses the same files), what it only changed is not. The player's settings are never applied in
  the editor, whatever a script asks: playing must not resize the editor's window, nor the
  player's volumes change its buses.
- **Rebindings last for one play:** a script can change the input map in the editor too, but `input.json` is neither
  read nor written, and the next Play starts with the project file's map (`Engine::beginPlay`). A file left from a
  development run would hide a change to the project file.
- **Scripts that change the scene:** a script's `loadScene` replaces the play world's entities with a scene file as
  last saved, and `scene()` names the open document's file, so a restart leaves out its unsaved edits. The edit world
  and the open document stay as they are. A script's `quit()` stops play.
- **Identity across play:** a world's root scene keeps its local IDs ([`0008-asset-sources-and-import-cache.md`](adr/0008-asset-sources-and-import-cache.md)), so the play world's
  entities have the edit world's `StableId`s. Selection survives Play and Stop unchanged.
- **Edits during play** go to the play world and are lost on Stop, as in Unity. They don't enter the
  edit world's undo stack: play has a history of its own. The UI is tinted while
  playing, so nobody mistakes the play world for the edit world.
- **Document edits during play** (materials, sockets, import settings, UI documents) stay after Stop, since both worlds
  share the documents. Stop adds their undo entries to the edit world's history, in order
  (`UndoStack::appendDocumentEdits`, [#1109]), so Ctrl+Z takes them back and then goes on with what came before Play. An
  entry that also edits the play world keeps its document edits alone. What was undone during play is not added, and the
  edit world's redo side is dropped if anything is.
- **Instances per world:** each world gets its own `InstanceStore` and `InstanceBridge` ([#194]).
  Play and Stop switch which world's `FrameScene` the shared views of the frame graph render. A view that
  names a world of its own (`RenderView::world`, [#1178]) draws that one beside it in the same frame, unshadowed, with
  its own instances, lights, skinning and pass settings and that world's canvases, but without the game's and the
  shell's passes; its canvases take no input. A world is drawn in one place only: it is the one that renders, or one
  view's ([`0012-views-as-scoped-subgraphs.md`](adr/0012-views-as-scoped-subgraphs.md)). The shell updates the worlds it
  wants moving.

### Viewport and the editor camera

- **The scene renders into a viewport texture (R5), not the swapchain.** The texture is sized to the
  viewport panel, and the graph resizes when the panel size has been stable for a few frames, to avoid
  thrashing during a drag. `ImGui::Image` shows it through a UI texture ID (R6). The UI pass declares
  a read of the viewport texture, so the graph orders the scene passes first. The runtime flavor keeps
  rendering straight to the swapchain, with no extra copy.
- **The editor camera belongs to the editor, not the world.** It has a position, yaw/pitch, FOV,
  near/far and a speed. It is never an entity, so it can't end up in a scene file or be moved by a
  script. Its `RenderView` becomes a view of the frame scene, in place of the main camera's that
  `extractFrameScene` takes from the world (see [`0012-views-as-scoped-subgraphs.md`](adr/0012-views-as-scoped-subgraphs.md)). In play mode the viewport shows
  the world's main camera, and "eject" switches back to the editor camera while playing (nice to have).
- **Controls:** RMB + WASD/QE to fly (wheel changes the speed, which the speed field shows), Alt + LMB to orbit,
  MMB to pan, wheel to dolly, F to focus the selection (its bounding sphere). The right press flies at once; its release
  is a click when the cursor stayed within ImGui's drag threshold and no fly key or wheel step came while it was held
  (`FlyClick`, no timer). A right click picks under the cursor, selects the entity (keeping a selection it belongs to) and
  opens its hierarchy row's menu (`drawEntityMenu`), or the Create menu on empty space. Z is up, matching [`0008-asset-sources-and-import-cache.md`](adr/0008-asset-sources-and-import-cache.md).
- **Overlays** ([#325]): the tool buttons sit in the image's top left corner. The top right holds the camera speed,
  a field marked with a gauge that drags to change it (logarithmically, 0.01 to 1000 units per second) and takes a
  typed value on a click, and the stats toggle. Below them the navigation gizmo shows the world axes in the camera's
  orientation; the positive ends are discs labelled X, Y or Z, the negative ends dim rings without a label (it shows
  while one is hovered, as in Blender), and a click views the pivot from that side, at the same
  distance (the clicked end then points at the viewer; from straight above or below the heading stays). While the
  toggle (kept in the preferences) is on, the stats overlay below the gizmo shows the Statistics panel's summary:
  entities, draw batches and instances, and the main view's drawn instances of its drawn, culled and occluded ones
  ("–" when it had no camera; the panel lists every view's drawn, culled and occluded instances). Every overlay is an
  ImGui item, so a click on one neither picks nor starts a camera drag; they scale with `theme::scale()`, stay in full viewport and are hidden in play.
- **Show menu** ([#940]): the tool buttons' eye opens it, lit while any entry is on; its checkboxes are kept in the
  preferences. Icons (on), Grid (on), Culling bounds (off), Light ranges (on), Camera frusta (on),
  Post-process volumes (on, [#987]) and Decal boxes (on, [#1098]), the last four each for the selection (the default) or for all. Every shape but the icons is a depth-tested line in the world: dimmed where the scene hides
  it and drawn under the game's canvases. `EditorShell::buildGraph` adds two passes per view, `render_passes::GroundGridPass`
  for the grid and over it `render_passes::DebugLinePass` ([#935]) for the others, whose lines `Viewport::drawShapes` refills
  every frame, after the panels drew; they draw nothing in the game view (play) or in UI mode.
  - *Grid:* endless lines on the ground (Z = 0), every tenth one brighter, with the X and Y axes through the origin in
    their colors. The shader (`shaders/ground_grid.slang`) computes them per pixel: the spacing is a power of ten, 1 cm or
    more, that keeps a cell at least about 8 pixels wide, so it grows with the distance; the finest lines fade in and out as it
    changes, and the grid fades out towards the horizon and the camera's far plane. It reads from close up, far away and
    below.
  - *Culling bounds:* each selected entity's mesh's world bounding sphere (what culling tests), as three circles in
    its own axes, the active one's strongest; a scene instance's root without a mesh draws none, nor does a
    skinned mesh, whose culling sphere follows its joints. The brackets stay the selection mark.
  - *Light ranges:* in the light's icon color, dimmer when not selected: a point light's range as a sphere, a spot
    light's outer cone (its sides the range long) and its inner cone dimmer, a directional light's direction as a 2 m
    arrow (every directional light's, though the renderer lights only the world's first). A range of 0 draws nothing.
  - *Camera frusta:* the near plane and the edges out to the far plane or 10 m, whichever is nearer, cut by a
    rectangle there, at the viewport's aspect (the play view's).
  - *Post-process volumes:* a bounded volume's box (the unit box its transform places, which `resolvePostProcess`
    weighs by) and, dimmer, that box grown by its blend distance in meters on every side: how far the blend reaches
    along each face (its corners reach further than the weight, which falls off rounded). An unbounded volume draws nothing.
  - *Decal boxes:* the box a decal covers the surfaces in (the unit box its transform places) and an arrow along its
    projection, in the decal icon's color. The arrow is as long as the box's longest side and ends half of it
    before the center, so it points at the box from the side the image is seen from, clear of the icon. A decal the
    renderer leaves out (no material, or a box without volume) shows its box all the same, and its arrow unless the box
    has no depth.
- **View-mode menu** ([#937]): the tool button after the Show menu (Lucide `layers-2`, lit while the mode isn't Scene
  color) picks what the image shows: Scene color, Albedo, Normal, Ambient occlusion, Roughness, Metallic, Emissive,
  Shadow cascades or Light clusters (`viewModeNames`, the display names beside `EnumNames`' save names). It sets
  `viewMode` of the lighting settings the graph's passes read (`lightingSettings`, the pass in the viewport's
  scope whose `settings()` type is `LightingPass::Settings`, so the asset editors' previews keep showing the scene color): a pass setting, not a preference, so it holds in every
  main view of the shown world, in play too, until the editor exits. A channel shows the G-buffer alone, as it is: the forward pass
  records nothing (no sky, blended surfaces or sprites; black where nothing opaque drew) and `PostProcessingPass`
  skips bloom, exposure and tone mapping, keeping only the target's encode. Temporal anti-aliasing stays on, so a
  switch blends over a few frames, and auto exposure meters the channel and adapts back for a second after Scene
  color returns. While a channel shows, the image's bottom-left corner names it (above the release hint), so a
  screenshot says what it shows.
- **Canvases** ([#676]): the game's UI canvases draw on the viewport's image as on the window. The "Show UI" tool
  button (on at startup, not saved) hides them in edit mode, to edit the scene under them; play mode always shows
  them, so a play session shows what the game shows. While the game has the input, the reply's `gameCursor` maps
  the cursor on the image (`Viewport::imageRect()`) into the view's pixels, stretched as the image is while a new size
  settles; off the image, under a window over it or on a button drawn on it, the canvases get no pointer.
- **Gizmos:** ImGuizmo, drawn into the viewport window's draw list and clipped to the image rect. It has
  translate, rotate and scale, a local/world toggle, and per-mode snap values from the editor
  preferences (Ctrl inverts snapping, and the snap button lights while snapping is in effect). W/E/R/Q work only while the viewport is focused. One drag is one
  undo command: the transform is captured when the drag starts and committed when it ends.
- **Picking:** at first a CPU ray against each `MeshRenderer`'s world-space bounding sphere
  (`StaticMesh::bounds()`), nearest hit, with Alt-click cycling through overlapping hits. Lights,
  cameras, particle emitters, decals, billboards and audio sources ([#1098]) get screen-space icons drawn with the
  viewport draw list, and those are clickable too, each within its drawn radius; a billboard is picked by its icon, not
  its quad, and an entity with several of these components has an icon for each. A light's icon takes the light's
  color, the others their token's; icons farther than 10 units shrink and fade, down
  to 40% of the size and 35% of the opacity at 40 units, and the selected one draws on top. The Show menu's
  Icons hides them (hidden icons can't be clicked), remembered in the preferences. Corner brackets show what
  a click picks by, the projected bounding sphere or else the icon: accent around the selected entities (the
  active one's stronger), dim around the one under the cursor, which is picked again when the cursor moves with
  no button held. A selected skinned mesh gets them too, around the sphere of its current pose, though a click doesn't pick
  it. A sphere reaching behind the camera shows none. A GPU ID buffer is a later improvement (nice
  to have).
- **Input routing:** the editor camera gets input while the viewport is hovered or RMB is held. The
  play world gets game input only while the viewport is focused in play mode; it shows "Shift+F1 releases
  the input" meanwhile. Shift+F1 drops the viewport's focus and shows the cursor again, and a click on the
  viewport gives the input back. The shell sets the capture flags: ImGui's, plus everything while the
  viewport is hovered or the camera is being dragged. While the game has the input, only chords with a
  modifier run in the editor (plain keys are the game's; only the play chords while a game's text field has the
  focus, see Shortcuts), and the key of one is kept from the game from
  the frame it is pressed (the engine asks for the capture again after the shell's frame) until it is
  released. Holding Ctrl alone still reaches the game, which may use it (the movement controller's slow
  walk). In play mode without the input the shell keeps all of it, so neither the scripts nor the canvases get
  any: no hover, no presses, no keys.

### Reading and modifying data (the technical UI side)

The flow is one-way: **panels read the world through the registry, and every change goes through a
command.**

```
Inspector (ImGui)          editor-core                       runtime
─────────────────          ───────────                       ───────
for each component type t  property_model(t, meta)    <-    TypeRegistry: TypeInfo, FieldInfo, FieldMeta (R2)
  the entity has:          -> rows {label, widget,          ComponentStorage attachment: find/add + remove,
                                                            changed (R1)
  draw rows                   value = getter(ptr)}
widget edited  ──────────> edits.begin / change / commit
                           ─ begin:  remember old Value
                           ─ change: apply live (setter + changed hook, R1), no history entry
                           ─ commit: push SetField{id, type, field, old, new} (merged)
Ctrl+Z  ─────────────────> undo: SetField applies old ───>  setter + changed hook
```

- **Entity references are `StableId`s** in every editor structure: selection, commands, ImGui IDs
  (`PushID` on the 64-bit ID). The `world::Entity` is looked up at use, so a command still works
  after its entity was destroyed and recreated by undo (`Registry::createWithId`).
- **Widgets map from `FieldKind` plus metadata (R2):** Bool → checkbox; Int/UInt → drag (or a slider
  with a range); Float/Double → drag with a step, and the `Angle` hint shows radians as degrees;
  Vec2/3/4 → axis-colored drags, and the `Color` hint shows a linear color picker that edits in sRGB
  ([`0008-asset-sources-and-import-cache.md`](adr/0008-asset-sources-and-import-cache.md)); Quat → Euler degrees; Enum → combo from the `EnumEntry` list; String → text field (each change is written as it is
  typed, one undo entry per edit), and the `MultilineText` hint shows a field about four lines high, with its
  own scroll, where Enter types a line break; AssetRef → an asset slot that shows the asset's kind icon and short name (a
  file's name without folder and extension, a part's key without the type prefix: `assetDisplayName`;
  the full path in the tooltip), opens a picker of the field's asset type (a search above the list,
  Enter picks the first match, the assets by name with their file's name, "None" first), accepts drops
  from the browser. The mapping is a pure
  function in `property_model`, unit-tested ([#133]'s "field-to-widget mapping").
- **Quaternions in the inspector:** converting quat → Euler every frame makes a drag jump at the
  gimbal boundaries. While a rotation field is being dragged, the property model keeps the Euler
  angles it started from and derives the quaternion from them. It re-reads the quaternion only when
  nothing is active.
- **Change hooks (R1):** after a write, `ComponentStorage::changed(registry, entity)` runs. For
  `Transform` it calls `markStaticDirty` on non-dynamic entities, in one place instead of in each editor widget; the
  `TransformSystem` would find the write by itself too
  ([`0023-global-transforms-follow-by-comparison.md`](adr/0023-global-transforms-follow-by-comparison.md)). For `MeshRenderer` it calls `invalidateStatic`. The editor stays generic.
- **Entity properties and required components:** the inspector shows name and ID (read-only, with a
  copy button) as the entity's header. Only registered components get sections, so GlobalTransform,
  ComputedTransform, the hierarchy links and StaticDirtyTag never appear. Type metadata (R2) marks `Transform` as
  `required` (no remove button, since `Registry::create` always adds it). That replaces
  `ComponentTraits`. Tag types (DynamicTag, MainCamera) are components with no fields: they show a
  header without a body.
- **Scripts:** a "Scripts" section lists the entity's `ScriptEntry`s, each with its registered fields
  through `ScriptEntry::object`. The one "Add..." popup lists the registry's script types after the components. Attach
  and detach are commands. Attaching a script also adds the components it needs (`TypeBuilder::needs`) that the entity
  lacks, in the same undo entry; detaching leaves them, and a needed component can be removed like any other.
- **Instance members are edited through overrides** ([#142]). Entities created by a scene instance
  carry `InstanceMember`, and `saveScene` leaves them out: the holder recreates them. Their component
  fields stay editable (the inspector, Reset, Paste, the gizmo), and each edit records an override on
  the holder's `SceneInstance` (`OverrideEdit`), which the scene file saves; an accent bar marks the
  overridden rows and "Revert Overrides" in a section's menu drops them, writing back the values a fresh
  instance has (an entity reference with the world ID placing gives it, [#899]). An edit of a field that
  decides about others (a Collider's shape) overrides only the fields it changes, and its undo writes back
  every field active before it, with the overrides they had ([#900]). Names, scripts, components and
  the hierarchy stay the scene's. Entities of an instance nested in another are read-only (a note says
  so, the hierarchy locks them, the gizmo leaves them out). Edit > Unpack (also in a row's menu) makes an
  instance's entities plain entities of the scene. The holder's `SceneInstance` comes and goes only with those
  entities (placing the scene, Unpack, Delete): the Create menu and "Add..." leave it out, its Remove is greyed
  out, and the commands behind them refuse it (`isInstanceLink` in `editor_core/commands`), since a holder without a
  scene shows nothing and members without their holder's link are not saved. Instancing a scene that holds the scene being
  edited is refused, and so is pasting an instance that holds it ([#896]).
- **Multi-edit** ([#582]): with several entities selected, the inspector reads "N entities" and shows the components
  all of them have (editor core's `sharedComponents`), in the active entity's order, without scripts. A field whose
  values differ is mixed (`mixedFields`, per element for vectors): a dash in place of the number, an indeterminate
  checkbox, "Mixed" for enums, strings, asset slots and colors. An edit writes the same value to every entity as one
  undo entry ("Edit PointLight.color on 3 entities", a continuous `UndoGroup` while dragging); of a vector other than a color only the
  elements the widget edited (the axis dragged or reset, `VectorElements`), also one the active entity already had. Reset, Paste, Add and Remove apply to all of them; Copy copies the active entity's. Add and
  Remove need every entity to be plain, and a locked one makes the fields read-only.
- **Custom drawers are the exception.** The generic drawer plus metadata covers every built-in type.
  A drawer registry keyed by type name (editor-side) exists for the few that need more (a future
  `SkinnedMesh`, curves). A game registers drawers from its editor-only sources. Nothing in the
  runtime knows about them.
- **Reset and copy:** a right click on a component or script header opens a menu of Reset (the values of a default instance, `TypeInfo::create`), Copy and Paste (field values as one JSON object
  of `toText` text on the system clipboard, in `editor_core/component_text`; a paste only applies to the same type and skips
  read-only fields) and Remove (Detach for a script). Reset and Paste are one `ComponentEdit` each, so one undo
  reverts them. An entity's ⋮ menu beside its name offers Copy ID; the ID otherwise shows in the name's tooltip.
  The "Add..." popup's search field filters components and scripts by name and category; Enter adds the first match.
- **Structural edits are commands too:** Create, Destroy and Duplicate store the entity's subtree as a
  `serialize::Scene` snapshot (R9), so undo restores it with its IDs and Duplicate gives the copy new
  ones. Copy puts the selected roots' snapshots on the system clipboard as a subtrees document
  (`serialize::writeSubtrees`), each root with its world transform; Paste creates them with new IDs after the active
  entity, each root keeping its world pose (`copySubtrees` / `pasteSubtrees` in `editor_core/commands`), so entities
  move between scenes and editor instances. Cut is Copy then Delete as one undo entry.
  Add and Remove component store the component's field values. Reparent stores the old parent and the
  sibling index (R11).
- **Undo stack:** commands with `apply` / `revert` on a `World`, merged by key (same entity, type and
  field, within one interaction), with a saved marker. The dirty flag is "position != saved". It is
  pure and tested on a device-less world ([#165]). Edit → Undo and Redo name the edit they would take
  ("Undo Move 'Helmet'", `editTitle` in `editor_core/edits`; [#281]). An entry that no longer applies (what it names
  is gone) is rolled back, so the world stays as it was, and is dropped with the side of the history it was on: a
  console warning names it, and a saved state among the dropped entries leaves the scene dirty until the next save ([#893]).
  An edit of a file that is gone doesn't stop undo and redo ([#1244]): they step over one of a removed skeleton's sockets
  or of a removed file's import settings with a warning, and one whose loaded material or skeleton refuses the value
  changes the document alone, with a warning, so the asset shows it once it loads again. A new edit that the loaded asset
  refuses changes nothing.
- **Hierarchy:** rows come from the entity hierarchy, read through `Registry::parent` / `Registry::children` and
  walked iteratively, with a name filter (matching rows keep their ancestors). Drag and drop reparents and reorders,
  rejecting cycles (`Registry::isInSubtree`). Roots keep their creation order: a root row's top and bottom edges take
  only a drag that moves a child, which becomes a root ("Make a root entity"; `rowDropZone` in `editor_core/hierarchy`).
  F2 renames, Del deletes, Ctrl+D duplicates, F frames the entity. One Create menu (Empty, then
  an entity of each creatable component type, by category a separator apart, each with its icon and no submenus, so
  anything is one click away; one undo entry each, the new entity selected and named at once) sits behind the "+"
  button beside the filter and in the Entity menu, and makes up the window's context menu; a row's context menu
  selects the row first and offers Rename, Cut, Copy, Paste, Duplicate, Delete and Focus, named after the action registry, with the
  Create menu's items below them, which create a child of the row (not for a scene instance's members). A right click on
  the entity in the viewport opens the same menu (`drawEntityMenu`). "All Entities", a flat list of every entity, is a
  debug panel.
- **Content browser (R10, the Content panel):** a folder tree over `AssetDatabase::entries()` with two roots, the project
  and the engine content (read-only, shown dimmed; Lucide `folder-root` and `package`, folders `folder` and
  `folder-open`). Right of it, a breadcrumb of the open folder's path (each folder a button, an Up button
  before them) over its contents in one of two views, picked in the toolbar: a list, each file's sub-assets
  expandable below it, or (the default) a grid of tiles with large icons and names on up to two lines, a model's
  sub-assets shown after it (filled) by a button at its tile's edge. Only the list's arrow and that button show the
  sub-assets. Every line carries its kind's icon in
  its kind's color (the theme's asset icon tokens); a click selects it, a double click enters a folder,
  opens a scene file, or a material file, a texture (a file or one embedded in a model), a UI document, a model file
  or a model's mesh or skeleton in its asset editor.
  A right click opens a menu: Open (what a double click opens), Instantiate (a model or scene, under the active entity or as a
  root, as a drop on the hierarchy), Copy ID and Copy Path, the items that don't apply disabled; a folder's offers Copy
  Path. The toolbar's New Material writes `New Material.material` (the PBR template, nothing set) into the open folder of the project and opens it;
  New UI Document writes `New UI Document.ui` (a root `Control` named "Root" with `FullRect` anchors) and opens it. Search and a type filter cover both views. A drag carries an `AssetId` payload with its type:
  dropping it on an asset slot assigns it (type-checked), and dropping a `Scene` or model on the
  viewport or hierarchy instantiates it (`AssetLibrary::instantiateScene` with a parent; models
  become scenes in [#140]).
  The editor rescans the asset folders about twice a second and reloads what changed ([#143]); the Rescan button
  does it at once.
- **Asset editors** ([#1176]): an asset opens in a window of its own, one per asset ID, titled by its file's name as
  written (not in capitals, as file names differ by case), a part's
  followed by its key ("Fox.gltf · Skeleton/Fox"), with a `*` while it has unsaved edits. Opening an open asset focuses
  its window. `assetEditorKind` (editor core) names the kind of editor that opens an asset, and the `Workspace`
  makes it with the factory added for the kind (`addAssetEditor`); a panel asks for one with
  `EditorContext::requestOpenAsset`. An asset that fails to open gets no window but a console warning with the reason.
  Closing a window asks nothing and discards nothing: the edits stay in the session's document, which Save writes and the
  unsaved-changes prompt covers, and opening the asset again shows them. An edit still going on counts ([#1255]): Save, Save
  As, New, Open and the editor's close request first apply a name still being typed and end the undo entry of a drag
  (`AssetEditor::commitEdits`), as closing or hiding the window does. A socket's name field keeps the keyboard, and what is
  typed or dragged after it is a new edit. The windows stay open through Play, Stop and
  another scene, since the assets belong to the project; the editor starts with none open. Where they sit is under
  "Layout". `--editor-edit-asset <path or asset ID>` opens one on the first frame, a headless check that its editor showed
  the asset (one with a preview: that it drew something; a UI document's: that its image showed the laid-out controls); that
  frame waits for the assets the editor asks for. The ID (16 hex digits) names a part of a file. `aegis_add_game`'s
  `EDITOR_ASSETS <scene> <asset>...` runs it per asset, a path or `<name>=<asset ID>`
  (`game-examples-editor-asset-brushed_metal`, `game-examples-editor-asset-fox_mesh`,
  `game-examples-editor-asset-embedded_texture`, `game-examples-editor-asset-hud`).
- **Previews** ([#1180]): an asset editor's preview is a `PreviewScene`: a world of the editor's own
  (`Engine::createWorld`), seen through a camera of its own and drawn as an image in the window. It is lit by the
  previews' sky (`assets::engine::previewSky`) and one directional light without shadows, and its owner adds what it
  previews; a UI document's preview has no light, takes no camera input and renders at a size of its own
  (`PreviewScene::Desc`). A left drag on the image orbits, a middle drag pans, the wheel dollies and a double click frames the
  contents. The world is never the `EditorContext`'s, so the hierarchy, the inspector, the entity counts, Save and Play
  don't see it. It updates in edit mode, while playing too, in the frames that draw it.
  Each preview in sight has a view of the frame graph, "Preview", "Preview2", ... (`PreviewViews`, by the rules of
  `PreviewViewPool` in the editor core), which draws the preview's world beside the viewport's. The views are given out at the end of
  the frame: a preview that comes to the front takes over the view of the one behind it, which rebuilds nothing, and only
  when none is free a view joins, which rebuilds the graph once. In the frame in which a preview gets its view the window's
  background shows. A view without a preview draws an empty world and leaves after 120 frames. Full viewport covers the
  docked previews: they count as out of sight, but no view leaves until it ends. Closing the window calls
  `AssetEditor::close`, which destroys the world.
- **Material editor** ([#141]): the asset editor of a material file (`.material`). A preview ([#1180]) shows the
  material on a sphere, a cube or a plane, picked by the three buttons on its image, which keeps the camera's direction:
  a square of up to 45% of the window's height above the parameters, or, in a window wider than high, of up to 45% of its
  width at their left. An edit shows in it in the same frame as in the scene. While the material loads, or when it failed,
  the preview's place says so. The parameters scroll by themselves: a row per parameter of
  its template (PBR or unlit) in block order, showing the file's value or the template's default. A number drags only inside its
  template's `min` and `max` ([#897]; `pbr.template` keeps metallic, roughness, ambient occlusion, alpha and alpha cutoff
  in 0 to 1); a file's value outside them is shown as it is and clamped at its next edit. A parameter the file sets has its
  label in the accent color and a reset button, which removes it from the file (as a texture slot set to None does).
  Above them, an Alpha Mode and a Cull Mode row pick the material's variant ([#419]), as a `MaterialModeEdit`;
  Mask is offered only by a template with an alpha cutoff (PBR).
  `MaterialDocuments` (editor core) keeps every material file opened in the session with its edits; a `MaterialEdit`
  on the one undo history changes the document and the loaded material (`AssetLibrary::applyMaterialFile`), also while
  playing (Stop keeps the edit and its undo entry), so every scene using it shows the edit at once. Save writes the edited material files before the scene, the
  `*` and the unsaved-changes prompt cover them, and Don't Save reverts them. A file changed on disk reloads ([#143]):
  an open document without unsaved edits reads it again; one with them keeps them, puts them back on the reloaded
  material and warns. If the file names another template now, the version on disk wins: the document reads it again and
  its unsaved edits are dropped with a warning ([#1246]). A document holds its loaded material, so the reload reaches one
  that no open scene uses. A file renamed or moved with its ID keeps its document, which takes the new path for its window,
  the prompts and the warnings (`EditorSession::followMovedFiles`, the skeletons' and UI documents' too; [#1245]); only the
  undo entries made before keep the old name in their titles. While the file names another template than an edit's, undo
  and redo step over the edit with a warning. A material file removed from the project keeps its window and its unsaved
  edits, with a note that they can't be saved and, while there are any, a Discard Edits button, which reverts that document
  alone and is no undo entry. A model's materials don't open, and engine content opens read-only: "Extract material" is
  [#245].
- **Model and mesh editors** ([#1181]): the asset editors of a model file and of one of its meshes (a `StaticMesh` part).
  The mesh's edits nothing, the model's only its import settings (below). Each has a preview ([#1180]), laid out as the material editor's (`layOutPreview`), whose camera frames
  the bounds of what it shows once those are known.
  The model's is an instance of its scene, as placing the model gives (`AssetLibrary::instantiateScene`), in its bind pose.
  Below it are the vertices, triangles and meshlets of all its meshes, each counted once however many nodes draw it, its
  import settings, and lists of its meshes (with their material and counts), materials, skeletons (with their joint count) and animation clips. A
  double click on a mesh or a skeleton opens its editor; a model's materials open nothing ([#245]).
  The mesh's shows it alone, with the material of the first primitive that draws it, turned by the model's root rotation but
  by no node's transform, so its size is the file's own. Below it are its counts, the center and radius of its bounds in the
  file's axes, whether it is skinned, and its material's key.
  While the model loads, or when it failed, the preview's place says so, not the cube that stands in for it; an asset gone
  from the project gets a note. A reload makes the preview's entities again and reads the counts again, and the camera stays.
  A reload reads no model's node tree again (`AssetLibrary::reload`), so the preview, like the placed instances, keeps the old
  tree with the new meshes.
- **Skeleton editor** ([#975], [#1177]): the asset editor of one skeleton (a `Skeleton` part of a model file, opened
  by a double click on it among the model's parts in Content or by its Open), so a model's skeletons open side by side;
  with several skins, a combo opens the model's others. The window opens at once and says that the skeleton loads until
  its model has. Its sockets ([#738]) are rows: name, joint (a filterable combo of the skeleton's joints)
  and translation, rotation and scale (the property grid's widgets), each with Remove, then Add, which names a new socket
  `Socket`, `Socket 1`, ... on the joint picked in the tree below: the joints, indented below their parents, with a
  filter, read-only. A reimport that removes the picked joint unpicks it, so Add uses the root again. The combo leaves out
  a skeleton that a reimport removed, whose ID the sidecar keeps, unless the window shows it. A socket name is unique in
  its skeleton (`checkSocketName`). `SkeletonDocuments` (editor core) keeps every skeleton opened in the session with
  its edits; a `SocketEdit` on the one undo history changes the document and the loaded skeleton in
  place (`AssetLibrary::setSkeletonSockets`), also while playing (Stop keeps the edit and its undo entry): attachments look sockets up by name on every update, so they show the edit on the next frame, and a drag
  of an offset is one entry. Save writes each edited model's sidecar before the scene, read again and written once
  through `ProjectStore::writeSidecar`, which records it in the database, so nothing reloads; the `*` and the
  unsaved-changes prompt cover them, and Don't Save reverts them. A reimport or a sidecar changed on disk publishes a
  new skeleton: a document without unsaved edits takes its sockets; one with them keeps them, puts them on it and
  warns; one whose skeleton is gone (`AssetSlot::missing`) turns read-only, its edits dropped with a warning, and its
  window stays. While the model file is broken (a half-written export) or deleted with its sidecar still there ([#1254]),
  the edits stay, with a warning, the window says why the skeleton didn't load, and the edits go back on it once the
  model loads again. Save writes them for a broken file, as the sidecar is not part of the import. Engine
  content's skeletons, and those whose sidecar is not in the written form (comments, unknown keys, hand edits: the
  library keeps such a sidecar as it is), open read-only with a note. No gizmo: the attached prop shows the offset.
  `--editor-edit-skeleton <id>` opens a skeleton on the first frame, a headless check that its editor shows it with its
  joints (`game-examples-editor-skeleton`).
- **Texture editor** ([#1182]): the asset editor of a texture, a file or one embedded in a model. It shows the image,
  fitted to the window at first: the mouse wheel zooms around the cursor, a drag with the left or the middle button pans,
  and Fit and 1:1 reset it (`ImageZoom`, editor core). The zoom counts mip 0's texels, so another mip keeps the image's
  place; a texel larger than a pixel is drawn unfiltered. The mip combo picks Auto (the whole chain, filtered as in a
  scene) or one mip. R, G, B and A pick the channels: one alone, alpha too, shows as opaque grey, several as their
  colors, and with A among them the image is blended over a checkerboard. Below them are its size, format, mips and
  memory, and for a file whether it is sRGB, then its import settings (below); the texel under the cursor is in a tooltip. The colors are those a
  shader samples, encoded for the display: a texture whose `srgb` is on looks as in an image viewer, and one whose `srgb`
  is off looks brighter, so a wrong Color Space shows. Alpha alone is shown as stored. The zoom, mip and channels are not
  saved. The window draws the loaded texture's image through a view of its own (`rhi::ImageView::Desc`'s
  mip range and swizzle, `Presentation::drawLinearImage`), so no frame-graph pass takes part and nothing rebuilds the graph.
  The view is made again when the mip, the channels or the image change (a hot reload brings a new image) and freed while
  the window is hidden. A texture that failed to load shows why instead of the fallback's checker, and one that is gone
  from the project a note.
- **Import settings** ([#1183]): a section of the texture and the model editor. A texture has a Color Space (Default,
  sRGB or Linear: `srgb` left out, true or false), a model Strict Names and the Color Space of each texture embedded
  in it, the same setting that the embedded texture's own window shows. A label is in the accent color while its
  setting is not the default. `ImportSettingsDocuments` (editor core) keeps one document per opened foreign file; an
  `ImportSettingsEdit` on the one undo history, also while playing (Stop keeps the edit and its undo entry), changes a
  setting of the document alone, and a line says that Save
  reimports the file. So the loaded asset changes only with Save, which writes these sidecars after the sockets', each
  read again first (`AssetLibrary::saveSidecar`), changes only the edited settings in them, and reloads each file as a
  changed source: the scene and the windows show it once the reload has published, and an undo after that leaves an
  unsaved setting to save again. The `*`, the unsaved-changes prompt (which names a sidecar once, also when its
  sockets changed too) and Don't Save cover them; an embedded texture's window has the `*` for its own setting, its
  model's for any. A sidecar changed on disk is read again, whether or not anything of its file is loaded: a setting
  with an unsaved edit keeps it, with a warning, and the others follow. While the file is deleted and its sidecar is
  there, the edits stay, with a warning, and can't be saved ([#1254]). A file whose sidecar is gone too, engine content and
  a sidecar not in the written form are read-only, as for a skeleton. Strict Names turns on only if the model would load
  with it (`AssetLibrary::checkStrictNames`: the names of its parts and of its nodes); otherwise the row shows the
  first name that is missing or repeated and nothing changes. Save checks it again, as an undo turns it on too.
- **UI document editor** ([#792], [#1184]): the asset editor of a UI document (`.ui`), so documents open side by side.
  Left are the document's controls as rows, indented, with an icon per control type and the name; right, or below them
  in a window higher than wide, the document as a canvas draws it, with a line between the two that a drag moves. A click
  on a row selects a control, Ctrl+click toggles it, Shift+click selects the range (`ControlSelection`, one for the whole
  editor: selecting in one window clears another document's selection). A double click in Content and New UI Document
  only open the window; the Edit button of a canvas's `document` slot also enters UI mode on that canvas
  (`EditorContext::requestUiMode`).
  *The drawn document* is a preview scene that holds one `UiCanvas` with the component's defaults, over black. It is
  drawn at the size picked above it, in pixels (`canvasSizes`, 1920×1080 at first, or a free one of 16 to 4096 per side,
  applied when its field is left), and fitted into the window. The canvas keeps its reference resolution of 1920×1080, so
  a size of the same aspect shows the same layout sharper or coarser, and another aspect shows how the anchors follow.
  Edits show in it in the same frame. A click on it picks as in UI mode (`pickControl`, `clickControl`) and the hovered
  and the selected controls have UI mode's outlines (`:control_image`); there are no handles, and the document gets no
  input. The size and the line's place belong to the open window and are not saved. When the file is deleted the rows and
  their edits stay, with the material editor's note and Discard Edits button, and the tree is published as it was last, so
  the image and the scenes' canvases go on showing what the rows do; likewise when the file can't be read again.
  `EditedUiDocuments` (editor core) keeps each as a live control tree with its edits, which
  stay when another scene opens. The inspector shows the selection that changed last (`EditorContext::inspected`):
  for controls, a header with the name (`ControlRenameEdit`, refused by `checkControlName` with the reason shown), the
  type and the control ID in its tooltip, then the property grid of their type, or of `Control` for several types,
  mixed values shown. Field edits (`ControlFieldEdit`) go on the one undo history, also while playing (Stop
  keeps the edits and their undo entries). Once a frame in which a tree changed, the editor session puts it in
  the document's asset slot (`AssetLibrary::fill`), so every canvas rebuilds its tree before Save, in edit and play mode,
  dropping what scripts set on it. Save writes the dirty documents atomically in their canonical layout (the first
  save of a hand-written file rewrites it), the `*` and the unsaved-changes prompt cover them, and Don't Save reverts
  them. A file changed on disk reloads: a clean document takes the reloaded one; a dirty one keeps its edits, is
  published over it and warns. A document holds its asset slot, so this reaches one whose window is closed and that no
  open scene shows ([#1245]). The rows change the tree ([#793]), each change one undo entry, through editor core's
  `ControlSubtreeEdit` and `ControlMoveEdit` ([#791]): Add (its button, under the active control or the root) and a
  row's Add Child list `creatableControls` with a search, then select the new control and rename it in its row; F2 or a
  double click renames in place (Enter or a click elsewhere takes the name, Escape drops it, a refused one shows why);
  an eye on each row records `visible`, hidden rows dimmed; Delete and Duplicate act on `selectedRoots`, never the
  root. Delete, Duplicate and Rename are the Edit menu's actions, which act on the controls while the inspector shows
  them and on the entities otherwise; Rename opens or focuses the window of the selection's document. Dragging rows (the selected roots, in tree order) onto a row's upper or lower
  edge puts them before or after it, onto its middle into it; `checkControlDrop` refuses the root, a drop beside the
  root or into a dragged control, and a name the new siblings have, with no drop marker and the reason in a tooltip.
  A reparented control keeps its place on screen: its offsets come from `offsetsKeepingRect` with the last layout of
  the edit world's canvas that shows the document (`uiCanvasShowing`: the selected entity, else the first as they
  draw), else of the canvas its window draws (`EditorContext::windowCanvas`); without one laid out it keeps its offsets.
  While playing only the window's canvas counts: the edit world doesn't update, so its canvas keeps the layout from
  before Play.
- **UI mode** ([#794]): the viewport edits one UI document's controls on the canvas of the edit world that shows it,
  where the game draws them (`Viewport::enterUiMode`). A canvas's Edit button enters it on that canvas
  (`uiCanvasShowing`, preferring the selected entity), and so does the UI tool button, first in the toolbar, for the
  document whose window had the focus last (`EditorContext::shownUiDocument`), on the canvas that shows it; entering turns "Show UI" on and has the
  inspector show the document's controls. Esc (after the drawer, the flyout and full viewport took theirs), the
  button, turning "Show UI" off, Play, another scene, and the canvas's entity or `UiCanvas` going away leave it; the
  document's window stays open, and closing the window doesn't leave UI mode. In it the camera still moves, but there are no icons, brackets, gizmo or entity picking; the
  toolbar shows the document's name and the tree's scale (`ControlTree::scale`), or why there are no outlines (no tree
  yet, a failed document, a canvas not laid out, like the hidden pause menu's). A click picks the topmost visible
  control under the cursor (`pickControl`: draw order, cut by the ancestors' clipping, mouse filters and the disabled
  state ignored, the root included) and selects it; Ctrl+click toggles, Shift+click adds, a click outside the root
  clears. The hovered control gets a thin outline, each selected one an accent outline, and the active one eight
  handles unless it is the root or a container places it, all from the canvas tree's rectangles of the last layout,
  mapped through `imageRect()`. Dragging a selected control's body moves every selected root that no container places
  (`draggedControls`); dragging a handle moves the active control's edges. Both start from the offsets at the press
  and add the pointer's travel in UI units, so resizing the panel mid-drag doesn't make them drift; with snapping on
  (Ctrl inverts it, as for the gizmo) moved edges snap to 8 UI units, a move by its left and top edges, keeping the
  size (`draggedOffsets`). One drag is one undo entry, "Move 'Score'", "Move 3 controls" or "Resize 'Score'": a
  continuous group of the offset fields' `ControlFieldEdit`s (`setControlOffsets`). `--editor-edit-ui <path>` opens a
  document in UI mode on the first frame, failing the run if it isn't a UI document, no canvas shows it, or UI mode is
  left before the end; `aegis_add_game`'s `EDITOR_UI <scene> <document>...` runs it headless per document
  (`game-examples-editor-ui-hud`).
- **Placing and anchoring in UI mode** ([#795]): a type dragged from the Add list of the edited document's
  window onto the viewport (one of another document's window is refused with a tooltip) goes under the control under the cursor (`pickControl`, whose outline lights up while it hovers), or the
  root outside it. It gets the TopLeft preset's anchors and offsets that put its top left corner at the drop point, its
  minimum size giving its extent (`dropOffsets`, snapped while snapping is on); under a container it is appended and
  placed by it. It is one undo entry ("Add Button 'Button'", `dropControl`), selected, and renamed in its window's row.
  The UI-mode toolbar's Anchors popup shows the ten `ui::AnchorPreset`s as diagrams; a pick gives the selected roots
  that no container places (`draggedControls`) the preset's anchors with offsets that keep their rectangles on the
  canvas (`anchorControls` with `offsetsKeepingRect`), as Godot's presets do, one entry ("Anchor 'Score' Bottom
  Right") of anchor and offset `ControlFieldEdit`s. The inspector's Layout group has the same popup above its anchor
  fields; for a document that neither a laid-out canvas nor its window shows (while playing, its window
  alone counts) it keeps the offsets. The active control's four anchors show as small triangles on its parent's rectangle.
- **Theme overrides** ([#796]): for one selected control, the inspector's Theme Overrides section, after the property
  grid, shows the control's own theme properties (`ui::Control::themeOverrides()`), which are not reflected fields, one
  `ui::ControlState` at a time (a picker, each state with its count). A row per set property, with a ⋮ menu whose Remove
  drops it: a color (linear, the Color widget), a constant, the font (a `Font` asset slot), the font size, and a style
  box (Flat or Texture, then its fields one per row, through the registered types `flatStyleBoxType()` and
  `textureStyleBoxType()`). Add Override offers the color, constant and style box names that the control's
  `themeType()` has in the default theme or in its nearest loaded theme, in any state, then Font and Font Size, leaving
  out what the state sets (`addableThemeOverrides`); a new one starts at the value the control gets now
  (`withThemeOverride`). Each change is one `ControlThemeEdit` of the whole set ("Edit 'Score' Theme Overrides"), a
  drag one entry. Fonts and textures are written by ID; the canvas requests them. Edit mode gives canvases no input,
  so Hover, Pressed and Focused show nothing in the viewport, and the section says so; Disabled shows while the
  control's `disabled` is set. Editing `.theme` files and theme variations is not part of it.
- **Scene files:** New, Open (a picker over the database's `Scene` entries), Save (Ctrl+S), and Save As
  (an in-editor path field inside the project, which writes a new native file with a new ID and adds
  it to the database). The title bar and the scene tab show `*` while dirty. Open, New and closing the
  window ask about unsaved changes (`Shell::canClose`, R12). There are no native file dialogs. A save
  writes a temporary dot-file next to the scene and renames it over the scene, so a failed save leaves the
  last good file ([#307]). A scene file changed on disk (a git pull, a text editor) is not reloaded: the console warns,
  and Save, which compares the file with what the editor last read or wrote (`SceneDocument::fileChanged`), writes
  nothing until the user chooses Overwrite, Reload (the scene's unsaved changes are lost, which the prompt says) or
  Cancel. Reload keeps the scene as it is when the file is no longer a scene file. Save writes the other edited files
  first, and one that fails (a full disk, a read-only file) stops the scene's save. One that is gone (not in the project,
  or a sidecar's model or texture not on disk) doesn't ([#1244]): a warning names it, its edits stay unsaved in the editor,
  and the scene and the other files are written.
  The New, Open or Quit that waited for the save is dropped then, as it would lose those edits; asked again, the prompt
  names only that file, and Don't Save loses only its edits. A file that comes back keeps them too, and the next Save
  writes them over it. `SceneDocument` (editor core) is
  the one owner of the current scene and decides what waits for the prompt; the shell draws the popups, and its
  editor session (`EditorSession`) performs the engine calls the document asks for once the panels are drawn, and opens
  the scene `Engine::start` loaded (`Engine::startupScene`, which `EditorShell::onStartup` hands to
  `EditorSession::start`) ([#393]).
- **Autosave and recovery** ([#307]): while the edit world has unsaved changes of its own (edits of material files,
  skeletons, import settings and UI documents don't count, `EditorContext::sceneUnsaved`), every few minutes (a preference,
  0 turns it off) and on entering Play, the editor writes it to
  `<project>/.aegis/editor/autosave/<scene ID>.scene` (`untitled.scene` for a scene never saved), never
  to the scene's file. Save, Save As and Don't Save delete it once such changes are saved or discarded. Without
  them it holds changes from before a crash that the world lacks: Save then writes the other edited files but not the
  scene, which would become newer than the autosave, and the autosave stays. At startup and when a scene opens, an
  autosave newer than the scene's file shows a bar above the viewport: Restore opens it as the scene,
  unsaved, with an empty history; Discard deletes it; an edit hides the bar. Headless runs neither
  write nor read autosaves.
- **Console:** a log sink (R13) feeds a ring buffer with level filters and counts, search, clear, copy and a
  Collapse toggle that merges repeated messages, while stderr output continues. A message with line breaks takes one
  row: its first line and a muted "+N lines", with the whole message in its tooltip; search, Collapse and the copies
  use the whole message ([#898]). A line's context menu offers Copy (the line), Copy All (the lines shown, as the Copy
  button) and Go to Subject (as a double click on a linked line). The status bar's Console button carries the warning and error counts in the same button while there are any, with the last problem in its tooltip
  ([#279], [#322]).

### Persistence

- **Layout:** `imgui.ini` goes in `<project>/.aegis/editor/imgui.ini` (per project, per machine, never
  committed, the one ignored folder of [`0008-asset-sources-and-import-cache.md`](adr/0008-asset-sources-and-import-cache.md)), with the pinned drawer panels in its `[Aegis][Drawers]` section, the
  folded side column in `[Aegis][Rail]` and the viewport's render size in `[Aegis][Viewport]`. The editor reads it in
  `onStartup`, before the first frame, so the frame graph is built once for the viewport's view at that size (else at
  the window's; `Viewport::firstView`), and a size of the panel's that differs settles before the view is resized
  ([#1001]; `--editor-check-graph` checks it in every `game-<name>-editor*` test, and expects exactly one build more in a
  run in which an asset editor's preview got a view). A View → Reset Layout action rebuilds the default with `DockBuilder`.
- **Preferences** (camera speed, snap values, the viewport icons' and stats' toggles, recent projects, UI scale, the autosave interval, the drawer's height, full viewport on play) go in the user config folder
  (`%APPDATA%/Aegis/editor.json`, `$XDG_CONFIG_HOME/aegis/editor.json`), as JSON through glaze in a
  `.cpp`. A file the editor can't read or parse is renamed to `editor.json.bad` at the start, replacing the last one,
  and the defaults are used; if it can't be renamed, that session saves no preferences ([#1110]). The Preferences window doesn't list the recent projects until something opens them (a welcome
  screen or a project switcher).
- **Recent scenes** (File → Open Recent: the last 10 opened or saved, most recent first, missing ones
  dropped) are per project, in `<project>/.aegis/editor/recent_scenes.json` ([#281]).
- **Nothing editor-only goes in scene files.** That covers the editor camera, selection, expanded tree
  nodes and gizmo mode. The camera per scene can be remembered in `.aegis/editor/` (nice to have).

## Features

### Must have (M10: a usable editor)

1. **Editor only in the editor executable**, with the runtime executable free of it ([#83]).
2. **Docked default layout,** persisted, with Reset Layout.
3. **Viewport panel** with an offscreen scene texture, editor camera (fly, orbit, focus) and resize.
4. **Hierarchy:** tree, selection, create/destroy/duplicate, rename, drag-and-drop reparenting and
   reordering, name filter.
5. **Inspector generated from the registry,** with metadata-driven widgets, scripts and their fields,
   and the Add menu ([#133], [#275]).
6. **Transform gizmos** (translate/rotate/scale, local/world, snapping), undoable.
7. **Click picking** in the viewport, plus icons for lights and cameras.
8. **Undo/redo of every edit:** fields ([#165]), and structural edits (a new item).
9. **Scene New/Open/Save/Save As,** dirty indicator, unsaved-changes prompt ([#166]).
10. **Play/Pause/Step/Stop** with a separate play world that is discarded on Stop ([#166]).
11. **Asset browser:** browse, search, drag to asset slots and into the viewport, instantiate models
    and scenes.
12. **Console** with level filters.
13. **The existing debug panels** (renderer passes and resources, CPU/GPU profiler, statistics) under a
    Debug menu. Statistics also shows the device's memory use and budget per heap and the frame graph's
    total, in sections side by side where the panel is wide enough, folds the shadow views into one row with their
    sums, and leaves the asset editors' previews out of its counts and its table of views; the Renderer panel has a tab of the
    passes and one of the frame graph's resources, each a list on the left that a filter narrows, with the selected
    row's details on the right. The passes are grouped by scope with their GPU times, the main view first and open, the
    shadow views and the previews folded into a group each; a pass shows its settings and what it reads and writes, and a
    click on one of those goes to the resource. The resources are listed once each with their format, extent and size,
    sortable ([#941](https://github.com/chFleschutz/aegis-engine/issues/941)); the selected one adds its mips, layers and
    lifetime, and a texture its preview, with its mip, layer, channels and range
    ([#948](https://github.com/chFleschutz/aegis-engine/issues/948)). The lists have the previews' views too, since they
    cost memory and time, but their textures can't be previewed here.
14. **Editor preferences** (camera speed, snap values, UI scale) and high-DPI scaling.
15. **A headless editor smoke test** ([#205](https://github.com/chFleschutz/aegis-engine/issues/205)), and scripted
    input that checks the commands ([#1281](https://github.com/chFleschutz/aegis-engine/issues/1281)).

### Nice to have (after M10, mostly backlog)

- A pivot choice for the gizmo of several entities (multi-selection and multi-edit are done).
- Selection outline and GPU ID-buffer picking (exact, works for the GPU-driven path).
- Dragging a light's range or a spot light's cone by a handle; the grid on other planes or in an orthographic view;
  the frusta of shadow views (the viewport's Show menu, [#940], draws the rest).
- Render debug views beyond the G-buffer channels ([#937]): wireframe, overdraw, depth and motion vectors, and an
  orthographic editor camera.
- Asset thumbnails (textures directly; meshes and materials through an offscreen preview render).
- "Extract material" ([#245]): a model's material moved into a material file, which the material editor ([#141]) edits.
- An "edit prefab" mode, overrides of nested instances and of scripts, and "Unpack Completely" (prefab overrides
  and unpacking are done: [#142], asset hot reload: [#143]).
- A separate Game panel next to the Scene viewport while playing (needs two views in one frame).
- Project settings panel (startup scene, window defaults), recent projects, and a welcome screen when
  there is no `--project`.
- User-defined shortcuts.
- Camera bookmarks; the editor camera remembered per scene.

### Avoid

- **Editor code in runtime libraries:** no `#ifdef AEGIS_EDITOR`, no editor-only fields on
  components, no editor entities (camera, gizmo helpers) in the world, nothing editor-only in scene
  files.
- **Hand-written per-type UI** and parallel type lists (`ComponentTraits`, Add menus written out by
  hand). Use metadata first, and a custom drawer only when metadata cannot express the field.
- **Keeping `world::Entity` / `entt::entity` across frames** in editor state. Use `StableId`.
- **Writing to the world from inside the render graph** or during rendering, and `World::defer` as the
  editor's write path.
- **The editor touching Vulkan,** the ImGui Vulkan backend or render-graph internals, and new
  ImGui calls in passes: a pass's tunables are a `Settings` struct registered with the type registry
  (`RenderPass::settings()`), which the Renderer panel draws with the property grid.
- **Whole-world snapshots per edit** for undo. Field edits store two values; structural edits store
  only the affected subtree.
- **ImGui multi-viewport** (panels as OS windows): it multiplies the swapchain and backend work and is
  fragile with Vulkan and GLFW. Same for **native file dialogs**, a new platform dependency the asset
  database makes unnecessary.
- **Our own widget toolkit** or a retained-mode UI framework, and heavy theming before E8 has tested
  the workflows.
- **Running game scripts in edit mode,** or giving the edit world the game's input.
- **Editing engine content** (it is read-only) and writing anything into the project except the files
  the user saves (scenes, materials, UI documents, and the sidecars their sockets and import settings are in) and the
  sidecars the database already writes.
- **Out of scope for M10:** node editors and visual scripting, terrain and foliage tools, an animation
  timeline, in-editor code editing, a build/cook UI (cooking is the CLI, [#134]).

## UI design

Decided in E8 ([#204]) and built: the theme is `editor/theme.h` (the tokens), `editor/theme.cppm` (the icons) and `editor/theme.cpp` (the
fonts and the style), the layout is `Workspace::drawDockspace`. What the owner's workflow and scale trials show (below) tunes the
tokens, not this structure.

### Layout

```
┌────────────────────────────────────────────────────────────────────────────────────┐
│ File Edit Entity Play View Debug Help      ▶  ❚❚  ⏭                ◫ ⤢ sponza.scene* │ menu bar + play controls + scene
├──────────────────────────────────────────────────────────────┬─────────────────────┤
│ ↖ ✥ ⟳ ⚖ │ ▢ ⌖ ◉ │                            [◷ 5.0 u/s] ▥   │ ☰ HIERARCHY         │ viewport overlays
│ ┌──────────────────────────────────────────────────────────┐ │ Filter           [+]│
│ │                                                    Z     │ │ ▾ Sponza            │
│ │                 Viewport (scene texture)        Y─┼─X    │ │   ▸ Helmet          │
│ │                          gizmo                           │ ├─────────────────────┤
│ ├──────────────────────────────────────────────────────────┤ │ ⚙ INSPECTOR         │
│ │ ⟳ All types ☰ ▦ Search                                📌 │ │                     │ the drawer, while open:
│ │ ▾ Project  ↑ Project › ▤                                 │ │                     │ over the viewport
│ └──────────────────────────────────────────────────────────┘ │                     │
├──────────────────────────────────────────────────────────────┴─────────────────────┤
│ 📁 Content >_ Console ⚠ 25  Sponza  Q select W move       60 fps | CPU 4.2 | GPU 4.1 │ status bar
└────────────────────────────────────────────────────────────────────────────────────┘
```

- **Default split:** one column on the right over the full height, the hierarchy on top (40% of its height) and
  the inspector below ([#321]), and the viewport in the rest: there is no bottom dock ([#322]). The column is
  360 px wide times `theme::scale()`, at most 30% of the window, and keeps its width when the window is resized:
  ImGui gives the change to the viewport, the central node. Built with `DockBuilder` on first start and by
  View → Reset Layout, which also reopens the panels that start open, unpins the drawer panels, closes the drawer and
  unfolds the column.
  The layout is kept in `<project>/.aegis/editor/imgui.ini`. A change to the default doesn't replace a kept layout:
  View → Reset Layout builds the new one. (A bottom node left from an older default stays hidden while nothing is
  docked in it.) A panel's tab shows its icon and its title in capitals (`Panel::label`); ImGui identifies the
  window by `###<title>` (`windowName`), which the layout file and every lookup by name use. A layout kept before
  the labels names the windows by their old titles: Reset Layout docks them again.
- **Drawer** ([#322]): Content, Console and the debug panels open in a drawer instead of a dock node, as Unreal's
  Content Drawer does. It is a window over the bottom of the viewport and as wide, so it covers the image instead of
  shrinking it (the render extent stays) and the right column stays usable (drag a material from the drawer onto an
  inspector slot). Its height is a share of the viewport's, dragged at its top edge and kept in the preferences. It
  shows one panel at a time with no header (the status bar's lit button names it), its pin button over the right end
  of the panel's first row. The status bar's buttons, their chords, the View menu and the Debug menu open it; Esc,
  the chord again or a click anywhere outside it (but in its popups and the status bar) close it; losing the focus
  alone doesn't, since drag and drop takes it. A drag that leaves the drawer closes it, and its drop still lands in the
  viewport or on an inspector slot (ImGui keeps the payload while the button is held). There is no animation.
- **Pinned drawer panels** dock into a node below the viewport, split off when the first one is pinned (or the one
  a panel was pinned in before), as tabs; a lit pin button over the right end of their first row returns them to
  the drawer. Like any docked panel they can be dragged to another node; one that appears floating (pinned in the
  layout file without a node, or dragged out before) docks below the viewport again. The pinned panels are kept
  with the layout. `--editor-panels all` pins every drawer panel, so the
  `game-<name>-editor` screenshot shows them, but only the front tab of a node draws: Content.
  `--editor-panels <names>` (comma-separated, e.g. `Statistics,Profiler`) pins only the drawer panels named and
  brings the first to the front, closing nothing; an unknown name fails the start and lists the drawer panels. The
  `game-<name>-editor-statistics`, `-profiler` and `-renderer` runs each pin one debug panel this way;
  `--editor-inspect <name>` pins the Renderer panel with that frame-graph texture previewed
  (`game-<name>-editor-inspect`, "Main/Normal").
- **Asset editors** ([#1176]) dock beside the viewport, so it stays in sight and the drawer, which is placed by its
  image, stays reachable: one that ImGui has no place for yet becomes a tab in the node of the asset editor focused last
  that is open and docked, or, with none, in a node split off the left of the viewport, 36% of its width
  (the one closed asset editors were in, if it is still there). The node goes
  with its last window and the viewport takes the width back. From there a window can be dragged anywhere or out to
  float; the layout file keeps its place under the asset's ID (`###Asset/<16 hex digits>`), also once it is closed.
  Only a place in the viewport's own node is not kept: the window reopens beside the viewport.
  Reset Layout keeps the open ones open and docks them left of the viewport again, and forgets the places of the closed
  ones. In full viewport the docked ones are still submitted below the viewport's window, as docked panels are, and the
  floating ones, also several docked into one floating window, are not drawn.
- **Dock chrome:** the viewport is the central node and has no tab bar (it can't be closed); no node shows the
  window menu or the close-all button, each tab has its own close button.
- **Debug panels** (Renderer, Profiler, Statistics) start closed; the Debug menu shows them in the drawer, or brings a pinned one to the front (they
  are wide tables) and lists the ImGui demo and the style editor (`ImGui::ShowStyleEditor`, for live tuning).
- **Profiler panel** ([#942]): the frame, CPU and GPU times of the last 300 frames as lines on one scale
  (`ImGui::PlotLines`; the scale's top and the 16.7 ms and 33.3 ms levels marked at its left, a frame's three times on
  hover), their 50-frame averages and the frame rate above. Below, the CPU scopes (`Profiler`) by name, and the GPU passes
  of the frame graph grouped by scope, one tree row per view, the asset editors' previews' too, with its summed average ("Unscoped" for the passes outside
  any), in execution order, then the total; each row with its average and maximum over 50 frames and its share of the
  frame time (CPU) or the GPU total (GPU). A pass keeps its times across a graph rebuild while its name stays. Pause
  freezes the graph and the tables while the frames go on. The history lives in the editor (`FrameTimeHistory` in
  `aegis.editor.core`), not in `Profiler`: a game's frame does none of this work.
- **Status bar:** the Content and Console buttons at the left, each its icon and name (Lucide `folder` and `terminal`,
  lit while the drawer shows their panel), the console's warning and error counts inside the Console button while
  there are any, then, a slim line apart, the selection. The bar is a frame tall plus an inset above and below, around its buttons. The middle shows the keys for what the cursor is over, each key with what it does
  ("Q select W move E rotate R scale"): the gizmo and camera keys over the viewport, the fly keys while the right mouse
  button is held, F2 and drag to reparent over the hierarchy (the chords from the action registry). At the right, a
  slim line apart: the frame rate, the CPU time (the frame less the time the renderer waited for the GPU and the
  display, `Renderer::waitMs`, and the frame limit's wait, kept as the profiler's "Frame Wait") and the GPU time of the render graph's passes, each
  averaged over the last 50 frames (`FrameTimeHistory`, which the shell feeds every frame); each in a slot as wide as
  its widest usual value, in tabular digits, so nothing moves as they change.
  Left of them, while asset requests are in flight (`AssetLibrary::jobsInFlight`, those held back included), a spinner
  and "Loading N assets" ([#787]), its tooltip the count of Pending slots; nothing once the last one publishes. Loads
  report no progress and aren't cancellable, so it has neither.
- **Full viewport** ([#323]): F11, the menu bar's button left of the scene name (Lucide `maximize-2`) or View →
  Full Viewport give the viewport the whole window. The menu bar, the status bar and every panel are hidden, and the
  viewport keeps its toolbar, icons and gizmo. A small bar centered at its top holds Play, Pause and Step and the
  button that leaves (`minimize-2`), with its shortcut next to it; F11 or Esc leave too (Esc closes the drawer or a
  popup first; while the game has the input, both reach the editor only after Shift+F1, see input routing). Entering
  closes the drawer, which its chords still open over the image. The layout comes back unchanged: the dockspace and
  the docked panels are still drawn, below a window over the whole display that holds the image, since a docked
  window that isn't submitted leaves its node and an emptied node is deleted. The viewport's docked window stays
  submitted with nothing in it, and the render extent follows the image (`SettledExtent`). Floating windows
  (Preferences, the shortcuts, the style editor) are not drawn meanwhile, and F2 leaves full viewport for the
  inspector's name field. `--editor-full-viewport` starts in it (the `game-<name>-editor-full` screenshot).
- **Side rail** ([#324]): Ctrl+B, the menu bar's button left of the full viewport button (Lucide `panel-right-close`,
  `panel-right-open` while folded) or View → Fold Side Column fold the right column into a rail 32 px wide (times
  `theme::scale()`) at the window's right edge, and the viewport takes the width, as JetBrains' tool window strips and
  VS Code's Ctrl+B do. The rail holds a Hierarchy and an Inspector button (`list-tree`, `sliders-horizontal`); a click
  opens that panel in a flyout over the viewport's right edge, as wide as the column and as tall as the image, and
  lights the button. Esc (after the drawer) or the button again close it, losing the focus doesn't; a left click into
  the viewport closes the Hierarchy's flyout after it picked, while the Inspector's stays and follows the selection.
  F2 opens the Inspector's flyout for its name field. The layout comes back unchanged: while folded the dockspace is wider than the
  window by the column's width minus the rail, so the column lies off screen at its width with its panels docked in it
  and submitted empty, and ImGui gives the width to the central node. The workspace begins the Hierarchy's and the
  Inspector's windows (the column panels, `Placement::Column`), so their contents go in the docked window or in the
  flyout. A column panel docked outside the right column or floating stays where it is, and its rail button focuses it.
  The layout file keeps the column folded; full viewport hides the rail and closes the flyout. `--editor-fold` starts
  folded with the Inspector in the flyout (the `game-<name>-editor-folded` screenshot).
- **Preferences** is a floating, auto-sized window that Edit → Preferences… opens, a panel in no menu
  (`Placement::Dialog`). So are Help →
  Keyboard Shortcuts (the registry's chords and the viewport's controls) and Help → About (the version and the
  fonts' licenses).
- **The command palette** (Ctrl+K, View → Command Palette…; [#314]) is a popup at the top center of the window: a
  search field over the actions and panels (`>`), the world's entities (`@`, the play world's while playing), the
  assets (`#`) and the project's scene files (`:`); an unprefixed query searches them all. The arrow keys move, Enter or
  a click picks: an action runs (a disabled one is dimmed), a panel opens and takes the focus, an entity is selected
  and framed, an asset is selected in the Content panel's folder, a scene opens through the unsaved-changes prompt.
  Matching (editor core's `:palette`) takes the query's characters in order, scores word starts and runs, and breaks
  ties by recent use, then by the shorter name; the empty query lists the recent picks, kept per project in
  `<project>/.aegis/editor/recent_picks.json`. Escape or a click outside closes it. File → Open… (Ctrl+O) opens it
  with `:` typed: there is no Open Scene dialog.
- **Empty states** say what to do: the inspector with nothing selected, a hierarchy with only a new scene's
  entities, and a folder with only folders (which then lists them, a double click opens one).
- **The open scene's name** and its unsaved mark (`*`) are at the right of the menu bar, as in the window title.
- **Play mode:** the play button turns into Stop, a colored frame goes around the viewport and the windows are
  tinted, so play mode is never mistaken for edit mode. Play doesn't enter full viewport unless the "Full viewport
  on play" preference is on; Stop then leaves it, only if Play entered it and it wasn't toggled since. In full
  viewport the frame, the tint and the release hint stay, and the top bar keeps the play controls.

### Visual style

- **Theme:** dark neutral grays with one accent, a muted blue (`#4A8CD9`), for selection and the active tab.
  The play state has its own tint. Every color is a named token in `editor/theme.h` (backgrounds, text, accent,
  warning, error, play tint, axis X/Y/Z, viewport icons), never an inline value. Text reaches 4.5:1 (WCAG 2) on
  every background it is drawn on, disabled controls excepted; each token's comment gives its ratios. Filled
  controls take a darker shade of the accent (`#2A5D9C`), and read-only content (instance members, engine content)
  is muted and carries a lock icon.
- **Metrics:** frame padding 6×4, item spacing 8×4, window padding 8×8, rounding 3 on frames, popups, tabs and
  scrollbars and 0 on windows (docked windows are square), thin scrollbars. All sizes are multiplied by the
  window's content scale times the UI-scale preference, and so are the fonts; a change of either rebuilds the
  style (`theme::applyStyle`).
- **Fonts and icons** (`content/fonts/`, found through `paths::content()`, each with its license):

  | | Family | License | Use |
  |---|---|---|---|
  | UI | Inter Regular | OFL 1.1 | everything, 15 px at 100% |
  | Monospace | JetBrains Mono Regular | OFL 1.1 | the console and IDs |
  | Icons | Lucide | ISC (and MIT for icons derived from Feather) | merged into the UI font |

  ImGui 1.92 rasterizes fonts at any size, so one file per family covers every scale. Inter has alternate
  glyphs in the private-use area where Lucide's icons live: Inter excludes that range, so Lucide's win. The
  codepoints are generated, never typed: `tools/update-lucide.py` reads the font's glyph names into the partition
  `:lucide` (`editor/lucide.cppm`: every icon, `lucide::mousePointer2`), and `:theme` names the ones the editor uses
  (`icons::select = lucide::mousePointer2`). `content/fonts/Lucide-VERSION.txt` records the release and the font's
  hash; `tools/update-lucide.py <version>` updates the font, its license and the module in one step.
- **Inspector and hierarchy polish:** the inspector is a two-column grid, vector fields carry thin axis strips,
  and component headers carry icons. Each entity kind (`entityKind`: camera, directional, point and ambient light,
  sky, mesh, scene instance, scripted, group, empty) has an icon and a color (`entityIcon`, `entityIconColor`),
  shown in its hierarchy row and the inspector's header. Bold non-default values are a follow-up.
- **Shortcuts:** one action registry (`editor/actions.cppm`: id, label, icon, chord, `enabled()`, `run()`) feeds the
  menus, the tooltips, the command palette and the shortcut handler. While a text box has the keyboard only the file,
  view, drawer and play chords run (`Action::whileTyping`, all but Step's Ctrl+Alt+P): typing, Del, Ctrl+Z/Y and
  Ctrl+X/C/V stay the box's own (`isTextFieldChord`), and the edit actions never act on entities from a text box.
  In play, while the game has the input and one of its text fields (a `LineEdit`) has the focus, only the play
  chords run in the editor: Ctrl+P, Ctrl+Shift+P, Ctrl+Alt+P and Shift+F1, so play can always be stopped and the
  input released. Every other chord, Ctrl+C/X/V, Ctrl+Z and Ctrl+S included, goes to the field
  (`editorTakesChord`, by the `play.` id prefix). The shell reads the last frame's text focus
  (`FrameContext::canvasTextFocus`), so the frame the field takes the focus in still runs the editor's chords.
  While a dialog about the scene is up (Unsaved Changes, Scene Changed on Disk, Save As), no shortcut acts on the
  scene behind it but Shift+F1, since the game may hold the cursor the dialog needs (`SceneDocument::takesShortcut`).

  | Action | Shortcut |
  |---|---|
  | New, Open, Save, Save As | Ctrl+N, Ctrl+O, Ctrl+S, Ctrl+Shift+S |
  | Command palette | Ctrl+K |
  | Undo, Redo | Ctrl+Z, Ctrl+Y (also Ctrl+Shift+Z) |
  | Cut, Copy, Paste (entities) | Ctrl+X, Ctrl+C, Ctrl+V |
  | Duplicate, Delete, Rename (the inspector's name field) | Ctrl+D, Del, F2 |
  | Play/Stop, Pause/Resume, Step | Ctrl+P, Ctrl+Shift+P, Ctrl+Alt+P |
  | Open or close the Content, Console drawer | Ctrl+Space, Ctrl+Shift+Space |
  | Close the drawer | Esc |
  | Fold or unfold the side column | Ctrl+B |
  | Close the side rail's flyout | Esc |
  | Full viewport, in and out | F11 (Esc also leaves) |
  | Release the game's input (while playing) | Shift+F1 |
  | Select, Move, Rotate, Scale (viewport focus) | Q, W, E, R |
  | Focus the selection (also a double click on a hierarchy row) | F |
  | Fly the camera (while the right mouse button is held) | W, A, S, D, Q, E |

  **Collisions:** W, E and Q fly the camera while the right mouse button is held and switch the gizmo
  otherwise; the gizmo keys only act while the viewport is focused and not flying. The play chords differ
  only by their modifiers (Ctrl, Ctrl+Shift, Ctrl+Alt), so a chord matches exactly its modifiers. The
  registry asserts that no two actions share a chord.

### Trials

The owner runs the workflows (place a model, light it, edit a script field, play and stop, save and reopen, undo
a gizmo drag) on Sponza, Helmets and Simple at 1080p, 1440p and 4K, at 100%, 150% and 200%, and the tokens
are tuned from what they show. The editor's reference image comes with [#225], with the final theme.

## Runtime prerequisites

Runtime features the editor needs, in the order the editor steps need them. "Lands in" is the issue
that carries the item. Already merged: the built-in types registered
with a `ComponentStorage` each, script fields through `ScriptEntry::object`, world capture and
instantiation (`saveScene` / `instantiate`, [#131], [#183]), the `FrameScene` ([#181]) and the
`InstanceStore` ([#86]).

| # | Runtime feature | Why the editor needs it | Lands in | Needed by |
|---|---|---|---|---|
| R1 | **Component storage, complete:** `remove(registry, entity)` and a change hook `changed(registry, entity)` on `world::ComponentStorage`. Transform → `markStaticDirty` unless dynamic, MeshRenderer → `invalidateStatic` | Remove Component by name; generic edits keep the rule of [`0002-static-dynamic-hybrid.md`](adr/0002-static-dynamic-hybrid.md) (since superseded) | [#191] (with R2) | E3 |
| R2 | **Type and field metadata** in `reflect`: display name, category, `required`; per field a widget hint (`Color`, `Angle`, `Slider`, `MultilineText`), min/max/step, a unit (`"m"`; angles and rotations show degrees), `readOnly`, tooltip; the asset type of `AssetRef` fields. The serializer ignores it | Generated widgets; replaces `ComponentTraits` | [#191] (with R1) | E3 |
| R3 | **UI at the safe point:** `Presentation` owns the ImGui context and both backends, builds the UI before the world update and calls `ImGui::Render` before rendering; `UiPass` only records. Headless UI with no platform backend | Edits outside the frame; headless editor screenshots | [#83] | E1 |
| R4 | **`Shell`:** startup, frame safe point, update mode, input capture (views with R5, close veto with E5); `GameShell` default; replaces `Engine::pushLayer` and the layer stack | The editor plugs in without runtime hooks of its own | [#83] (merged, layers removed too) | E1 |
| R5 | **Render views:** the shell supplies the camera (view, projection, position) instead of `extractFrameScene`'s main camera, and the scene renders into a graph texture of the view's own extent instead of the swapchain | Viewport texture, editor camera | [#192] | E2 |
| R6 | **UI textures:** `Presentation::uiTexture(ImageViewHandle, Filter) -> std::uint64_t` (an `ImTextureID`) through `ImGui_ImplVulkan_AddTexture`, released after the frames in flight and re-registered on resize | Viewport image, later thumbnails | [#193] | E2 |
| R7 | **Several worlds:** the engine creates and destroys worlds, a world-setup hook adds the engine's and the game's systems (today `WorldHost::setUpWorld`), a clock and an `InstanceStore` with its `InstanceBridge` per world, and choosing the rendered world | Play-in-editor | [#194] | E5 |
| R8 | **Edit-mode update:** `World::update(dt, UpdateMode)`; systems opt in to `Edit` (TransformSystem, CameraSystem) | Moving things without running the game | [#83] | E1 |
| R9 | **Subtree snapshots:** `saveScene` of one entity and its descendants, and `instantiate` that keeps the IDs (undo) or gives new ones (duplicate, later paste) | Structural undo, Duplicate | [#195] | E4 |
| R10 | **Asset database for the browser:** the asset type of every entry (from the importer and the sub-asset key prefix), adding a file the editor wrote, rescan | Typed browser, picker filter, Save As | [#196] | E5, E6 |
| R11 | **Hierarchy API:** insert a child at an index (sibling order is saved, [`0008-asset-sources-and-import-cache.md`](adr/0008-asset-sources-and-import-cache.md)); misuse returns an error instead of asserting (`assert` in `registry.cppm`) | Reorder by drag and drop; undo of Reparent | [#197] | E4 |
| R12 | **Window:** content scale and its change event, title, close request that the shell can veto | High DPI, dirty title, unsaved prompt | [#198] | E5, E8 |
| R13 | **Log sinks:** add a sink without replacing stderr (today `log::setSink` replaces it); validation messages go through `aegis::log` | Console | [#199] | E7 |
| R14 | **Project and launcher:** project file (startup scene) read/write, `--project`, `--scene`, runtime data lookup | Open the project; New/Save update it | [#132] (merged) | E1 |

## Implementation plan

The editor steps, in order, each one PR (or a short stack). Each issue holds the step's content, out of
scope, "done when" and verification; this table only orders them and names the R-items they need.
[#83] (E1), the launcher ([#132]) and the legacy-core removal stay in M9, the split; the rest is in the
[M10 milestone][m10].

| Step | Issue | Needs | What it gives |
|---|---|---|---|
| E1 | [#83] (merged) | R3, R4, R8 | The shell, the editor as two libraries, today's panels; the actions, theme, fonts and Reset Layout came with E8 |
| E2 | [#200] (merged) | R5, R6 | Viewport, editor camera, gizmo in the viewport, picking |
| E3 | [#133] (merged) | R1, R2 | Inspector and Add menus generated from the type registry |
| E4 | [#165] (fields), [#201] (structure), both merged | R9, R11 | Undo and redo of every edit |
| E5 | [#166] (merged) | R7, R10, R12 | Scene files, play-in-editor |
| E6 | [#202] (merged) | R10 | Asset browser |
| E7 | [#203] (merged) | R13 | Console, status bar, preferences |
| E8 | [#204] (merged) | R12 | The UI design: theme, fonts, layout, actions, tuned on real scenes. **Required, not optional** |
| E9 | [#205] (merged) | | The headless editor smoke test, extended by each step |

**Then:** [#172] (the legacy core goes) and [#85] (`aegis.base` becomes `aegis.core`), as planned in M9.
After M10: the nice-to-have list, starting with [#141], [#142] and [#143], which build on E3–E6.

### Parallel work

Every E-item carries `area/editor`, so they run one at a time (AGENTS.md: never two items with the
same area in parallel). The order is E1 → E2 → E3 → E4 → E5, with E6 after E2 and E7 and E9 after E1.
What runs in parallel is the prerequisite work outside the editor, while an editor item is in
progress: R5 and R6 (render lane), R10 (assets lane), and R1 + R2, R9, R11, R12 and R13 (small items
in world, platform and base). That way each E-item finds its prerequisites merged.

## Open decisions

Decided in [#83]: the name `Shell` (in `aegis.engine`, next to `Engine`), and edit mode as a public opt-in
(`System::runsInEdit`), which the engine's transform and camera systems use and a game's systems may.

- **Play world view:** replace the viewport (proposed for M10) or a separate Game panel (once two views render in one frame).
- **Editor-only game code:** how a game ships custom drawers. Proposed: an optional `editor/` source
  list in `aegis_add_game` that only `<Game>-Editor` compiles, with no macro in the runtime.

[#80]: https://github.com/chFleschutz/aegis-engine/issues/80
[#81]: https://github.com/chFleschutz/aegis-engine/issues/81
[#83]: https://github.com/chFleschutz/aegis-engine/issues/83
[#85]: https://github.com/chFleschutz/aegis-engine/issues/85
[#86]: https://github.com/chFleschutz/aegis-engine/issues/86
[#129]: https://github.com/chFleschutz/aegis-engine/issues/129
[#131]: https://github.com/chFleschutz/aegis-engine/issues/131
[#132]: https://github.com/chFleschutz/aegis-engine/issues/132
[#133]: https://github.com/chFleschutz/aegis-engine/issues/133
[#134]: https://github.com/chFleschutz/aegis-engine/issues/134
[#140]: https://github.com/chFleschutz/aegis-engine/issues/140
[#141]: https://github.com/chFleschutz/aegis-engine/issues/141
[#738]: https://github.com/chFleschutz/aegis-engine/issues/738
[#975]: https://github.com/chFleschutz/aegis-engine/issues/975
[#142]: https://github.com/chFleschutz/aegis-engine/issues/142
[#143]: https://github.com/chFleschutz/aegis-engine/issues/143
[#165]: https://github.com/chFleschutz/aegis-engine/issues/165
[#166]: https://github.com/chFleschutz/aegis-engine/issues/166
[#167]: https://github.com/chFleschutz/aegis-engine/issues/167
[#172]: https://github.com/chFleschutz/aegis-engine/issues/172
[#181]: https://github.com/chFleschutz/aegis-engine/issues/181
[#182]: https://github.com/chFleschutz/aegis-engine/issues/182
[#183]: https://github.com/chFleschutz/aegis-engine/issues/183
[#191]: https://github.com/chFleschutz/aegis-engine/issues/191
[#192]: https://github.com/chFleschutz/aegis-engine/issues/192
[#193]: https://github.com/chFleschutz/aegis-engine/issues/193
[#194]: https://github.com/chFleschutz/aegis-engine/issues/194
[#195]: https://github.com/chFleschutz/aegis-engine/issues/195
[#196]: https://github.com/chFleschutz/aegis-engine/issues/196
[#197]: https://github.com/chFleschutz/aegis-engine/issues/197
[#198]: https://github.com/chFleschutz/aegis-engine/issues/198
[#199]: https://github.com/chFleschutz/aegis-engine/issues/199
[#200]: https://github.com/chFleschutz/aegis-engine/issues/200
[#201]: https://github.com/chFleschutz/aegis-engine/issues/201
[#202]: https://github.com/chFleschutz/aegis-engine/issues/202
[#203]: https://github.com/chFleschutz/aegis-engine/issues/203
[#204]: https://github.com/chFleschutz/aegis-engine/issues/204
[#205]: https://github.com/chFleschutz/aegis-engine/issues/205
[#307]: https://github.com/chFleschutz/aegis-engine/issues/307
[#312]: https://github.com/chFleschutz/aegis-engine/issues/312
[#313]: https://github.com/chFleschutz/aegis-engine/issues/313
[#314]: https://github.com/chFleschutz/aegis-engine/issues/314
[#315]: https://github.com/chFleschutz/aegis-engine/issues/315
[#582]: https://github.com/chFleschutz/aegis-engine/issues/582
[#583]: https://github.com/chFleschutz/aegis-engine/issues/583
[#637]: https://github.com/chFleschutz/aegis-engine/issues/637
[#639]: https://github.com/chFleschutz/aegis-engine/issues/639
[#225]: https://github.com/chFleschutz/aegis-engine/issues/225
[#245]: https://github.com/chFleschutz/aegis-engine/issues/245
[#275]: https://github.com/chFleschutz/aegis-engine/issues/275
[#279]: https://github.com/chFleschutz/aegis-engine/issues/279
[#281]: https://github.com/chFleschutz/aegis-engine/issues/281
[#321]: https://github.com/chFleschutz/aegis-engine/issues/321
[#322]: https://github.com/chFleschutz/aegis-engine/issues/322
[#323]: https://github.com/chFleschutz/aegis-engine/issues/323
[#324]: https://github.com/chFleschutz/aegis-engine/issues/324
[#325]: https://github.com/chFleschutz/aegis-engine/issues/325
[#393]: https://github.com/chFleschutz/aegis-engine/issues/393
[#419]: https://github.com/chFleschutz/aegis-engine/issues/419
[#676]: https://github.com/chFleschutz/aegis-engine/issues/676
[#787]: https://github.com/chFleschutz/aegis-engine/issues/787
[#791]: https://github.com/chFleschutz/aegis-engine/issues/791
[#792]: https://github.com/chFleschutz/aegis-engine/issues/792
[#793]: https://github.com/chFleschutz/aegis-engine/issues/793
[#794]: https://github.com/chFleschutz/aegis-engine/issues/794
[#795]: https://github.com/chFleschutz/aegis-engine/issues/795
[#796]: https://github.com/chFleschutz/aegis-engine/issues/796
[#836]: https://github.com/chFleschutz/aegis-engine/issues/836
[#893]: https://github.com/chFleschutz/aegis-engine/issues/893
[#896]: https://github.com/chFleschutz/aegis-engine/issues/896
[#897]: https://github.com/chFleschutz/aegis-engine/issues/897
[#898]: https://github.com/chFleschutz/aegis-engine/issues/898
[#899]: https://github.com/chFleschutz/aegis-engine/issues/899
[#900]: https://github.com/chFleschutz/aegis-engine/issues/900
[#935]: https://github.com/chFleschutz/aegis-engine/issues/935
[#937]: https://github.com/chFleschutz/aegis-engine/issues/937
[#940]: https://github.com/chFleschutz/aegis-engine/issues/940
[#942]: https://github.com/chFleschutz/aegis-engine/issues/942
[#987]: https://github.com/chFleschutz/aegis-engine/issues/987
[#1098]: https://github.com/chFleschutz/aegis-engine/issues/1098
[#1001]: https://github.com/chFleschutz/aegis-engine/issues/1001
[#1109]: https://github.com/chFleschutz/aegis-engine/issues/1109
[#1110]: https://github.com/chFleschutz/aegis-engine/issues/1110
[#1176]: https://github.com/chFleschutz/aegis-engine/issues/1176
[#1177]: https://github.com/chFleschutz/aegis-engine/issues/1177
[#1178]: https://github.com/chFleschutz/aegis-engine/issues/1178
[#1180]: https://github.com/chFleschutz/aegis-engine/issues/1180
[#1181]: https://github.com/chFleschutz/aegis-engine/issues/1181
[#1182]: https://github.com/chFleschutz/aegis-engine/issues/1182
[#1183]: https://github.com/chFleschutz/aegis-engine/issues/1183
[#1184]: https://github.com/chFleschutz/aegis-engine/issues/1184
[#1244]: https://github.com/chFleschutz/aegis-engine/issues/1244
[#1245]: https://github.com/chFleschutz/aegis-engine/issues/1245
[#1246]: https://github.com/chFleschutz/aegis-engine/issues/1246
[#1254]: https://github.com/chFleschutz/aegis-engine/issues/1254
[#1255]: https://github.com/chFleschutz/aegis-engine/issues/1255
[m10]: https://github.com/chFleschutz/aegis-engine/milestone/11
[m28]: https://github.com/chFleschutz/aegis-engine/milestone/29
