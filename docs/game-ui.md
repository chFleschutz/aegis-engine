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
| `mouseFilter` | `"Stop"` (a hit target: takes the pointer from the controls below and the game) or `"Ignore"` | `"Ignore"`; `"Stop"` on Button, CheckBox, OptionButton, Slider, ScrollContainer, ItemList, LineEdit, Popup |
| `focusMode` | `"None"`, `"Click"` or `"All"` ([Focus and keys](#focus-and-keys)) | `"None"`; `"All"` on Button, CheckBox, OptionButton, Slider, ItemList, LineEdit |
| `anchorLeft` `anchorTop` `anchorRight` `anchorBottom` | number, a fraction of the parent's rectangle | `0` |
| `offsetLeft` `offsetTop` `offsetRight` `offsetBottom` | number, UI units added to each anchored edge | `0` |
| `customMinimumSize` | `[width, height]` in UI units | `[0, 0]` |
| `horizontalAlign` `verticalAlign` | `"Fill"`, `"Start"`, `"Center"`, `"End"`: how a container places it | `"Fill"` |
| `horizontalExpand` `verticalExpand` | bool: takes a share of the space a container has left | `false` |
| `stretchRatio` | number: its share against siblings that expand too | `1` |
| `clipChildren` | bool: cuts its and its children's drawing to its rectangle | `false`; `true` on ScrollContainer |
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
| `ScrollContainer` | a panel and its scroll bars (container, [Scrolling](#scrolling)) | `horizontalScrollMode`, `verticalScrollMode` (`"Disabled"`, `"Auto"`, `"ShowAlways"`, `"ShowNever"`; default `"Auto"`), `followFocus` (default `true`) |
| `Label` | text | `text` (a line break starts a new line; the inspector edits it over several lines), `fontSize` (0 takes the theme's), `horizontalTextAlign` (`"Start"`, `"Center"`, `"End"`), `verticalTextAlign` (`"Top"`, `"Center"`, `"Bottom"`), `wrap`, `ellipsis` |
| `Box` | a style box (a panel) | none |
| `TextureRect` | a texture | `texture` (asset ID), `stretch` (`"Stretch"`, `"KeepAspect"`, `"Center"`), `tint` (linear RGBA) |
| `ProgressBar` | a bar | `minimum` (0), `maximum` (100), `value`, `showPercentage` |
| `Button` | a style box and centered text | `text`, `actionMode` (`"Press"` or `"Release"`: when the pointer activates it; default `"Release"`) |
| `CheckBox` | a check box and text after it | `text`, `checked`, `actionMode` (as Button's) |
| `OptionButton` | a Button's box, the selected item's text and an arrow ([Option buttons](#option-buttons)) | `items` (one option per line), `selected` (the selected option's index, `-1` for none; default `-1`), `actionMode` (default `"Press"`) |
| `Slider` | a track and a grabber | `minimum` (0), `maximum` (100), `step` (1; 0 for none; also what the arrow keys move), `value` |
| `ItemList` | a panel, its rows of text and a scroll bar ([Item lists](#item-lists)) | `items` (one item per line), `selected` (the selected item's index, `-1` for none; default `-1`) |
| `LineEdit` | a box, its text or placeholder, the selection and a caret ([Text fields](#text-fields)) | `text`, `placeholder` (shown dimmed while the text is empty), `maxLength` (the most codepoints typing and pasting leave, `0` for no limit; default `0`), `editable` (default `true`) |
| `Popup` | a panel behind its children, above everything while open ([Popups](#popups)) | none |

Button, CheckBox and OptionButton share their input and drawing (`ui::BaseButton`). Their
`actionMode` says when the pointer activates them (Godot's `action_mode`): `"Release"` when the
button goes up over the control after a press on it (a press dragged off counts if it comes back),
`"Press"` when it goes down on it, and not again at the release. Enter and Space activate them
either way. A CheckBox is no Button: it has its own theme entry, and a theme's `Button` entry never
styles it. An OptionButton falls back to the `Button` entry through its theme type chain
([Where a control finds a property](#where-a-control-finds-a-property)).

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
  margins; `Center` puts each child at its minimum size in the middle. `ScrollContainer` shows
  content larger than itself ([Scrolling](#scrolling)).

### Scrolling

A `ScrollContainer` shows its children through a **viewport**: its rectangle less the scroll bars
that show, the vertical one down its right edge and the horizontal one along its bottom. Give it
one child that holds the content, usually a `Column`:

```json
{
  "id": "7c1d2e3f4a5b6c7d", "name": "Options", "type": "ScrollContainer",
  "fields": { "anchorRight": 1, "anchorBottom": 1, "horizontalScrollMode": "Disabled" },
  "children": [{ "id": "8d2e3f4a5b6c7d8e", "name": "Rows", "type": "Column", "children": [] }]
}
```

- **Placement:** every visible child sits at the viewport's top left, moved by the scroll offset,
  and gets the larger of its minimum size and the viewport's size on each axis, whatever its align
  fields. The content's size is the largest child's minimum size.
- **Scroll modes,** one per axis: `"Auto"` scrolls and shows a bar while the content overflows;
  `"ShowAlways"` always shows the bar; `"ShowNever"` scrolls by the wheel and by following the
  focus, with no bar; `"Disabled"` doesn't scroll, and the children are laid out to the container's
  size on that axis (a list that only scrolls down sets `horizontalScrollMode` to `"Disabled"`, so
  the container is at least as wide as its rows).
- **Minimum size:** its children's on a `"Disabled"` axis, and nothing on an axis that scrolls, so
  size it by its anchors, a `customMinimumSize` or its parent container. A bar that shows adds its
  width to the other axis.
- **Wheel:** a wheel step scrolls vertically by the theme's `scrollStep`, and horizontally with
  Shift held or for a wheel's sideways steps. At the end of its range a container leaves the wheel
  to the container around it.
- **Bars:** dragging a bar's grabber scrolls, keeping where the grabber was taken; a press on the
  track pages by the viewport's size towards the pointer. The bars are part of the container, not
  controls: a document never lists them, and they are styled by the theme type `ScrollBar`
  ([Properties per control type](#properties-per-control-type)).
- **Follow focus:** with `followFocus`, a control below the container that takes the focus by Tab
  or by a press is scrolled into view by the least distance. Nested containers each do so; the
  outer one may take a second frame to settle.
- **The scroll offset** is in UI units and is run-time state: a document never saves it, and the
  editor shows the container at offset 0. It is kept inside the content at every layout, so
  content that shrinks pulls it back.
- The children are cut to the viewport by `clipChildren`, which a ScrollContainer starts with;
  with it off they draw and take the pointer over the bars and outside the container.

### Item lists

An `ItemList` shows a column of one-line text items from data, with no control per row: it lays
out, draws and hits only the rows in view, so a list of 100,000 items costs about what one of 100
does. Its `items` field holds **one item per line**: a line break between two items, an empty line
for an empty item, and a line break at the very end adds none. The editor's inspector edits it over
several lines, one item per line, as it does a Label's `text`.

```json
{
  "id": "4b5c6d7e8f9a0b1c", "name": "Saves", "type": "ItemList",
  "fields": { "items": "Autosave\nChapter 2\nBefore the boss", "selected": 0,
              "customMinimumSize": [240, 160] }
}
```

- **Rows:** each is one line of the theme's font at its size plus `itemMargin` above and below;
  the text is inset by `itemMargin` at the left and ends with "…" where it doesn't fit the row
  (the panel's content width less the scroll bar).
- **Selection:** one item at most. A press on a row selects it and sends `ControlValueChanged`
  with its index (nothing when it was selected already). A second click on the same row, or
  Enter, sends `ControlItemActivated` with the selected index; two clicks that land on different
  rows only select. Up and Down move the selection by a row, PageUp and PageDown by the rows that
  fit, Home and End to the ends, each sending `ControlValueChanged` and scrolling the selection
  into view. An empty list ignores these keys. A `selected` past the items becomes `-1` at the
  next layout.
- **Scrolling:** a vertical scroll bar shows while the rows overflow, styled by the `ScrollBar`
  theme type as a ScrollContainer's; the wheel scrolls by its `scrollStep` and, at the end of the
  range, goes on to a container around the list. The scroll offset is run-time state.
- **Minimum size:** one row high and 4 ems wide, plus the panel's content margins and the bar's
  width: give a list the height it should show with `customMinimumSize` or its anchors.

### Popups

A `Popup` shows its subtree above the whole canvas while it is open: a dropdown's list, a menu.
It sits in the document where its owner needs it (a child of the Button that opens it, say), so
it keeps its control path and its theme, but it is laid out, drawn and hit apart from the tree.
It starts closed; whether it is open is run-time state, which a document never saves.

- **Closed** it is skipped as an invisible control is: not drawn, not hit, never focused.
- **Layout:** open or closed, its parent never places it and it adds nothing to its parent's
  minimum size (in a Column it takes no row). Open, it sits below the rectangle it was opened
  from (its anchor), left edges aligned; above it when it doesn't fit below; when it fits
  neither, on the side with more room, its height cut to that room. It is kept inside the canvas
  sideways. Its size is its minimum size (its `customMinimumSize` or its largest child's), at
  least as wide as the anchor. Its children are placed by their anchors and offsets inside it.
- **Drawing:** open popups draw after the whole canvas, in the order they opened, each cut to its
  own rectangle and to nothing else: a popup opened from inside a ScrollContainer shows past its
  viewport.
- **Input:** while one is open, the canvas takes the pointer and the keyboard as a modal canvas
  does. A press outside the topmost popup closes it, and every other open popup the press is
  outside of, and presses nothing: the Button under a closing dropdown stays unpressed. Escape
  closes the topmost popup (and sends no `CanvasCancelled`), unless a text field in it has the
  focus, which Escape drops first. Tab cycles within the topmost popup. A press already held when
  a popup opens stays with its control until its release.
- **Focus:** opening moves the focus to the popup's first control of focus mode `"All"`, if any;
  closing gives it back to the control that had it, if the focus is still in the popup or nowhere.
- **Closing by itself:** an open popup closes when it or a parent becomes invisible or disabled,
  or when it is removed. An invisible popup doesn't open.

### Option buttons

An `OptionButton` is a dropdown choosing one of a few named options (a quality level, a language).
It shows the selected option and opens a list of all of them. Its `items` field holds one option
per line, as an ItemList's does (and the inspector edits it over several lines as well); its text is
the selected option's, never a field of its own.

```json
{
  "id": "5c6d7e8f9a0b1c2d", "name": "Quality", "type": "OptionButton",
  "fields": { "items": "Low\nMedium\nHigh\nUltra", "selected": 2, "customMinimumSize": [200, 0] }
}
```

- **Opening:** activating it opens its list: a press (its `actionMode` is `"Press"`, so it opens as
  the button goes down), or Enter or Space while it has the focus. The list opens below it (above
  it near the canvas's bottom) as a [popup](#popups), at least as wide as the button and at most
  `maxVisibleItems` rows high, scrolling past that; it shows the selected option selected and in
  view, and takes the focus. With no items it opens nothing and shows no text.
- **Picking:** a press on an option, or Enter in the list (after Up and Down move its highlight),
  picks it: the OptionButton sends `ControlValueChanged` with its index when that changed, the list
  closes and the focus goes back to the button. Press, drag into the list and release over an
  option picks it in one gesture; a release anywhere else (on the button itself, outside the list)
  leaves the list open for a second click. Escape or a press outside closes it with no change.
- **While closed:** with the focus, Up and Down select the option before or after the selected one,
  each sending `ControlValueChanged`.
- **One control:** its popup and list are parts of it, as a ScrollContainer's bars are: a document
  holds only its `items`, `selected` and `actionMode`, the editor lists one control, and only its
  own `ControlValueChanged` reaches scripts (never the list's events).
- **Drawing:** a Button's box by its state, the selected option's text at the start, ending with
  "…" before the arrow where it doesn't fit, and the arrow ▼ (U+25BC) at 0.6 of its font size, in
  its font and `fontColor`, at its end, inset by the `normal` box's right content margin. A font
  without that glyph shows its missing glyph.
- **Minimum size:** the arrow and one line high, inside the `normal` box's content margins; the
  options' text isn't counted, so give it its width with `customMinimumSize`, its anchors or a
  container.

### Text fields

A `LineEdit` is a one-line text field (Godot's `LineEdit`): a player's name, a search, a number
typed into a tool. It takes the [text focus](#focus-and-keys) while it has the focus and is
`editable`, so every key is the UI's until Escape drops it or a script calls `setFocus(nullptr)`.

```json
{
  "id": "6d7e8f9a0b1c2d3e", "name": "Name", "type": "LineEdit",
  "fields": { "text": "", "placeholder": "Your name", "maxLength": 16, "customMinimumSize": [240, 0] }
}
```

- **Caret and selection:** byte indices into the UTF-8 text, always between two codepoints; a
  combining mark or an emoji sequence is several codepoints, each stepped over on its own. They
  are run-time state, which a document never saves.
- **Keys:** Left and Right move the caret by a codepoint (with a selection and no Shift, to its
  start or end), Home and End to the ends; with Shift held they extend the selection. Backspace and
  Delete remove the selection, or the codepoint before or after the caret. Ctrl+A selects all,
  Ctrl+C copies the selection and Ctrl+X cuts it (nothing selected: nothing copied). Enter sends
  `ControlTextSubmitted` and **keeps the focus**; Escape drops it.
- **Typing and pasting** (Ctrl+V) replace the selection at the caret. The text loses its line
  breaks and other control characters first (a tab becomes a space) and is cut to `maxLength`.
  Every edit by input sends `ControlTextChanged` with the whole text; setting `text` (a field, or
  `setText` from a script) sends nothing, drops line breaks and control characters as input does,
  and keeps a text longer than `maxLength`, which input then can't lengthen.
- **Pointer:** a press puts the caret at the nearest place between two codepoints, and dragging
  extends the selection; Shift+press extends it from the caret. Two clicks select the word under
  the press (a run between whitespace, or a run of whitespace), three the whole text.
- **Scrolling:** a text wider than the field scrolls sideways so the caret stays inside the
  `normal` box's content rectangle, and is cut to it.
- **Read-only:** with `editable` false it takes no typing or pasting and draws no caret, but the
  keys that move the caret, Ctrl+A and Ctrl+C still work, and it draws its `readOnly` box.
- **Minimum size:** one line high and 4 ems wide, plus the `normal` box's content margins.

## Canvases and scale modes

A `UiCanvas` component on an entity shows a document on every main view that draws its world. Its fields (in a scene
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
   theme variation, then each `base` in turn (until one names a type of its theme type chain),
   then each entry of its **theme type chain**, nearest first;
3. the same entries in the engine's **default theme** (below).

Each entry is asked for the control's state, then for `normal`, before the next entry.

A control's **theme type chain** is the list of control types it is styled as, nearest first,
declared in code (`Control::themeTypes()`), never in a theme file: an `OptionButton`'s is
`OptionButton`, then `Button`; every other built-in control's is its own type alone (a CheckBox
keeps its own entry). The whole chain is searched in one theme before the next: a game theme's
`Button` entry styles an OptionButton before the default theme's `OptionButton` entry does, so a
theme that restyles Button restyles OptionButton without naming it. A theme's `OptionButton` entry
still comes first, for what it sets. A game's own control class may return its own chain.

Only the nearest theme is searched: a theme set on a control replaces its ancestors' themes for its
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
| `ScrollContainer` | `panel` | style box | behind the viewport (none in the default theme) |
| `Popup` | `panel` | style box | the whole popup, behind its children |
| `ItemList` | `panel` | style box | the whole list; its content margins inset the rows |
| | `hovered` | style box | the row under the pointer |
| | `selected` | style box | the selected row |
| | `focus` | style box | over the list while it has the focus |
| | `itemMargin` | constant | the space above, below and left of a row's text (fallback 4) |
| | text, `fontSelectedColor` | | each row's text; the selected row's in `fontSelectedColor` (fallback `fontColor`) |
| `LineEdit` | `normal` | style box | the background; its content margins inset the text, which is cut to them |
| | `readOnly` | style box | the background while `editable` is false |
| | `disabled` | style box | the background while disabled |
| | `focus` | style box | over the field while it has the focus |
| | text | | its text |
| | `placeholderColor` | color | the placeholder, while the text is empty (fallback `fontColor`) |
| | `selectionColor` | color | behind the selected text (none without it) |
| | `caretColor` | color | the caret, while focused and editable (fallback `fontColor`) |
| | `caretWidth` | constant | the caret's width (fallback 1) |
| `ScrollBar` (every scroll bar; not a control type) | `scroll` | style box | the bar's track |
| | `grabber`, `grabberHighlight`, `grabberPressed` | style box | the grabber: at rest, with the pointer over it, while dragged |
| | `scrollBarWidth` | constant | how wide a bar is (fallback 8) |
| | `scrollStep` | constant | what a wheel step scrolls (fallback 48) |
| `TextureRect` | none | | its texture and `tint` field |
| `Label` | text | | its text |
| `Box` | `panel` | style box | the whole rectangle |
| `ProgressBar` | `background` | style box | the whole bar |
| | `fill` | style box | the filled part, from the left |
| | text | | the percentage, when `showPercentage` |
| `OptionButton` | `maxVisibleItems` | constant | the most rows its list shows before it scrolls (fallback 10) |
| | `normal`, `hover`, `pressed`, `disabled`, `focus`, text | | as a Button's, from its `Button` entry where its own doesn't set them; its text at the start, the arrow in its `fontColor`, inset by `normal`'s right content margin |
| | | | its list is styled by the `ItemList` and `Popup` entries |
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
border inside it. Only Button, CheckBox, OptionButton and LineEdit read `contentMargins` (to inset their content and
to grow their minimum size); a Box's panel margins move nothing, so inset a Box's children with their
offsets. A game's own control class is styled by the type name it
returns from `themeType()`, and by the chain it returns from `themeTypes()`.

`ScrollBar` is a theme type without a control: every scroll bar reads it, whichever control the bar
is on, so one entry restyles all bars. A bar looks its properties up through its control, in the
order above with the `ScrollBar` entry in place of the control's variation and type: the control's
own `themeOverrides` first (a `grabber` override on one ScrollContainer restyles that container's
bars), then the nearest theme's `ScrollBar` entry, then the default theme's. A theme variation
can't restyle bars. The bar's boxes are looked up in the `normal` state, or `disabled` on a
disabled control. A control class of a game's reads another type's entry the same way
(`themeStyleBox(name, state, "ScrollBar")`).

### The default theme

What every property falls back to (`makeDefaultTheme` in `aegis/ui/theme.cpp`). Colors are linear;
*panel* is `[0.008, 0.009, 0.012, 0.85]`, *edge* `[1, 1, 1, 0.12]`, *accent* `[0.05, 0.30, 0.80, 1]`.
"flat(fill, radius, border, margins)" is a flat box with that fill, all four corners at that radius,
a 1-unit border of that color and those content margins on every side.

| Entry | State | Values |
|---|---|---|
| `Label`, `ProgressBar`, `Button`, `CheckBox`, `ItemList`, `LineEdit` | normal | `font` Inter, `fontSize` 16, `fontColor` `[0.85, 0.85, 0.85, 1]`, `fontOutlineColor` `[0, 0, 0, 0.75]`, `outlineSize` 1 |
| | disabled | `fontColor` `[0.35, 0.35, 0.35, 1]` |
| `Box` | normal | `panel` flat(panel, 6, edge, 8) |
| `ProgressBar` | normal | `background` flat(panel, 4, edge, 0); `fill` flat(accent, 4, transparent, 0) |
| `Button` | normal | `normal` panel, `hover` `[0.03, 0.035, 0.045, 0.9]`, `pressed` `[0.02, 0.12, 0.36, 1]`, `disabled` `[0.008, 0.009, 0.012, 0.5]`: each flat(fill, 4, edge) with content margins `[12, 6, 12, 6]`; `focus`: transparent fill, radius 4, a 2-unit accent border |
| `CheckBox` | normal | `unchecked` flat(panel, 3, `[1, 1, 1, 0.35]`, 0); `checked` flat(accent, 3, accent, 0); `hover` flat(`[1, 1, 1, 0.04]`, 3, transparent, 0); `pressed` flat(`[1, 1, 1, 0.08]`, 3, transparent, 0); `focus` as Button's; `checkSize` 16; `separation` 8; no `normal` box |
| `Slider` | normal | `slider` flat(panel, 2, edge, 0); `grabberArea` flat(accent, 2, transparent, 0); `grabber` flat(`[0.85, 0.85, 0.85, 1]`, 8, `[0, 0, 0, 0.75]`, 0); `focus` as Button's; `trackHeight` 4; `grabberSize` 16 |
| | hover | `grabber` with a white fill |
| | disabled | `grabber` with a `[0.35, 0.35, 0.35, 1]` fill |
| `ScrollBar` | normal | `scroll` flat(panel, 4, transparent, 0); `grabber` flat(`[1, 1, 1, 0.25]`, 4, transparent, 0); `grabberHighlight` flat(`[1, 1, 1, 0.4]`, 4, transparent, 0); `grabberPressed` flat(accent, 4, transparent, 0); `scrollBarWidth` 8; `scrollStep` 48 |
| `ItemList` | normal | `panel` flat(panel, 4, edge, 4); `hovered` flat(`[1, 1, 1, 0.06]`, 3, transparent, 0); `selected` flat(accent, 3, transparent, 0); `focus` as Button's; `fontSelectedColor` `[1, 1, 1, 1]`; `itemMargin` 4; its bar's properties are the `ScrollBar` entry's |
| `LineEdit` | normal | `normal` flat(panel, 4, edge) and `readOnly` and `disabled` flat(`[0.008, 0.009, 0.012, 0.5]`, 4, edge), each with content margins `[8, 6, 8, 6]`; `focus` as Button's; `placeholderColor` `[0.85, 0.85, 0.85, 0.4]`; `caretColor` `[0.85, 0.85, 0.85, 1]`; `selectionColor` accent at 0.5 alpha; `caretWidth` 1 |
| `Popup` | normal | `panel` flat(`[0.02, 0.022, 0.03, 0.97]`, 6, edge, 4) |
| `OptionButton` | normal | `maxVisibleItems` 10; everything else from `Button` through its theme type chain |

The default theme has no `ScrollContainer` entry: a ScrollContainer draws no panel until a theme
gives it one.

### Applying a theme

Set the root control's `theme` field to the theme's asset ID: every control of the document then
uses it. To restyle a whole document, give the theme an entry for each control type the document
uses that draws something (its header's `types`, less `Control` and the containers; `ScrollBar` for
a document with a ScrollContainer or an ItemList) and one for each `themeVariation` its controls pick; `pause.ui`, for example, needs `Box`, `Backdrop`, `Label`,
`TitleLabel`, `Button`, `CheckBox` and `Slider`.

## Scripts

A script names a control by the entity that has the canvas and the **control path**: the names below
the root, joined by `/` (`"Menu/Items/Resume"`; the root itself is `""`). `ui::find` gives the
control, and the other calls tell what it did:

```cpp
const auto menu = context.entity();
if (auto* slider = aegis::ui::find<aegis::ui::Slider>(menu, "Menu/Items/TimeScale"))
    speed = slider->value();
if (aegis::ui::pressed(menu, "Menu/Items/Resume") || aegis::ui::cancelled(menu))
    close = true;
```

- `ui::find<T>(canvas, path)`: the control as a `T`, or null; `ui::find(canvas, path)` gives a control
  of any type. It warns once for a path without a control, a control of another type and an entity
  without a `UiCanvas`, and is silent while the document is still loading.
- `ui::pressed(canvas, path)`: whether the Button was pressed.
- `ui::valueChanged(canvas, path)`: the new value as `std::optional<float>`, the last one of several.
- `ui::textSubmitted(canvas, path)`: the submitted text as `std::optional<std::string>`.
- `ui::itemActivated(canvas, path)`: the activated item's index as `std::optional<std::int32_t>`.
- `ui::cancelled(canvas)`: whether Escape went to the canvas, a modal one.

The canvas makes its controls from the document, and changing one never changes the file. A new
document or a hot reload makes new ones, so ask `ui::find` again each time the script runs instead of
keeping its pointer. `UiCanvas::tree()` is the control tree itself, null until the document is loaded,
for what is no control's: the focus.

What the controls did is told in the update after the one it happened in, once in `onUpdate` and once
in `onFixedUpdate`. These calls don't warn about a wrong path; `ui::find` does. They read the canvas's
world events, which a script that needs every one of them, or `ControlTextChanged`, reads itself
(`context.events<aegis::ControlValueChanged>()`):

- `ControlPressed {canvas, control, path}`: a Button was pressed (a click released over it, or
  pressed on it with `actionMode` `"Press"`, or Enter or Space while it has the focus).
- `ControlValueChanged {canvas, control, path, value}`: a Slider's new value, 1 for a checked and
  0 for an unchecked CheckBox, or the index an ItemList or an OptionButton selected.
- `CanvasCancelled {canvas}`: Escape on a **modal** canvas (a pause menu closing).
- `ControlTextChanged {canvas, control, path, text}`: a text field's text was edited; `text` is its
  whole text, UTF-8.
- `ControlTextSubmitted {canvas, control, path, text}`: a text field's text was confirmed (Enter).
- `ControlItemActivated {canvas, control, path, index}`: an item of a list was activated (a double
  click or Enter); `index` is the item's.

A `ScrollContainer` is scrolled from a script in UI units: `scrollOffset()` and
`setScrollOffset({x, y})` (kept as given until the next layout brings it inside the content, so it
may be set right after filling the container), `maxScrollOffset()` (as of the last layout) and
`ensureVisible(control)`, which scrolls a control below it into view as following the focus does.
`tree->setFocus(control)` does not scroll: call `ensureVisible` with it. `ensureVisible` reads the
control's rectangle of the last layout and does nothing for a control added since (its rectangle is
still empty): call it in a later update.

An `ItemList`'s items are set from a script as a list, `setItems(std::vector<std::string>)`, and read
with `items()`; `selected()` and `setSelected(index)` (which sends no event and scrolls nowhere) are
its selection, `ensureVisible(index)` scrolls an item into view, and `scrollOffset()` and
`setScrollOffset(offset)` are its scroll offset in UI units, kept as given until the next layout as
a ScrollContainer's. Filtering or sorting is the script's: it sets the items it wants.

An `OptionButton`'s options are set from a script as a list, `setItems(std::vector<std::string>)`,
and read with `items()`; `selected()` and `setSelected(index)` (which sends no event) are its
selection.

A `LineEdit`'s text is `text()` and `setText(text)`, which puts the caret at the end, clears the
selection and sends no event. `caret()` and `setCaret(index)` are the caret as a byte index
(`setCaret` snaps it to the codepoint boundary at or before it and clears the selection),
`selection()` the selection's start and end byte indices (equal for none) and `selectAll()` selects
everything.

A `Popup` is opened from a script with the rectangle it opens from, in the canvas's pixels: usually
the rectangle of the control that opens it. `close()` closes it and `isOpen()` says whether it is
open; no event tells a script that it closed (by a press outside it or Escape), so a script that
cares checks `isOpen()`.

```cpp
const auto menu = context.entity();
if (aegis::ui::pressed(menu, "Menu/Sort"))
    if (auto* choices = aegis::ui::find<aegis::ui::Popup>(menu, "Menu/Sort/Choices"))
        choices->open(choices->parent()->rect());
```

A text field keeps the text focus after Enter, and with it every key (see "Focus and keys"). A
script that takes the text and gives the game its keys back drops the focus, as a chat or name box
does:

```cpp
if (const auto line = aegis::ui::textSubmitted(context.entity(), "Chat/Line"))
{
    send(*line);
    if (auto* tree = context.get<aegis::UiCanvas>().tree())
        tree->setFocus(nullptr);                      // the game reads its keys again
}
```

**Pausing:** `context.setTimeScale(0.0f)` stops the world's simulation from the next update; scripts
still run, with a delta of 0, and what must keep moving while paused (a menu's animation) reads
`context.time().unscaledDeltaSeconds`. The samples' `PauseMenu` (`games/examples/pause_menu.cpp`)
shows a hidden modal canvas on an input action, sets the time scale to 0, and on Resume or Escape
hides it and restores the scale from its Slider.

## Focus and keys

- **Pointer:** the topmost control with `mouseFilter` `"Stop"` under the cursor takes it; the game
  then doesn't see the mouse buttons or the wheel. A modal canvas takes the pointer everywhere.
- **Wheel:** a turn of the wheel goes to the control under the cursor that takes the pointer, then
  up through its parents until one scrolls (a `ScrollContainer` that is not at the end of its
  range).
- **Clicks:** presses on one control within 0.4 seconds and 4 pixels count on as a double or triple
  click, by the engine's clock.
- **Focus mode:** `"All"` takes the focus by a click and by Tab, `"Click"` by a click only, `"None"`
  never (a click still presses it and leaves the focus where it was). Tab moves to the next `"All"`
  control in tree order (Shift+Tab back), also from a focused `"Click"` control; a click on nothing
  drops the focus. Set a HUD's Buttons to `"None"` so clicking them never takes the game's keys.
- **Keys:** while a control of a non-modal canvas has the focus, the canvas takes only Tab (with
  both Shift keys, for Shift+Tab) and the keys that control reads; every other key reaches the
  game. A Button or CheckBox reads Enter and Space, which press or toggle it, a Slider reads
  Left and Right, which step it by its `step` (a twentieth of its range without one), and an
  ItemList reads Up, Down, Home, End, PageUp, PageDown and Enter ([Item lists](#item-lists)), and an
  OptionButton Up, Down, Enter and Space ([Option buttons](#option-buttons)), and a read-only
  LineEdit Left, Right, Home, End and the commands select all and copy: the arrow keys still
  reach the game while a Button has the focus. Escape on such a canvas drops the focus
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
  arrives as the layout makes it (dead keys and an input method's committed text included). In the
  editor's play mode the field gets the editor's Ctrl shortcuts too (Ctrl+C, Ctrl+V, Ctrl+Z, Ctrl+S);
  only the play chords stay the editor's ([`docs/editor.md`](editor.md), "Shortcuts").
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
- **Scrolling:** no touch drag-to-scroll, no kinetic or smooth scrolling, and no scrolling while a
  press is dragged near a container's edge; a press held on a bar's track pages once. Bars sit
  beside the content, never over it.
- **Popups:** no menus with submenus, tooltips or context menus yet; a popup doesn't close when the
  focus leaves it, doesn't animate, and doesn't follow its anchor when the opener moves or scrolls.
  The editor's UI mode never shows one open.
- **Option buttons:** no icons per option, separators or disabled options, no editable combo box
  (a text field with a list) and no searching in the list.
- **Text input:** a LineEdit holds one line only: no multi-line text field, undo or redo,
  Ctrl+arrow word moves, blinking caret, password fields or input filters (numbers only); the mouse
  cursor keeps its shape over it. No input method's composition (only its committed text arrives),
  and the shortcuts don't follow the keyboard layout.
