# Aegis Engine

A cross-platform C++23 Vulkan render engine that hosts games. This glossary says what its terms mean; what to do with them is in AGENTS.md.

## Language

### Code

**New style**:
The conventions of the code rewritten onto the RHI, now everywhere but the legacy rest. AGENTS.md lists them and names that rest.
_Avoid_: modern code, new code

**Legacy**:
The older conventions, from before that rewrite, kept by the code it hasn't reached yet.
_Avoid_: old style, old code

**Main thread**:
The thread that creates the `Device` and runs the frame loop; the only thread that calls the device, writes asset slots and records into the profiler. Worker threads run jobs.
_Avoid_: render thread, owner thread

**Job**:
A piece of work the engine's job system runs, on a worker thread or on the thread that waits for it. It produces CPU data and never calls the device, writes an asset slot or records into the profiler; the one exception is the job the device starts itself to create a pending pipeline.
_Avoid_: task, work item

**Log subject**:
The asset, entity or file a log message is about, which a console line links to.
_Avoid_: log context, log source

### GPU resources

**Handle**:
A pooled, generational reference to a GPU resource, resolved through `Device::get`: `BufferHandle`, `ImageViewHandle`, `SamplerHandle`.
_Avoid_: descriptor handle, resource pointer

**Descriptor**:
A bindless slot index that a shader consumes: `Descriptor<T>`, as in `SampledImageDescriptor`, `StorageImageDescriptor`, `SamplerDescriptor`.
_Avoid_: descriptor handle, bindless handle, slot handle

**Id**:
A plain value that identifies something with no pool behind it: a vector index (`render_graph::ResourceId`) or a stable identity (`AssetId`).
_Avoid_: handle

**Resource state**:
How a pass uses a GPU resource: one access kind (color attachment, depth read, shader read, storage write, copy source...) and, for shader and storage access, the shader stages that use it.
_Avoid_: layout, usage

### Frame graph

**Scene passes**:
The passes that render one view of the scene into its "Final" (`addScenePasses`); a game's graph hook adds to them or replaces them.
_Avoid_: default passes (those are the scene passes plus the output passes)

**Scope**:
A named group of passes in the frame graph whose resources are named after it ("Main/Depth"); its passes find their scope's resources first, then the unscoped ones. Each view's scene passes run in a scope of the view's name.
_Avoid_: subgraph, namespace, prefix

**Output passes**:
The passes that show the views' "Final" once everything has drawn onto them: UI and present (`addOutputPasses`). The engine adds them last, after the game's and the shell's passes.
_Avoid_: final passes

**Persistent texture**:
A graph texture whose contents survive the frame: what a pass leaves in it is there in the next frame.
_Avoid_: static texture, retained texture

**History pair**:
Two images behind one graph texture, swapped every frame: passes write the current image and read the previous frame's.
_Avoid_: ping-pong texture, double buffer

**Imported resource**:
An image or buffer owned outside the graph, declared with the access it comes from when a frame starts and the one the graph leaves it ready for.
_Avoid_: external resource

**Fresh**:
Said of a persistent texture or history pair that holds nothing of the previous frame yet: in the first frame, after a resize recreated it and after a graph rebuild.
_Avoid_: invalidated, reset

**Pass settings**:
A pass's runtime tunables (the lighting view mode, the bloom filter scales): a `Settings` struct registered with the type registry in the Settings category, which the pass reads every frame and tools set by field name. The engine keeps all of them in one `RenderSettings`, which outlives its frame graphs and every view's passes read; the views with a world of their own read a second one, at the defaults, so what is set for the viewport leaves them alone. Not scene data: post-processing lives in the scene, on the main camera's `PostProcess` and in post-process volumes.
_Avoid_: pass options, debug UI

### Rendering

**Frame scene**:
What the passes draw of one world in one frame: its instances, its views (each main view with its post-processing settings, resolved at its camera's position from the main camera's `PostProcess` and the post-process volumes), the lights, the sprites, the decals, the sky's environment and the height fog. The shown world has one, and so has the world of each view with a world of its own, in which only that view has a camera.

**Height fog**:
Fog whose density falls off exponentially above a height: a `HeightFog` component, its height its entity's world Z. A world has one, its first; the lighting blends what each main view sees towards the fog's color by the fog integrated along the ray from the camera (`fog::apply`): the G-buffer, the blended surfaces at their own depth, the sky at the camera's far plane and the sprites at their own depth, in HDR before temporal AA. It can glow towards the directional light (its sun scattering). Not by area, and not volumetric: no light shafts or shadows in it.
_Avoid_: distance fog, atmospheric fog, volumetric fog

**Sprite**:
A textured quad drawn in the world, turned to the camera, unlit (`FrameScene::Sprite`): a muzzle flash, a tracer, a halo. The forward pass draws a main view's sprites after every blended mesh, back to front among themselves, whatever each one's blend (`SpriteBlend`: alpha, additive or premultiplied). A sprite is in no shadow view and writes no depth or motion vectors.
_Avoid_: quad (its shape), impostor, decal (it lies on a surface)

**Billboard**:
The component that draws one sprite at its entity (`Billboard`): facing the camera, or running along the entity's forward axis and turning about it, a beam.
_Avoid_: sprite (what it draws), sprite component

**Decal**:
A box that projects a material onto the opaque surfaces inside it (`Decal`, `FrameScene::Decal`): a bullet hole, a stain, a painted line. The decal pass draws a main view's decals over its G-buffer, before anything reads it, so they are lit and shadowed as part of the surface: each blends the material's albedo, normal and ARM by its alpha, fading out where the surface turns away from the projection, and overlapping ones by their order. Blended surfaces receive none.
_Avoid_: projector, sticker, sprite (it faces the camera)

**View model**:
What the player holds in front of the camera, a weapon and the hands on it: a `ViewModel` on an entity marks its renderers and those of every entity below it. In a world that began in Play the main camera draws them with a field of view of the view model's own and close to the camera (its depth scale), so they are never inside the world; the entities' transforms stay as they are (`viewModelTransform` gives the drawn one). The camera's near plane still clips them, so it is lowered to match the depth scale: at 0.3, a part 0.3 m away is drawn at 0.09 m, in front of the default near plane of 0.1 m.
_Avoid_: first-person model, weapon camera, viewmodel; model alone (an imported file)

**Hidden**:
What a world that began in Play doesn't draw: an entity with the tag `Hidden` and everything below it, its meshes with their shadows, billboards, decals, particles, point and spot lights. Only the drawing stops; physics, scripts, animation and sounds go on, and a ray still hits it. A script hides and shows an entity with `Entity::setHidden`.
_Avoid_: invisible, disabled, inactive (the entity still runs); visible (a `UiCanvas`'s own field)

**Tint**:
What one object changes of the look its materials give it: a `Tint` on an entity multiplies the color of its meshes and of those below it, and adds an emissive to the light they give off. The nearest one at or above a renderer counts, alone. The materials, which other objects share, stay as they are; the renderer draws each instance with its `InstanceTint`, the two colors packed.
_Avoid_: material override, color override; material instance (a copy of the material, `AssetLibrary::copyMaterial`); tint alone for the `PostProcess` field, which is the white balance's

**Particle emitter**:
The component that emits particles from its entity (`ParticleEmitter`, in `aegis.particles`): how many, how they start, how they move and how they look. A `Simulation` holds its particles and steps them on the CPU, the same ones for the same seed; the world's `ParticleSystem` keeps one for each particle emitter.
_Avoid_: emitter alone (an `AudioSource` could be meant), particle system (the system that steps them all)

**Particle**:
One short-lived point of a particle emitter: a position, a velocity, an age and a lifetime. Its color and size go from its particle emitter's start values to the end values over its life, and it is drawn as a sprite. Not an entity.
_Avoid_: sprite (what it is drawn as)

**Post-process volume**:
An entity with a `PostProcessVolume`, which sets the post-processing of an area (a cave, indoors): the `PostProcess` on its entity (the defaults without one) blends over the base, the main camera's `PostProcess`, by its weight at a main view's camera. Unbounded it covers everything; otherwise it is the unit box its `GlobalTransform` places and sizes, with a weight of 1 inside and falling to 0 over its blend distance outside. Volumes blend in from the lowest priority to the highest: each float and vector field lerps, an enum switches at half weight, and a color lookup table switches where the volume's contributes more (its intensity times the weight) than the one before it (its intensity times the rest; no table contributes 0).
_Avoid_: post-process zone, post-process area, override volume

**View**:
One rendering of a world in a frame: a camera, an extent and a kind, main or shadow. Without a shell's views the main camera's view, "Main", renders onto the window; a shell's views each render into a target of their own. They draw the shown world and share its instances, lights and skinning, but for a **view with a world of its own** (`RenderView::world`), which draws another world with its own of each, unshadowed and without the game's and the shell's passes.
_Avoid_: render view (the shell's request for one, `RenderView`), viewport (the editor's panel), camera

**View plan**:
The frame's views as one value (`ViewPlan`), built each time the frame graph is built from the shell's views and the light budgets: each view's name, kind, extent, shadow views and tile, in the order the frame scene lists them, and the order their scene passes are declared in. The frame graph's view scopes and the frame scene's views both come from it; the cameras don't, they change every frame.
_Avoid_: view list, view layout; the graph's plan (`GraphBuilder::plan`) is the compiled pass order

**Jitter**:
A main view's sub-pixel offset of where the world lands on its pixels, different each frame in a short repeating sequence, so that frames accumulated over time sample the whole pixel. Only rasterization is jittered; culling and reprojection use the unjittered camera.
_Avoid_: subpixel offset, camera shake

**Camera cut**:
A frame in which a main view's camera comes from elsewhere than in the last drawn frame (another camera, another world, the shell's camera instead of the main camera): nothing the view kept of earlier frames carries over.
_Avoid_: camera switch, history reset

**Auto exposure**:
A main view's exposure metered from its own frame and adapted over time: the average log2 luminance of its pixels (the darkest and brightest few percent left out) sets a target that maps it to middle grey, and the exposure moves towards it by the frame's time, snapping on a camera cut. It lives in the view's persistent texture "Exposure". The view's post-processing settings (the main camera's `PostProcess` and the post-process volumes) pick it (`ExposureMode::Auto`) or a fixed exposure (`Manual`, the default). EV here is log2 of a luminance, 0 being a luminance of 1.
_Avoid_: eye adaptation, auto-exposure (hyphenated), tone adaptation

**Color grading**:
A main view's colors changed to a look in linear HDR, after exposure and before tone mapping: the white balance (a color temperature and a tint, which white light takes on), a color filter, the contrast around middle grey and the saturation, then a vignette darkening the corners. Each step runs only while its settings in the view's post-processing settings differ from neutral, so a view without grading renders exactly as before.
_Avoid_: color correction, LUT (the lookup table applied after tone mapping)

**Color lookup table**:
A look made in an image editor, applied to a main view's colors in display space after tone mapping: an N×N×N table of colors (N from 2 to 64) in an N²×N texture, N slices side by side, red across a slice, green down it and blue picking the slice, imported with `"srgb": false`. Each sRGB-encoded color looks up its graded color, lerped by the intensity. The engine's `neutral_lut.png` maps every color to itself, the table a look is graded from. A view has one table, its post-processing settings' (`PostProcess::colorLut`); volumes never mix two tables but show the one that contributes more, each intensity times its share of the blend (two of equal intensity switch at half weight).
_Avoid_: LUT (alone, which may mean the BRDF lookup texture), color cube, 3D LUT (its texture is 2D)

**Motion vector**:
How far the surface at a pixel moved on screen since the last frame, in uv, from the unjittered camera and the instance's model then and now; the geometry paths write it to the G-buffer's "MotionVectors". Where nothing opaque was drawn it is zero.
_Avoid_: velocity, optical flow

**Shadow view**:
A view of the depth of the world as a light sees it, its shadow map, which a main view's lighting samples. Each main view has one per cascade of the directional light ("MainShadow0" to "MainShadow3"); the frame's closest shadow-casting spot lights each have one ("SpotShadow0" to "SpotShadow3") and its closest shadow-casting point lights six, one per cube face ("PointShadow0Face0" to "PointShadow1Face5"), which all main views share.
_Avoid_: shadow pass (its passes), shadow camera (its camera), light view

**Shadow atlas**:
One depth texture holding the spot and point lights' shadow maps, a tile per spot or point shadow view ("ShadowAtlas"); a light's light record names its tiles.
_Avoid_: shadow texture array, shadow page, tile map

**Shadow cascade**:
One slice of a main view's camera axis, up to the directional light's shadow distance, with a shadow view fitted to it that renders into its layer of the main view's "DirectionalShadowMap"; nearer cascades are shorter, so their shadows are sharper.
_Avoid_: split (the distance where one ends), cascade level, shadow layer

**Material template**:
The parameters a kind of material has, with their defaults, and the surface shader that reads them.
_Avoid_: material type, shader template

**Material**:
A material template's parameter values, which meshes draw with.
_Avoid_: material instance

**Material variant**:
What decides how a material draws: its template, alpha mode (opaque, mask, or one of the three that blend: blend, which is straight alpha, additive and premultiplied) and cull mode. Materials of one variant draw with the same pipelines.
_Avoid_: material permutation, material kind

**Draw batch**:
The instances of one material variant, drawn together with one pipeline.
_Avoid_: material batch, bucket

**Technique**:
How a pass draws a material: into the G-buffer, its depth only (a shadow view), or forward: lit and blended into the scene color (straight alpha, additive or premultiplied, by the alpha mode), as the forward pass draws blended materials, which the G-buffer can't hold. The fourth is a decal's: projected onto the surfaces in the G-buffer and blended over them, whatever the material's alpha mode.
_Avoid_: render mode, shader pass

**Pipeline key**:
Everything that picks one pipeline for a draw batch: the technique, the material variant, the geometry path and the front face.
_Avoid_: pipeline id, pipeline hash

**Pipeline library**:
The engine's one store of the passes' pipelines and the BRDF lookup table, which outlives every frame graph: each view's passes and each rebuilt graph take their pipelines from it, so a pipeline is created once.
_Avoid_: pipeline cache (a pass's lookup by pipeline key, or the device's compiled pipelines that a run keeps in a file), pipeline pool

**Pending pipeline**:
A graphics pipeline that a job is creating for the pipeline library. Its draw batches are not drawn until a frame's lookup finds it done.
_Avoid_: async pipeline, compiling pipeline

**Surface shader**:
A material template's shader code: it turns a material's parameters into the properties of a surface (albedo, normal, ARM, emissive, alpha), and every technique calls it.
_Avoid_: material shader

**Shading model**:
How the lighting pass shades a G-buffer pixel: lit or unlit.
_Avoid_: lighting model

**Depth pyramid**:
A main view's depth reduced into a mip chain, each texel holding the farthest depth of the texels it covers, which occlusion culling tests bounds against.
_Avoid_: Hi-Z, HZB, depth mip chain

**Two-phase occlusion culling**:
Culling instances hidden behind others in two steps: draw what was visible last frame, build the depth pyramid from it, then test the rest against the pyramid and draw what passes.
_Avoid_: HZB culling

**Light cluster**:
One cell of a main view's frustum, a screen tile by a depth slice, with the point and spot lights that reach it.
_Avoid_: froxel, light tile

**Geometry path**:
How a view draws its opaque geometry, picked by the device rather than a setting. The GPU-driven path culls instances and issues their draws on the GPU; the CPU-driven path culls on the CPU and issues a draw per visible instance.
_Avoid_: render path

**Modern tier** / **Baseline tier**:
The devices that draw with the GPU-driven path (they have mesh shaders) and the devices that fall back to the CPU-driven path. The modern tier is the target; the baseline tier draws everything a scene holds but may run lower graphics presets.
_Avoid_: hardware tier, legacy path

**Effect method**:
One way of producing an effect, interchangeable with the effect's other methods because all write the same output: shadow maps or ray-traced shadows, screen-space or ray-traced AO.
_Avoid_: technique, effect variant

**Graphics setting**:
A player-facing choice of an effect's quality or effect method, offering only what the device can run; it sets one or more pass settings.
_Avoid_: video option, quality option

**Graphics preset**:
A named set of graphics settings, from Low to Ultra, whose top preset defines the engine's intended look.
_Avoid_: quality level, quality tier

### World

**Entity**:
An object of a world: a Name, a Transform, a place in the hierarchy, and whatever components and scripts it is given. A game holds one as an `aegis::Entity`, a value that knows its world and answers by itself (`get<T>()`, `script<T>()`, `parent()`), and reads as false once the entity is gone. The engine's own code passes the registry and the bare ID, `world::Entity`. Neither is saved: a stable ID or an entity reference is.
_Avoid_: entity handle, game object, actor, node

**Stable ID**:
An entity's identity that a file can hold (`StableId`): a 64-bit value, unique within its world and never zero, that stays the same across saving and loading, undo and the play world's copy. Selection, commands and overrides name entities by it.
_Avoid_: entity ID, GUID, UUID

**Entity reference**:
A field that names an entity by its stable ID (`EntityRef`), written in a scene file as that ID: it holds the ID alone, so a lookup finds the entity while it lives, and nothing while it is gone (undo can bring it back). It may name its own entity.
_Avoid_: entity pointer, entity link, entity handle

**Static entity**:
An entity without a `DynamicTag`: part of the static set the renderer keeps, and read again only in the frames it moves or its mesh or material changes.
_Avoid_: fixed entity, immovable entity

**Dynamic entity**:
An entity with a `DynamicTag`: it moves in most frames, so the renderer reads it in every one.
_Avoid_: movable entity

**System**:
A part of a world's simulation (`world::System`) that the world attaches, begins, updates in its phases and detaches; it is the registry's context of its type, and scripts reach what it simulates through free functions over the registry.
_Avoid_: manager, service, subsystem

**Script**:
Behaviour attached to an entity (`scripting::Script`), which the `ScriptSystem` runs through its hooks: `onCreate`, `onFixedUpdate`, `onUpdate` and `onDestroy`. It holds its entity from the moment it is attached, and reaches everything else through its own members (`entity()`, `input()`, `find`, `spawn`), so another entity's script can call its public methods (`Entity::script<T>()`), and they act on its own entity. Its registered fields are what a file saves. It names the components it can't run without (`TypeBuilder::needs`): while its entity lacks one, no hook is called.
_Avoid_: behaviour component, script component, MonoBehaviour

**Fixed step**:
A step of the simulation with the same length every time (`World::fixedStep`, 1/60 s by default), decoupled from the frame rate: an update runs zero or more of them in `Phase::FixedUpdate` (`onFixedUpdate`), and `alpha` is the fraction of a step left over.
_Avoid_: tick, physics frame

**World time**:
A world's `Time`, which its update writes and its systems, scripts and the renderer read (`World::time`, `Registry::time`): the frame delta, the fixed step, `alpha`, the elapsed time and the frame and step counts. The world's `FrameClock` only hands out the frame deltas.
_Avoid_: game time, scene time

**Time scale**:
The factor a world's frame deltas and fixed steps run at: 0 pauses its simulation, while its scripts keep running and canvases and menus go by the unscaled delta.
_Avoid_: time dilation, pause flag

**Simulated time**:
How far a world's simulation has come, in seconds: its fixed steps so far times their length (`Time::simulatedSeconds`). The same in the same step at any frame rate, where the elapsed time is the sum of the frame deltas; a save game keeps it.
_Avoid_: game time, physics time

**Timer**:
A wait of a script (`aegis::Timer`): a value that is started with some seconds, counts them down as its script ticks it, and tells once that they are over. It follows the clock of the hook that ticks it, calls nothing by itself, and is a field type, so a state field keeps it in a save game. What measures how long code takes is a `Stopwatch` (`aegis.core`).
_Avoid_: countdown, cooldown, delay, alarm

**Event**:
A plain struct that the systems and scripts of one world send each other through its `Events` (`Registry::events`, `Script::emit`): emitted during an update, read by every reader during the next one, then dropped. Fixed steps read each event exactly once, in the first step from then on (`Events::readStep`); `Events::readCurrent`, and so `Script::events`, gives a step or a frame its own, whichever runs; what is emitted in an update that could run no step (a time scale of 0, an editor's pause) reaches none. Events are not saved, so a type needs no registration.
_Avoid_: message, signal (entt's signals are component observers)

**Spawn**:
Instantiating a scene or model asset from a script at run time (`Script::spawn`), at once: a new holder entity, which the script gets back, holds the instance. The instance's own scripts start the next time the scripts run. The engine's `scripting::Spawner` does it through the asset library.
_Avoid_: instantiate (for the script's call), create

**Debug draw**:
Lines in the world that show what code computes (`aegis.debug_draw`: `line`, `box`, `sphere`, `arrow`), drawn by scripts and systems with one call each. The world's `DebugDrawSystem` holds them until their step, frame or `seconds` are over, and the engine draws them into the main views under the game's UI. They are never saved, and a Shipping build draws none. The editor's own overlays (grid, selection, shapes) are not debug draw.
_Avoid_: gizmo (the editor's handles), debug view (shows a render target)

**Scene change**:
Replacing a world's entities with a scene file from a script (`Script::loadScene`), at the frame's next safe point: the scene the world was loaded from again is a *restart*. The engine answers with a `SceneChangeFinished` event.
_Avoid_: level load, scene switch, reload (assets are reloaded)

**Game state**:
A game's data that outlives its scenes (the level a menu picked, the time of the last run): structs registered with `scripting::registerGameState`, one instance of each per play, which the engine keeps outside its worlds and every world shares.
_Avoid_: globals, blackboard, persistent entity

**Player data**:
Game state that is also kept in a file between runs (a best time, the levels a player unlocked, their settings): structs registered with `scripting::registerPlayerData`, each in `<type>.json` in the save folder, read when a run or a play starts and written when the game asks. It is no part of a save game.
_Avoid_: profile, preferences, settings file, persistent state

**Player settings**:
What the player chose about how the game runs (fullscreen, vsync, the frame limit, and the master, effects, music, ambience, voice and UI volumes): the engine's own player data, `aegis::PlayerSettings`, which the runtime applies at the start and when a script asks, and the editor never does. A game's own options (the look sensitivity) are a player data type of the game.
_Avoid_: options, preferences, user settings, graphics settings (an effect's quality or method)

**Registered field**:
A member of a component, script, control, game state or other registered type that files, the inspector and tools know by a name: declared beside the member with `AEGIS_FIELD`, or named in the type's registration (`TypeBuilder::field`). The name is the file format, so it is always written out.
_Avoid_: property (an accessor pair registered like one), attribute, reflected member

**Inactive field**:
A registered field that means nothing for the current value of an Enum field of its type, its controller (a Collider's `radius` while its shape is a box): registered with `activeWhen` (in the type's `describe` for one declared with `AEGIS_FIELD`), it is neither shown in the inspector nor saved, but still read.
_Avoid_: hidden field, disabled field

**State field**:
A registered field that holds run-time state (a dynamic body's velocity, a script's "already launched" flag): declared with `AEGIS_FIELD(name, .state = true)` or registered with `state()`, it is kept in save games but left out of scene files, overrides and the editor's copies (undo, Duplicate, the clipboard, the play-mode copy), and the inspector shows it read-only.
_Avoid_: runtime field, transient field

### Games

**Game**:
A game module plus a project: the code and the data of one title.
_Avoid_: app, application

**Game module**:
A game's code as the launcher sees it: a `GameModule`, defined once with `AEGIS_GAME_MODULE` and statically linked.
_Avoid_: game plugin, game DLL

**Game context**:
What a game's code sees of the engine: a `GameContext`, which the engine implements and hands to the game module's `onStartup` and `setupWorld` (`Engine::start`). It names no render type, so a game rebuilds only when what it sees changes.
_Avoid_: engine handle, game API

**Flavor**:
One of a game's three executables: the runtime `<Name>`, the editor `<Name>-Editor`, the only one that links the editor, or the cook `<Name>-Cook`, which writes the game's pak.
_Avoid_: build type, target

**Launcher**:
The engine's `main()`, `aegis/launch/main.cpp`, shared by every flavor of every game: it hands the game module to `runGame`, to `editor::runGame` in the editor flavor, or to `runCook` in the cook flavor.
_Avoid_: bootstrap, game main

**Shell**:
What decides, each frame, what the app shows around the game: its UI, which worlds update and render, and who receives input.
_Avoid_: layer, mode

**GameShell**:
The runtime's shell and the engine's default: the game plays in the main world and gets all the input, with no UI around it.

**EditorShell**:
The editor flavor's shell: it keeps the world in edit mode, where no scripts run, and builds the editor's UI around it.

**Editor session**:
What the editor is editing and playing, apart from its UI: the open scene and the other files with unsaved changes, the selection and edit history the panels share, and the play world while playing (`EditorSession`).
_Avoid_: editor state

**Workspace**:
The editor's panels and open asset editors, and where each one sits: docked in the layout, in the right column or its side rail, in the drawer or pinned below the viewport, or floating.

**Asset editor**:
A window of the editor that shows one open asset, its settings and its preview; there is one per open asset.
_Avoid_: asset panel, document window

**Preview scene**:
The world an asset editor shows its asset in, with a camera of its own and, but for a UI document's, a sky and a light; it is in no scene file and no play world.
_Avoid_: thumbnail, preview world

**Editor action**:
A named command of the editor ("file.save") with its label and shortcut, which menus, shortcuts and the command palette all run.
_Avoid_: command, key binding

**Editor script**:
The clicks, drags and keys of a user at the editor, with what must come of them, that `aegis-test --editor` plays on an EditorShell (`EditorScript`). It is a test, no script of a game.
_Avoid_: UI test, macro

**Command palette**:
The editor's search popup that finds and runs editor actions, opens panels and scenes, selects entities and reveals assets.
_Avoid_: quick open, omnibox

**Active entity**:
The selected entity a multi-selection takes its reference from: the one the Inspector names, whose order and values a multi-edit starts from.
_Avoid_: primary selection, lead entity

**Safe point**:
The moment in each frame when the shell runs: input has been read, and no world is being updated or rendered.

**Shell reply**:
What the shell tells the engine about one frame: which worlds update and which one renders, who receives input, where the game's cursor is, which canvases show, which views render and the revision of the passes the shell declares (its graph revision, which rebuilds the frame graph when it changes). The shell gives one each frame, at the safe point.
_Avoid_: frame decision, frame plan (the view plan is the frame graph's views)

**InputRouter**:
The engine's part that holds the one input a game reads, the window's or a headless run's own, and decides each frame who gets it: the shell keeps its part, the canvases of the shown world take theirs, and the worlds' scripts read the rest. One of the engine's internal parts: no game and no shell sees it.

**PlayerStore**:
The engine's part that holds the game state with its player data, and the player's rebindings, in memory and in their files. One of the engine's internal parts: no game and no shell sees it.
_Avoid_: player profile

**WorldHost**:
The engine's part that holds its worlds and replaces a world's entities whole, in one place: with a scene, with a save game, or with nothing (a reset). One of the engine's internal parts: no game and no shell sees it.

**Input action**:
A named button a game reads instead of a key ("Jump"): down while any of its inputs (keys, mouse buttons, gamepad buttons or axes) is.
_Avoid_: action binding, key binding (the editor's shortcuts are editor actions)

**Input axis**:
A named value from -1 to 1 a game reads instead of keys ("MoveX"), from a pair of inputs or a gamepad axis, times its binding's scale.

**Input map**:
A project's input actions and axes, `platform::InputMap`, from its project file, with the player's rebindings laid over them. `InputState` reads them by name.
_Avoid_: action map, input settings

**Rebinding**:
The inputs a player gave an input action or axis in place of the project's, its whole list: a script sets them (`Script::setActionBindings`, `setAxisBindings`), and the runtime keeps those that differ from the project's in `input.json` in the save folder. In the editor one lasts for a play. Neither player data nor a player setting.
_Avoid_: remapping, key binding (the editor's shortcuts are editor actions), custom controls

**Step input**:
What a script reads as its input (`Script::input`) while an `onFixedUpdate` runs, its own or the one that called its method or destroyed its entity: what is down now, and every press, release, repeat, cursor movement, scroll and typed text since the last fixed step, so a press reaches exactly one step at any frame rate (none when a UI captured it or the time scale is 0). An `InputState` of its own that gathers the frames' inputs (`InputState::accumulate`); in every other hook it reads the frame's input.
_Avoid_: buffered input, latched input

### Audio

**AudioClip**:
A sound in memory, `assets::AudioClip`: an asset from a `.wav` or `.ogg` file. It holds decoded samples, or the file's bytes if it is a streamed clip.
_Avoid_: sound file, sample

**Streamed clip**:
An `AudioClip` that keeps its file's bytes in memory and is decoded as it plays, by each of its sounds for itself: for music and other long tracks. Its file's sidecar says `"streamed": true`. Nothing is read from disk while it plays.
_Avoid_: streaming audio, music clip

**AudioSource**:
The component that plays an `AudioClip` from its entity's position, started on begin or by `audio::play`.
_Avoid_: emitter, sound component

**Sound**:
What an `AudioEngine` plays, named by its `SoundId`: one play of an `AudioClip`, from its start until it ends or is stopped. One clip can play as several sounds at once.
_Avoid_: sound instance

**One-shot**:
A sound a script starts at a place and forgets, with `audio::playAt`: it is heard once and belongs to no entity. Any other sound without an entity (one that loops, has no place, or is moved or stopped later) starts with `audio::play(world, clip, desc)`, which gives its `SoundId`, and is no one-shot.

**AudioEngine**:
The engine's one mixer, `audio::AudioEngine`, that every world's `AudioSystem` plays through. Headless it has no device and advances by frame time.
_Avoid_: sound manager, audio device

**Bus**:
One of the six groups a sound plays on, `audio::Bus` (`Master`, `Effects`, `Music`, `Ambience`, `Voice`, `Ui`), each with a volume. Every other bus feeds `Master`.
_Avoid_: mixer group, channel, sound group

**Music**:
The one track a world plays, started by `audio::playMusic` on the `Music` bus: it fades in as the track before fades out, and outlasts a scene change and the load of a save game. A save game doesn't hold it.
_Avoid_: soundtrack, background track

### Physics

**Body**:
An entity's presence in its world's physics, made by the `PhysicsSystem` for each entity with a `Collider` while the world plays. Its motion type is static, kinematic or dynamic.
_Avoid_: physics object, actor

**Collider**:
The component that gives an entity's body its shape (box, sphere, capsule, the triangles of a mesh part, which only a static body may use, or their convex hull) at an offset, scaled by the entity's global scale. A `Collider` alone makes a static body.
_Avoid_: collision shape, hitbox

**RigidBody**:
The component that sets a body's motion type, mass, surface (friction and restitution), damping, gravity factor and the velocity a dynamic one starts with (`initialVelocity`).
_Avoid_: physics component

**Static body**:
A body that never moves and that others collide with. Not the same as a static entity: a static body's entity may still move, its body stays put.
_Avoid_: fixed body

**Kinematic body**:
A body that follows its entity's `Transform` (a script moves it) each fixed step and pushes dynamic bodies, unaffected by them.

**Dynamic body**:
A body moved by gravity and collisions; the `PhysicsSystem` writes its pose, blended by `alpha`, into its entity's `Transform`, so a script puts it elsewhere with `physics::teleport`.

**Character**:
An entity the `PhysicsSystem` walks through the world for its `CharacterController`: an upright capsule standing on the entity's location, moved each fixed step by the controller's desired velocity and gravity; a script sets its velocity and gravity factor, puts it elsewhere with `physics::teleport`, and changes its capsule's size with `physics::resizeCharacter`. It slides along walls, climbs steps and pushes dynamic bodies. Not a body, though it has an inner body that bodies and queries meet.
_Avoid_: player controller, character body

**Contact event**:
`ContactBegin` or `ContactEnd`, the event the `PhysicsSystem` emits after a fixed step when two entities' bodies (a character's too) start or stop touching. A pair that stays in contact sends one begin, also while its bodies sleep. A script asks for its own entity's contacts with `physics::contactsBegan`, which gives each *contact* as that entity sees it (the other entity, the point, and the normal toward the entity), and with `physics::contactsEnded`, which gives the others; the events themselves, whose two entities are in the order of their IDs, are for systems that look at every pair.
_Avoid_: collision event, collision callback

**Sensor**:
A body whose `Collider` has `sensor` set: it sends contact events for the moving bodies and characters that enter and leave its shape, but nothing collides with it. Static or kinematic.

**Collision layer**:
One of up to 16 named groups of bodies, `Default` first, listed in the project file's `"physics"` section with the pairs that don't collide (`physics::CollisionLayers`). A `Collider` or `CharacterController` names its layer; a physics query takes the layers it meets by name or as a `LayerMask` (`physics::LayerFilter`).
_Avoid_: collision group, channel, object layer (Jolt's, which also holds whether the body moves)

**Physics query**:
A question to a playing world's physics through its registry: `physics::raycast` for the first body along a ray and `physics::raycastAll` for all of them, a *sweep* (`physics::sweepSphere`, `physics::sweepCapsule`) for the first body a shape meets when moved along a direction, and `physics::overlapSphere`, `physics::overlapBox` and `physics::overlapCapsule` for the entities whose bodies overlap a volume. Its last argument, which may be left out, says what it ignores, which collision layers it meets and, for a ray or sweep, how far it goes (`physics::CastOptions`, `physics::OverlapOptions`). Its hits name their entities as `aegis::Entity`. `physics::characterGround` and `physics::characterContacts` tell what a character stands on and touches, as of the last fixed step.
_Avoid_: shape cast, trace, physics test

**Force** / **Impulse**:
How a script pushes an entity's dynamic body (`physics::addForce`, `physics::addImpulse` and their kin). A force (or torque) adds up with the others until the next fixed step and acts for that step only; an impulse, like a set velocity, changes the body's velocity at once. Either wakes a sleeping body. Asked of an entity whose body the next fixed step makes, both are kept until then; asked of one without a dynamic body, they return false and log one warning with the reason.
_Avoid_: push, kick

### Animation

**Animation clip**:
An asset of keyed translations, rotations and scales over time, each channel naming the joint or node it drives by name. Imported from a model file as one of its parts (`AnimationClip`).
_Avoid_: animation, take, sequence

**Clip marker**:
A named moment of an animation clip, in seconds from its start, such as a foot landing. Authored in its model's sidecar and read when the clip loads (`ClipMarker`). Several markers of a clip may share a name. An animator or an animation layer whose clip passes one tells the world's scripts (`ClipMarkerReached`).
_Avoid_: event (what a world's systems and scripts send each other), notify, keyframe

**Skeleton**:
An asset holding a skinned model's joints: their names, hierarchy, bind pose and inverse bind matrices. Imported from a glTF skin.
_Avoid_: rig, armature, skin

**Joint**:
One bone of a skeleton, named and placed relative to its parent joint. Joints are data in a pose, not entities.
_Avoid_: bone

**Bind pose**:
The pose a skinned mesh was modelled in, which its skeleton's inverse bind matrices undo.
_Avoid_: rest pose, T-pose

**Pose**:
The component that holds a character's current joint transforms for the skeleton it names. Meshes that share a skin share one pose.
_Avoid_: skeleton instance, animated skeleton

**Animator**:
The component that plays an animation clip, or a blend, with its speed, loop and time, into the poses at or below its entity and the node entities its clips name. Its **blend** is two clips played in step, both at the same share of their length, and mixed by the second one's share: a walk half-way to a run.
_Avoid_: animation player, animation controller

**Animation layer**:
The component that plays an animation clip over the poses at or below its entity after every animator has written them, on one joint and those below it or on all joints (`AnimationLayer`). Its *level* is how far it is faded in, its *weight* its share at full strength. How a character reloads while it runs.
_Avoid_: overlay, montage, slot

**Node animation**:
An animation clip's channels that drive entities' transforms, found by name, rather than a pose's joints.
_Avoid_: transform animation, rigid animation

**Joint attachment**:
The component that makes its entity follow one joint of a pose, at an offset: the joint named directly or through a socket, of the nearest pose at or above its parent, failing that of the first pose below its parent whose skeleton has that joint or socket (so a child of a holder follows its instance's pose). How a prop sits in a hand.
_Avoid_: bone attachment

**Socket**:
A named attachment point of a skeleton: a joint and an offset from it, authored in its model's sidecar and read when the skeleton loads. A joint attachment that names a socket follows its joint at the socket's offset, then its own, so the props held at one place share one grip.
_Avoid_: attach point, mount

**Skinned mesh**:
A mesh whose vertices carry joint weights, drawn deformed by a pose through a `SkinnedMeshRenderer`.
_Avoid_: skeletal mesh, rigged mesh

### Projects and assets

**Project**:
A game's folder of data, found by the launcher. The sample project is the `games/examples/project/` submodule.
_Avoid_: game folder

**Project file**:
A project's settings, `<project>/project.aegis`, read when the engine starts: the game's name, version and icon, the input map, the collision layers, what the cook takes besides what the scenes reach, and the scenes it leaves out.
_Avoid_: project settings, project manifest

**Project content**:
The `content/` folder of a project, which holds its assets.
_Avoid_: project assets, assets folder

**Engine content**:
The read-only assets that come with the engine, from the repository's `content/` folder.
_Avoid_: built-in assets, default assets

**AssetId**:
The random 64-bit identity of an asset or of a part of a file.
_Avoid_: GUID, UUID, asset handle

**AssetRef**:
A reference to an asset: its `AssetId` plus the shared slot the library loads it into.
_Avoid_: asset handle, asset pointer

**Asset type**:
A kind of asset the library holds, named by its C++ type's `assetType` (`"Texture"`, `"Scene"`, or one a game defines).
_Avoid_: asset kind, asset class

**Asset loader**:
What the library knows about one asset type: how to make an asset of it from its `AssetId`, and what a failed one holds instead.
_Avoid_: importer (decodes a source file), asset factory

**Asset store**:
Where the library finds an asset by its `AssetId` and reads its imported data. The *development store* is the scanned project and engine content with the import cache; a shipped game's store holds cooked assets.
_Avoid_: asset source, asset provider, asset database (the development store's index alone)

**Pak**:
The one file that holds a shipped game's cooked assets (`<Name>.pak`): their entries sorted by `AssetId`, a table of their paths and their blobs, as the import cache holds them. `PakWriter` writes it; `PakStore` is the asset store that reads it.
_Avoid_: archive, package, bundle

**Importer**:
What turns a foreign source file (a model or an image) into imported data when the import cache misses. Only the development store has importers; a shipped game has none.
_Avoid_: decoder, asset loader (makes an asset from imported data)

**Cook**:
Writing a game's pak: every asset its scenes reach and its listed extras, imported and copied out of the import cache. It records a model's new parts in the model's sidecar, as a load does. The cook flavor runs it (`<Name>-Cook`).
_Avoid_: bake, package, export (the whole shipped folder)

**Request**:
Asking the library for an asset without waiting: the `AssetRef` comes back pending and the asset is published later. A load is a request that finishes at once: its job runs on the calling thread, and the asset is ready or failed when it returns.
_Avoid_: async load, prefetch

**Load queue**:
The asset cache's requests in flight, in the order they were made: each runs its job (if it has CPU work), waits for the assets its upload needs, and is published or dropped at a safe point. Only so many run their jobs or wait to upload at once (*loads in flight*); the rest wait *queued*, in order.
_Avoid_: in-flight list, job list

**Publish**:
Giving a slot its loaded contents, which makes the asset ready or failed for every `AssetRef` that shares the slot. Only the main thread publishes: a load at once, a request at a later safe point.
_Avoid_: commit, finalize

**Hot reload**:
Giving the loaded assets of a source file changed on disk their new contents while the engine runs, in the slots their `AssetRef`s share, so every user sees them without a restart.
_Avoid_: live reload, reimport (the import alone, which a hot reload runs)

**Sub-asset**:
A part of a model file with an `AssetId` of its own: a mesh, a material or an embedded texture.
_Avoid_: sub-resource, embedded asset

**Sidecar**:
The `<file>.<ext>.meta` file next to a foreign source file, holding its `AssetId`, its import settings and its sub-assets' IDs.
_Avoid_: meta file, metadata file

**Scene instance**:
The entities a scene asset (a prefab, a model) produced in a world, below the holder, which keeps a link to that scene and recreates them from it.
_Avoid_: prefab instance

**Holder**:
The entity a scene instance hangs below, which saves as the link to the scene instead of the instance's entities.

**Instance member**:
An entity a scene instance created below its holder (`InstanceMember`), recreated from the scene and edited only through overrides. It takes no children of its own.

**Override**:
A field of a scene instance's entity set to a value of the instance's own, stored on the holder by the entity's local ID, component and field, and written over the scene's value.
_Avoid_: modification, property override

**Unpack**:
Turning a scene instance's entities into plain entities of the scene that holds it, dropping the link and its overrides.
_Avoid_: break prefab, make local

**Save game**:
A file that holds a whole running world: every entity by stable ID with its state fields, the entities of scene instances included, the world's time, and the game state, but never player data. User data, not an asset. *Snapshot* captures one from a world; *restore* brings it back into an empty world.
_Avoid_: savestate, save file, checkpoint

**Save slot**:
The name a game saves a save game under and loads it back by (`"quick"`): 1 to 64 characters of letters, digits, `_` and `-`, so it is a file name in the save folder, and never a path.
_Avoid_: save file, save name, save path

**Save folder**:
The folder a run keeps its save games, player data and rebindings in: `.aegis/saved/` in the project for a run on the project, `saves` in the user's data folder for a shipped game. A run without one saves nothing.
_Avoid_: save games' folder, user data folder (a shipped game's save folder is inside it)

### UI

**Control**:
One element of the engine's own retained UI (`aegis.ui`): a typed object with a rectangle, a name and ordered child controls, such as a `Label`, a `Button` or a container.
_Avoid_: widget (the editor's ImGui helpers), element, node (`reflect::Node`)

**Control tree**:
The controls a UI document produced for one canvas, alive while the canvas shows it. Changing a control changes the tree, never the document.
_Avoid_: UI tree, node tree, DOM

**UI document**:
An asset (`.ui`, asset type `"UiDocument"`) that holds a saved control tree: its controls, their fields and their children.
_Avoid_: UI layout, UI scene, form

**Canvas**:
The component (`UiCanvas`) that shows a UI document on a view, with its sort order and scale mode: each canvas has a control tree of its own.
_Avoid_: UI host, UI layer, screen

**Canvas pass**:
The frame-graph pass that draws the canvases onto a view's "Final", after post-processing.
_Avoid_: UI pass (ImGui's)

**Control ID**:
A control's identity within its UI document (`ControlId`): a 64-bit value that the file holds and that survives renames and moves. The editor's selection, undo and overrides name controls by it.
_Avoid_: node ID, stable ID (an entity's)

**Control path**:
The names of a control and of its ancestors below the document's root, joined by `/`, by which scripts name it with its canvas's entity (`ui::find(canvas, "Hud/Score")`, `ui::pressed`).
_Avoid_: node path, selector

**Container**:
A control that places its children itself (`Row`, `Column`, `Grid`, `Margin`, `Center`, `ScrollContainer`), in place of their anchors and offsets.
_Avoid_: layout group, panel

**Scroll offset**:
How far a `ScrollContainer`'s content (or an item list's rows) is moved up and left behind its viewport (its rectangle less the scroll bars that show), in UI units: run-time state, which a UI document never saves.
_Avoid_: scroll position, scroll value

**Scroll bar**:
The bar a control that scrolls draws beside its content (`ui::ScrollBar`): a part of that control, not a control of its own, styled by the one theme type `ScrollBar` whichever control it is on.
_Avoid_: scroller, VScrollBar and HScrollBar (Godot's, which are controls)

**Item list**:
A control (`ui::ItemList`) that draws a column of one-line text items from data, with no control per row, so it lays out, draws and hits only the rows in view (a virtualized list); one item is selected at most, and activating it (a double click or Enter) is an event of its own.
_Avoid_: list view, list box, virtual list

**Line edit**:
A control (`ui::LineEdit`) that edits one line of UTF-8 text: the engine's text field, after Godot's `LineEdit`. While it has the focus and is editable it holds the **Text focus**.
_Avoid_: text box, input field, text input (the host's typed text)

**Caret**:
Where a text field's typing goes: a byte index into its UTF-8 text, always on a codepoint boundary, drawn as a bar between two glyphs. With the selection's other end it marks the selection, which is empty when both are the same.
_Avoid_: cursor (the mouse's), insertion point

**Popup**:
A control (`ui::Popup`) whose subtree shows above the whole control tree while it is open, outside its parent's rectangle and clip, and takes the pointer and the keyboard as a modal tree does: a dropdown's list. It stays where its owner put it in the tree, so it keeps its control path and its theme lookups; only its layout, drawing and hit testing are the tree's own.
_Avoid_: overlay, popup window (Godot's popups are windows), dropdown (a control that opens one)

**Internal child**:
A control another control owns as a part of itself (`Control::addInternalChild`): laid out, drawn, hit and focused like a child, but absent from `children()`, so a UI document never saves it, the editor never lists it and it has no control path. Its control events go to its owner, never to the game.
_Avoid_: private child, hidden child, sub-control

**Theme**:
An asset of style properties (colors, fonts, sizes, style boxes) per control type and state, which a control looks up through its ancestors to the default theme.
_Avoid_: stylesheet, skin

**Theme variation**:
A named variant of a control type in a theme (`DangerButton` for a `Button`), which a control picks by name and which falls back to its base type.
_Avoid_: style class

**Theme type chain**:
The control types a control is styled as, nearest first, declared in code (`Control::themeTypes()`): an `OptionButton` is styled as `OptionButton`, then `Button`, so a theme's `Button` entry styles it where its own entry is silent. Most controls' chain is their own type alone.
_Avoid_: theme inheritance, type fallback

**Style box**:
How a theme draws a control's background: a flat fill with corner radius, border and shadow, or a nine-slice texture.
_Avoid_: background, frame

**Glyph atlas**:
A font's glyphs as signed distance fields packed into one single-channel image (`GlyphAtlas`), held as CPU pixels: it grows when full and records the region that changed, for the canvas pass to upload.
_Avoid_: font texture, glyph cache

**Text layout**:
Text turned into positioned glyph quads at a font size within a box, wrapped, aligned and cut with an ellipsis (`TextLayout`): what a control measures and draws its text with.
_Avoid_: shaping (what HarfBuzz would add), text run

**Scale mode**:
How a canvas turns UI units into pixels: by a reference resolution (a game's HUD keeps its proportions at any window size) or by the display's DPI scale (the editor's panels).
_Avoid_: scale policy, stretch mode

**Mouse filter**:
Whether a control takes the pointer over its rectangle (`MouseFilter`): `Stop` makes it a hit target that hides the pointer from the controls below it and from the game, `Ignore` lets the pointer pass.
_Avoid_: hit test mode, raycast target, pointer events

**Focus**:
The one control of a control tree that the UI's keys go to, given by a click or by Tab as its **Focus mode** allows, or by a script (`ControlTree::setFocus`); while a control has it, Tab (with Shift) and the keys that control reads (Enter and Space for a Button, Left and Right for a Slider) stay the UI's and don't reach the game, and Escape drops it unless the tree is modal (a modal tree takes every key).
_Avoid_: selection (the editor's), active control

**Text focus**:
The **Focus** held by a control that takes text (a text field): while it lasts, every key and the typed text are the UI's, the Escape that drops it included, and the gamepad stays the game's.
_Avoid_: keyboard capture (a modal tree's, which takes the gamepad too), input focus

**Focus mode**:
What gives a control the **Focus** (`FocusMode`), as Godot's: `None` never (a click presses it and leaves the focus where it was), `Click` a click on it, `All` a click and Tab. A control field; Button, CheckBox and Slider start with `All`, other controls with `None`.
_Avoid_: focusable, tab stop (for the mode itself)

**Control event**:
What a control did in response to input (`ControlEvent`): pressed, value changed, cancel, text changed, text submitted or item activated, with its control ID. `ControlTree::handleInput` returns them for the host to pass on to scripts.
_Avoid_: signal, callback, UI message

**UI mode**:
The editor viewport's state, in edit mode only, in which it edits the controls of one UI document on the canvas of the scene that shows it: a click picks a control instead of an entity, and dragging moves or resizes the selected controls by their offsets.
_Avoid_: UI editor, layout mode, design view

### Tests

**Device test**:
A CTest test labelled `device`, which needs a live `rhi::Device`.
_Avoid_: GPU test, integration test

**Golden test**:
A device test labelled `golden`, which compares its last frame with a reference image generated on the dev GPU in a Debug build; on a software driver it renders and compares nothing.
_Avoid_: screenshot test, reference test

**Scene check**:
A device test that runs one scene with one check in it, a class in a file of its own, by the name it registers (`aegis-test --check culling`).
_Avoid_: scene variant, scene mode, scene test

**Smoke test**:
A game's headless device test, which fails only on a startup, render, validation or asset-load error.
_Avoid_: runtime test
