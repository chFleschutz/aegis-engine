# Game UI: documents, themes and scripts

What a game's author, or an agent writing files by hand, may put in a UI document (`.ui`) and a
theme (`.theme`), and how scripts use them. The design is
[`0016-own-retained-ui-for-games-and-editor.md`](adr/0016-own-retained-ui-for-games-and-editor.md);
the terms (**control**, **control tree**, **canvas**, **theme variation**, **style box**, **focus**
...) are defined in [`GLOSSARY.md`](../GLOSSARY.md#ui). The samples' `content/ui/hud.ui`,
`pause.ui` and `game.theme` (`games/examples/project`) are worked examples of everything below.

Both files are native asset files ([`asset-system.md`](asset-system.md#native-files)): JSON with a
header, anywhere under the project's `content/`. A new file needs a new **asset ID**: 16 random
lowercase hex digits (`"9f3b62c8d0a1e457"`), unique in the project. Other files name it by that ID,
never by its path.

## UI documents (`.ui`)

Adapted from the samples' `hud.ui` (shortened, with a theme override added to show one):

```json
{
  "type": "UiDocument",
  "id": "b1f1cbf5ac844615",
  "version": 1,
  "types": { "Control": 1, "Label": 1 },
  "root": {
    "id": "568c38c2d89b135a",
    "name": "Root",
    "type": "Control",
    "fields": { "anchorRight": 1, "anchorBottom": 1, "mouseFilter": "Ignore", "theme": "237d0449e0ae1aa6" },
    "children": [
      {
        "id": "63162997192bfd35",
        "name": "Score",
        "type": "Label",
        "fields": { "offsetRight": 640, "offsetBottom": 80, "text": "Score: 0", "fontSize": 64 },
        "themeOverrides": { "normal": { "colors": { "fontColor": [1, 0.8, 0, 1] } } }
      }
    ]
  }
}
```

- **Header:** `type` is `"UiDocument"`, `id` the document's asset ID, `version` 1, and `types` the
  version of every control type the document uses (all 1 today). A type missing from `types` or
  unknown to the engine is an error.
- **`root`:** one control. Each control has:
  - `id`: its **control ID**, 16 hex digits, not zero and unique in the document;
  - `name`: not empty, no `/`, unique among its siblings (scripts find it by **control path**);
  - `type`: a control type (below);
  - `fields` (optional): its fields by name; a field left out keeps its default;
  - `themeOverrides` (optional): theme properties for this control alone, in the layout of one
    theme entry without `base` ([Themes](#themes-theme));
  - `children` (optional): its child controls, in order. Later siblings draw on top.
- Unknown keys, types and fields are errors that name their line.

### Fields every control has

| Field | Value | Default |
|---|---|---|
| `visible` | bool; an invisible control and its subtree take no space and no input | `true` |
| `disabled` | bool; takes no input and draws in the theme's `disabled` state | `false` |
| `mouseFilter` | `"Stop"` (a hit target: takes the pointer from the controls below and the game) or `"Ignore"` | `"Ignore"`; `"Stop"` on Button, CheckBox, Slider |
| `focusMode` | `"None"`, `"Click"` or `"All"` ([Focus and keys](#focus-and-keys)) | `"None"`; `"All"` on Button, CheckBox, Slider |
| `anchorLeft` `anchorTop` `anchorRight` `anchorBottom` | number, a fraction of the parent's rectangle | `0` |
| `offsetLeft` `offsetTop` `offsetRight` `offsetBottom` | number, UI units added to each anchored edge | `0` |
| `customMinimumSize` | `[width, height]` in UI units | `[0, 0]` |
| `horizontalAlign` `verticalAlign` | `"Fill"`, `"Start"`, `"Center"`, `"End"`: how a container places it | `"Fill"` |
| `horizontalExpand` `verticalExpand` | bool: takes a share of the space a container has left | `false` |
| `stretchRatio` | number: its share against siblings that expand too | `1` |
| `clipChildren` | bool: cuts its and its children's drawing to its rectangle | `false` |
| `theme` | a theme's asset ID, or `null`: the theme this control and its subtree use | `null` |
| `themeVariation` | string: the theme variation it is styled as (`"TitleLabel"`), `""` for none | `""` |

### Control types and their own fields

| Type | Draws | Own fields |
|---|---|---|
| `Control` | nothing; groups and places children | none |
| `Row`, `Column` | nothing (containers) | `separation` (UI units between children, default 0) |
| `Grid` | nothing (container) | `columns` (default 1), `horizontalSeparation`, `verticalSeparation` |
| `Margin` | nothing (container) | `marginLeft` `marginTop` `marginRight` `marginBottom` |
| `Center` | nothing (container) | none |
| `Label` | text | `text`, `fontSize` (0 takes the theme's), `horizontalTextAlign` (`"Start"`, `"Center"`, `"End"`), `verticalTextAlign` (`"Top"`, `"Center"`, `"Bottom"`), `wrap`, `ellipsis` |
| `Box` | a style box (a panel) | none |
| `TextureRect` | a texture | `texture` (asset ID), `stretch` (`"Stretch"`, `"KeepAspect"`, `"Center"`), `tint` (linear RGBA) |
| `ProgressBar` | a bar | `minimum` (0), `maximum` (100), `value`, `showPercentage` |
| `Button` | a style box and centered text | `text` |
| `CheckBox` | a check box and text after it | `text`, `checked` |
| `Slider` | a track and a grabber | `minimum` (0), `maximum` (100), `step` (1; 0 for none; also what the arrow keys move), `value` |

Button and CheckBox share their input and drawing (`ui::BaseButton`), but a CheckBox is no Button:
each has its own theme entry, and a theme's `Button` entry never styles a CheckBox.

## Layout

All sizes are in **UI units**; the canvas's scale mode turns them into pixels.

- **Anchors and offsets** (a parent that is not a container): each edge sits at its anchor, a
  fraction of the parent's rectangle (0 its left or top, 1 its right or bottom), plus its offset.
  A control anchored at the full rectangle with offsets 48 and -48 keeps a 48-unit border; one
  anchored at 0.5 on all four edges with offsets -320, -260, 320, 260 is a 640 x 520 box centered
  in its parent (`pause.ui`'s `Menu`). A control smaller than its minimum size grows to the right
  and down.
- **Anchor presets** (the editor's buttons; in a file write the four anchors, left, top, right,
  bottom): TopLeft `0 0 0 0`, TopRight `1 0 1 0`, BottomLeft `0 1 0 1`, BottomRight `1 1 1 1`,
  Center `0.5 0.5 0.5 0.5`, TopWide `0 0 1 0`, BottomWide `0 1 1 1`, LeftWide `0 0 0 1`, RightWide
  `1 0 1 1`, FullRect `0 0 1 1`.
- **Minimum size:** the larger of `customMinimumSize` and the content's (a Label's text, a Button's
  text plus its `normal` style box's content margins, a container's children).
- **Containers** place their visible children themselves and ignore the children's anchors and
  offsets. `Row` puts them left to right and `Column` top to bottom, each at its minimum size along
  the axis; children whose `horizontalExpand` (Row) or `verticalExpand` (Column) is set share the
  space left by `stretchRatio`. Across the axis each child fills or sits at the start, center or end
  by its other align field. `Grid` fills `columns` cells per row; `Margin` insets each child by its
  margins; `Center` puts each child at its minimum size in the middle.

## Canvases and scale modes

A `UiCanvas` component on an entity shows a document on every main view. Its fields (in a scene
file under `"UiCanvas"`):

| Field | Meaning | Default |
|---|---|---|
| `document` | the UI document's asset ID | none |
| `sortOrder` | canvases draw in this order, later on top | `0` |
| `scaleMode` | `"ReferenceResolution"` (a game's) or `"Dpi"` (the display's content scale, the editor's) | `"ReferenceResolution"` |
| `referenceResolution` | the size in UI units the document is authored at | `[1920, 1080]` |
| `match` | which side the scale follows: 0 the width, 1 the height, between them a log blend | `0` |
| `visible` | a hidden canvas draws nothing and takes no input | `true` |
| `modal` | takes the pointer everywhere and every key (a pause menu) | `false` |

With `ReferenceResolution`, a 1920 x 1080 document fills a 1280 x 720 view at a factor of 2/3; at
`match` 0.5 a view twice as wide and half as tall keeps a factor of 1. Input reads the layout of
the view that shows the game.

## Themes (`.theme`)

```json
{
  "type": "Theme",
  "id": "237d0449e0ae1aa6",
  "version": 1,
  "types": {
    "Label": {
      "normal": {
        "colors": { "fontColor": [1, 1, 1, 1], "fontOutlineColor": [0, 0, 0, 0.9] },
        "constants": { "outlineSize": 2 },
        "fontSize": 36
      },
      "disabled": { "colors": { "fontColor": [0.4, 0.4, 0.4, 1] } }
    },
    "TitleLabel": { "base": "Label", "normal": { "fontSize": 72 } },
    "Box": {
      "normal": {
        "styleBoxes": {
          "panel": { "kind": "flat", "fillColor": [0.01, 0.012, 0.02, 0.9], "cornerRadius": [16, 16, 16, 16] }
        }
      }
    },
    "Button": {
      "normal": {
        "colors": { "fontColor": [1, 1, 1, 1] },
        "styleBoxes": {
          "normal": { "kind": "flat", "fillColor": [0.8, 0.25, 0.03, 1], "contentMargins": [24, 12, 24, 12] },
          "hover": { "kind": "flat", "fillColor": [1, 0.45, 0.1, 1], "contentMargins": [24, 12, 24, 12] }
        }
      }
    }
  }
}
```

A Button's style boxes are named like the states (`normal`, `hover`, ...) but are style boxes all the
same: the `Button` entry above keeps them under its `normal` state's `styleBoxes`.

- **Header:** `type` `"Theme"`, `id` its asset ID, `version` 1.
- **`types`:** (unlike a `.ui`'s `types`, which holds versions) one **entry** per control type (`"Label"`, `"Button"`, ...) or theme variation, by
  name. A **theme variation** is any other name: a control picks it with its `themeVariation`
  field. Its optional `base` names the entry it falls back to (another variation or a control
  type); without `base` it falls back to the type of the control that picks it. A chain of bases
  that loops is an error.
- **States:** an entry holds up to five states, each optional: `normal`, `hover` (the pointer is
  over it), `pressed` (held down with the pointer over it), `disabled` and `focused` (it has the
  focus). A control is in exactly one: disabled, else pressed, else hover, else focused, else
  normal. A property missing from a state is taken from `normal` of the same entry.
- **A state's properties,** each optional:
  - `colors`: by name, linear `[r, g, b, a]` (an sRGB hex value is about its 0-1 value to the
    power 2.2: `#808080` is about 0.22);
  - `constants`: by name, numbers in UI units;
  - `font`: a font's asset ID (a `.ttf` or `.otf` in `content/`, its ID in the sidecar beside it);
  - `fontSize`: the em size in UI units;
  - `styleBoxes`: by name.
- **Style boxes:** `"kind": "flat"` with `fillColor`, `cornerRadius` (`[topLeft, topRight,
  bottomRight, bottomLeft]`), `borderWidth` (drawn inside, over the fill), `borderColor`,
  `shadowColor`, `shadowSize` (blur width), `shadowOffset` (`[x, y]`) and `contentMargins` (`[left,
  top, right, bottom]`, the space kept free for content); or `"kind": "texture"` with `texture` (an
  asset ID), `sliceMargins` (nine-slice cuts in texture pixels from each edge, `[left, top, right,
  bottom]`), `tint` and `contentMargins`. Members left out keep their defaults: an opaque black
  fill (`[0, 0, 0, 1]`), no corners, `borderWidth` 0 with an opaque black `borderColor`, no shadow,
  a white tint, zero margins. A corner radius of half the box's side makes it round.
- **A style box is one value:** a box found in a state, an override or another entry replaces the
  whole box, never single members of it; repeat every member you want to keep.
- Unknown keys, a wrong kind or a wrong number of components are errors that name their line.

### Where a control finds a property

A control looks each property up by name, in this order (`Control::themeColor`):

1. its own `themeOverrides`;
2. the `theme` of the control or of its **nearest** ancestor that has one loaded: the entry of its
   theme variation, then each `base` in turn, then its control type's entry;
3. the same entries in the engine's **default theme** (below).

Each entry is asked for the control's state, then for `normal`, before the next entry. Only the
nearest theme is searched: a theme set on a control replaces its ancestors' themes for its
subtree, and whatever it leaves out comes from the default theme. A theme cannot extend another
theme: to change part of the samples' `game.theme`, copy it and edit the copy. A variation the theme lacks falls
through to the control type's entry. A property no theme has uses the control's built-in fallback
(the table below).

### Properties per control type

Style boxes a control draws in a state are looked up with that state, so a Button's `hover` box can
live in `normal` (as the samples do) or in the `hover` state. **Text** means the three text
properties: color `fontColor` (fallback white), color `fontOutlineColor` (fallback none) and
constant `outlineSize` (UI units, fallback 0), plus `font` and `fontSize`. The default theme's font
is Inter at size 16; a `fontSize` no theme has is 16.

| Control type | Property | Kind | What it draws |
|---|---|---|---|
| `Control`, `Row`, `Column`, `Grid`, `Margin`, `Center` | none | | nothing |
| `TextureRect` | none | | its texture and `tint` field |
| `Label` | text | | its text |
| `Box` | `panel` | style box | the whole rectangle |
| `ProgressBar` | `background` | style box | the whole bar |
| | `fill` | style box | the filled part, from the left |
| | text | | the percentage, when `showPercentage` |
| `Button` | `normal`, `hover`, `pressed`, `disabled` | style box | the background, the one of its state (`normal` while focused); its content margins inset the text |
| | `focus` | style box | over the button while it has the focus |
| | text | | its centered text |
| `CheckBox` | `normal`, `hover`, `pressed`, `disabled` | style box | a background behind the whole control, as a Button's |
| | `unchecked`, `checked` | style box | the box, a square at the left |
| | `focus` | style box | over the control while it has the focus |
| | `checkSize` | constant | the box's side (fallback 16) |
| | `separation` | constant | the space between box and text (fallback 8) |
| | text | | its text, after the box |
| `Slider` | `slider` | style box | the track, across the whole width |
| | `grabberArea` | style box | the track left of the grabber |
| | `grabber` | style box | the grabber, a square |
| | `focus` | style box | over the slider while it has the focus |
| | `trackHeight` | constant | the track's height (fallback 4) |
| | `grabberSize` | constant | the grabber's side (fallback 16) |

A style box no theme has is not drawn. Every box is drawn in the rectangle named above, never
outset: `focus` covers the control's own rectangle (so give it the same corner radius as the
background), a CheckBox's box sits at the left of the area inside its background's content margins,
centered vertically, and a Slider's grabber is a square of `grabberSize` centered on the track, its
border inside it. Only Button and CheckBox read `contentMargins` (to inset their content and to grow
their minimum size); a Box's panel margins move nothing, so inset a Box's children with their
offsets. A game's own control class is styled by the type name it
returns from `themeType()`.

### The default theme

What every property falls back to (`makeDefaultTheme` in `aegis/ui/theme.cpp`). Colors are linear;
*panel* is `[0.008, 0.009, 0.012, 0.85]`, *edge* `[1, 1, 1, 0.12]`, *accent* `[0.05, 0.30, 0.80, 1]`.
"flat(fill, radius, border, margins)" is a flat box with that fill, all four corners at that radius,
a 1-unit border of that color and those content margins on every side.

| Entry | State | Values |
|---|---|---|
| `Label`, `ProgressBar`, `Button`, `CheckBox` | normal | `font` Inter, `fontSize` 16, `fontColor` `[0.85, 0.85, 0.85, 1]`, `fontOutlineColor` `[0, 0, 0, 0.75]`, `outlineSize` 1 |
| | disabled | `fontColor` `[0.35, 0.35, 0.35, 1]` |
| `Box` | normal | `panel` flat(panel, 6, edge, 8) |
| `ProgressBar` | normal | `background` flat(panel, 4, edge, 0); `fill` flat(accent, 4, transparent, 0) |
| `Button` | normal | `normal` panel, `hover` `[0.03, 0.035, 0.045, 0.9]`, `pressed` `[0.02, 0.12, 0.36, 1]`, `disabled` `[0.008, 0.009, 0.012, 0.5]`: each flat(fill, 4, edge) with content margins `[12, 6, 12, 6]`; `focus`: transparent fill, radius 4, a 2-unit accent border |
| `CheckBox` | normal | `unchecked` flat(panel, 3, `[1, 1, 1, 0.35]`, 0); `checked` flat(accent, 3, accent, 0); `hover` flat(`[1, 1, 1, 0.04]`, 3, transparent, 0); `pressed` flat(`[1, 1, 1, 0.08]`, 3, transparent, 0); `focus` as Button's; `checkSize` 16; `separation` 8; no `normal` box |
| `Slider` | normal | `slider` flat(panel, 2, edge, 0); `grabberArea` flat(accent, 2, transparent, 0); `grabber` flat(`[0.85, 0.85, 0.85, 1]`, 8, `[0, 0, 0, 0.75]`, 0); `focus` as Button's; `trackHeight` 4; `grabberSize` 16 |
| | hover | `grabber` with a white fill |
| | disabled | `grabber` with a `[0.35, 0.35, 0.35, 1]` fill |

### Applying a theme

Set the root control's `theme` field to the theme's asset ID: every control of the document then
uses it. To restyle a whole document, give the theme an entry for each control type the document
uses that draws something (its header's `types`, less `Control` and the containers) and one for each
`themeVariation` its controls pick; `pause.ui`, for example, needs `Box`, `Backdrop`, `Label`,
`TitleLabel`, `Button`, `CheckBox` and `Slider`.

## Scripts

A script reaches a canvas's controls through its component and their **control path**: the names
below the root, joined by `/` (`"Menu/Items/Resume"`; the root itself is `""`).

```cpp
auto& canvas = context.get<aegis::UiCanvas>();
if (auto* tree = canvas.tree())                       // null until the document is loaded
    if (auto* slider = tree->find<aegis::ui::Slider>("Menu/Items/TimeScale"))
        speed = slider->value();
```

The tree is made from the document and changing a control changes only it, never the file; a new
document or a hot reload makes a new tree. What the controls did arrives as world events, read in the
update after the one they happened in:

- `ControlPressed {canvas, control, path}`: a Button was pressed (a click released over it, or Enter
  or Space while it has the focus).
- `ControlValueChanged {canvas, control, path, value}`: a Slider's new value, or 1 for a checked and
  0 for an unchecked CheckBox.
- `CanvasCancelled {canvas}`: Escape on a **modal** canvas (a pause menu closing).
- `ControlTextChanged {canvas, control, path, text}`: a text field's text was edited; `text` is its
  whole text, UTF-8.
- `ControlTextSubmitted {canvas, control, path, text}`: a text field's text was confirmed (Enter).
- `ControlItemActivated {canvas, control, path, index}`: an item of a list was activated (a double
  click or Enter); `index` is the item's.

```cpp
for (const auto& pressed : context.events<aegis::ControlPressed>())
    if (pressed.canvas == context.entity() && pressed.path == "Menu/Items/Resume")
        close = true;
```

A text field keeps the text focus after Enter, and with it every key (see "Focus and keys"). A
script that takes the text and gives the game its keys back drops the focus, as a chat or name box
does:

```cpp
for (const auto& submitted : context.events<aegis::ControlTextSubmitted>())
    if (submitted.canvas == context.entity() && submitted.path == "Chat/Line")
    {
        send(submitted.text);
        if (auto* tree = context.get<aegis::UiCanvas>().tree())
            tree->setFocus(nullptr);                  // the game reads its keys again
    }
```

**Pausing:** `context.setTimeScale(0.0f)` stops the world's simulation from the next update; scripts
still run, with a delta of 0, and what must keep moving while paused (a menu's animation) reads
`context.time().unscaledDeltaSeconds`. The samples' `PauseMenu` (`games/examples/pause_menu.cpp`)
shows a hidden modal canvas on an input action, sets the time scale to 0, and on Resume or
`CanvasCancelled` hides it and restores the scale from its Slider.

## Focus and keys

- **Pointer:** the topmost control with `mouseFilter` `"Stop"` under the cursor takes it; the game
  then doesn't see the mouse buttons or the wheel. A modal canvas takes the pointer everywhere.
- **Wheel:** a turn of the wheel goes to the control under the cursor, then up through its parents
  until one scrolls.
- **Clicks:** presses on one control within 0.4 seconds and 4 pixels count on as a double or triple
  click, by the engine's clock.
- **Focus mode:** `"All"` takes the focus by a click and by Tab, `"Click"` by a click only, `"None"`
  never (a click still presses it and leaves the focus where it was). Tab moves to the next `"All"`
  control in tree order (Shift+Tab back), also from a focused `"Click"` control; a click on nothing
  drops the focus. Set a HUD's Buttons to `"None"` so clicking them never takes the game's keys.
- **Keys:** while a control of a non-modal canvas has the focus, the canvas takes only Tab (with
  both Shift keys, for Shift+Tab) and the keys that control reads; every other key reaches the
  game. A Button or CheckBox reads Enter and Space, which press or toggle it, and a Slider reads
  Left and Right, which step it by its `step` (a twentieth of its range without one): the arrow
  keys still reach the game while a Button has the focus. Escape on such a canvas drops the focus
  and still reaches the game (its pause key, say). A **modal** canvas takes every key, and Escape
  there sends `CanvasCancelled`.
- **The keys a control can read:** Enter (the keypad's too), Space, the four arrows, Home, End,
  PageUp, PageDown, Backspace and Delete. Held, Tab, the arrows, PageUp, PageDown, Backspace and
  Delete repeat at the keyboard's rate; Enter, Space, Escape, Home and End don't.
- **Shortcuts:** Ctrl+A, Ctrl+C and Ctrl+X are the commands select all, copy and cut for the
  focused control, and Ctrl+V pastes the clipboard's text into a control that takes text. They need
  a Ctrl key without Alt (AltGr, which types a character, is Ctrl with Alt on Windows) and don't
  repeat. The letters are the keys at their US positions, whatever the keyboard layout: on AZERTY,
  select all is Ctrl with the key labelled Q. While a control that reads a command has the focus,
  the game sees neither that letter key nor the Ctrl keys.
- **Text focus:** while a control that takes text (a text field) has the focus, the canvas takes
  the whole keyboard, typed text included, but not the gamepad. Escape then drops the focus and
  does not reach the game; on a modal canvas the next Escape sends `CanvasCancelled`. Typed text
  arrives as the layout makes it (dead keys and an input method's committed text included).
- **Several canvases:** the canvas on top (by `sortOrder`) comes first. Once one takes the pointer,
  those below get no cursor, buttons or wheel; once one is modal or has the text focus, those below
  get no keys, typed text or paste; one with another focus keeps only the keys its control reads
  from them.
- **From a script:** `tree->setFocus(control)` gives a control the focus (a menu opening on its
  first Button), and `tree->setFocus(nullptr)` drops it. A control that is invisible, disabled or
  of focus mode `"None"` leaves the focus where it was.

## Limits

- **Text:** a font's glyph atlas holds Latin-1 (U+0020 to U+00FF) from the start and adds other
  glyphs the first time they are drawn; there is no shaping (no ligatures, right-to-left or complex
  scripts). A glyph the font lacks shows its missing glyph.
- **Outlines** reach at most the font's distance field: `FontSettings::spread` / `baseSize` ems past
  the glyph's edge (8 / 48 = 1/6 em by default), whatever `outlineSize` asks for.
- **No scrolling** containers and **no text input** controls yet: the wheel, typed text, the
  shortcuts and the clipboard reach a canvas, and a game's own control can take them.
- **Text input:** no input method's composition (only its committed text arrives), and the shortcuts
  don't follow the keyboard layout.
