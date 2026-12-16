# An own retained UI library serves games and, later, the editor

Decided 2026-12-05.

The engine gets its own retained UI library, `aegis.ui`. Games use it first. The editor moves onto it later, in
stages, so one UI system replaces ImGui instead of living beside it. A UI is a control tree of its own, not
entities: typed controls (`Control` and its subclasses) with reflected fields and ordered children, saved as UI
documents (`.ui`, JSON native files with per-type versions and migrations). A `UiCanvas` component shows one UI
document on a view, and its control tree belongs to that canvas. The canvas pass draws it onto the view's "Final"
after post-processing and before the shell's passes.

- **Layout:** Godot's anchors and offsets, plus containers (`Row`, `Column`, `Grid`, `Margin`, `Center`). A flex
  container can come later as one more container.
- **Style:** theme assets with theme variations and style boxes, looked up through a control's ancestors.
- **Text:** SDF glyphs from stb_truetype, behind an interface of its own, so shaping (HarfBuzz) can be added
  without changing callers.
- **Scaling:** a scale mode per canvas: a reference resolution for games, the display's DPI for the editor.
- **Identity:** a control ID per control and a name unique among its siblings. Scripts find controls by control path
  and set their properties directly, and presses and value changes reach them as world events.
- **Input:** the UI takes input first and hides what it consumed from scripts. Each control has a mouse filter, and a
  UI document can be modal.
- **Pause:** a game pauses through its world's time scale. At 0 the fixed steps stop and scripts get a delta of 0, but they keep running, and those that must work while paused (a menu) read the unscaled delta, as canvases do.
- **Custom controls:** games register their own controls like scripts, and draw them through a small 2D draw API.

Why: a game needs a HUD and menus with its own look, and a UI it authors and edits visually and as text. ImGui
gives neither: its immediate mode has no data to save or edit, and its look is hard to escape. A second library
beside ImGui would leave two systems doing one job, so the editor moves too, as Godot builds its editor from its
own controls. Retained mode is what makes UI documents, WYSIWYG editing, layout with known sizes, focus and later
animation and accessibility possible. Its cost, keeping the tree in step with game data, is met by direct access
and events now, and by a declarative API that reconciles a subtree from data before any editor panel moves. A
tree of its own fits UI better than entities do: layout, event bubbling, focus and clipping walk a tree, a widget
stays one encapsulated object, and the editor's own UI needs no world. `aegis.reflect`, the native file format and
the editor's property model and undo stack work on reflected types, not entities, so controls reuse them.

**Considered options**
- *ImGui with a game style:* the cheapest start, but code-only authoring and an ImGui look, and the editor's
  context would draw game UI outside the viewport's image.
- *RmlUi:* HTML/CSS-like documents with flexbox, transitions and data bindings, shipped in games. It caps the work
  at integration, but its documents can't be edited visually, and its elements aren't the editor's controls, so the
  editor would stay on ImGui and two systems would remain.
- *Controls as entities, in the level or in a world of their own:* this reuses the hierarchy, prefabs and entity
  references. It is what uGUI and Bevy do, and both show the cost: layout mirrored into a second tree, widgets
  split across entities, and UI mixed into the level. Unity moved on to separate documents hosted by a component,
  as here.
- *Flexbox (Yoga) and CSS-like stylesheets:* more expressive and familiar to agents, but neither suits dragging in
  an editor, and stylesheets bring selector matching and invalidation. Anchors, containers and themes are smaller.
- *A markup format of its own:* more compact than JSON, but a new parser and one more format beside scenes and
  materials.
- *Godot's process modes for pausing:* exact, but a field on every script and system now. They are the upgrade if
  the time scale's gap bites: a script that acts on input or events, not on time, still runs while paused.

**Consequences**
- **Stages and an exit:** game UI first, then the UI document editor (WYSIWYG), then UI for tools (scrolling, text
  input, virtualized lists and trees, popups, the declarative API). That stage ends with one real editor panel
  rebuilt in `aegis.ui` beside the ImGui ones. This is the checkpoint. If the panel costs too much or falls short,
  the editor stays on ImGui, and `aegis.ui` remains the games' UI. Only after it do the remaining panels, docking
  and the gizmo move, and ImGui is deleted.
- **During the migration:** ImGui and `aegis.ui` share the editor's window and its input. `aegis-editor-core` stays
  free of both as UI: it draws nothing, though it holds `aegis.ui` controls as the data it edits (a UI document's
  control tree, #790). Until then "the UI" in the engine's presentation code means the shell's ImGui.
- **Instances, not documents:** a control tree is an instance. Scripts change the tree and never the document, and
  a hot reload of a document rebuilds its trees, dropping changes made at run time.
- **Left for later:** text shaping beyond Latin-1, accessibility (a retained tree keeps it possible), world-space and
  split-screen canvases, gamepad focus navigation, UI documents placed inside others, state transitions and
  data binding.
- **What authors write:** [`docs/game-ui.md`](../game-ui.md) documents the `.ui` and `.theme` formats, every
  control's fields and theme properties, and what scripts use.

→ [M35 Game UI](https://github.com/chFleschutz/aegis-engine/milestone/36): the control tree
([#668](https://github.com/chFleschutz/aegis-engine/issues/668)), UI documents
([#669](https://github.com/chFleschutz/aegis-engine/issues/669)), text ([#670](https://github.com/chFleschutz/aegis-engine/issues/670)),
themes ([#671](https://github.com/chFleschutz/aegis-engine/issues/671)), input ([#672](https://github.com/chFleschutz/aegis-engine/issues/672)),
the canvas pass ([#673](https://github.com/chFleschutz/aegis-engine/issues/673)), the time scale
([#674](https://github.com/chFleschutz/aegis-engine/issues/674)), `UiCanvas` ([#675](https://github.com/chFleschutz/aegis-engine/issues/675)), canvas input ([#721](https://github.com/chFleschutz/aegis-engine/issues/721)),
the editor viewport ([#676](https://github.com/chFleschutz/aegis-engine/issues/676)) and the gameplay HUD
([#534](https://github.com/chFleschutz/aegis-engine/issues/534)).
