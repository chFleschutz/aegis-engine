// aegis.ui: the engine's own retained UI (docs/adr/0016-own-retained-ui-for-games-and-editor.md).
//
// Partitions:
//   :error         Error, ErrorCode and describe.
//   :geometry      Rect and Sides: rectangles and per-edge values.
//   :input         InputFrame, InputKey, MouseFilter and FocusMode: what the host tells a control tree about input.
//   :control       Control, the base of every control: anchors, offsets, size flags, input state and children.
//   :containers    Row, Column, Grid, Margin and Center: controls that place their children.
//   :control_tree  ControlTree: owns the root control, lays the tree out in pixels by a scale mode and handles input.
//   :font          Font and GlyphAtlas: a TrueType font's metrics and its signed-distance glyphs.
//   :text_layout   TextLayout and caretOffsets: UTF-8 text laid out into glyph quads, wrapped, aligned and cut.
//   :theme         Theme, StyleBox and ControlState: how controls look, per control type and state.
//   :draw_list     DrawList: what a control tree draws, in pixels: style boxes, textures, glyphs and clip rectangles.
//   :display       Box, TextureRect and ProgressBar: controls that show a panel, a texture or a bar.
//   :label         Label: a control that shows text.
//   :line_edit     LineEdit: a one-line text field.
//   :interactive   ActionMode, BaseButton, Button, CheckBox and Slider: controls that take input.
//   :item_list     ItemList: a virtualized list of one-line text items, drawn from data with no control per row.
//   :option_button OptionButton: a dropdown choosing one of a few named options.
//   :popup         Popup and popupRect: a control that shows above the whole tree while it is open.
//   :scroll_bar    ScrollBar: one scroll bar of a control that scrolls, a value type its owner holds.
//   :scroll_container  ScrollContainer: a container that scrolls content larger than itself.
//   :registration  registerControl, registerControls and createControl: controls in the type registry.
//
// Implementation partitions, aegis.ui's own and not exported:
//   :drawing       inset, marginsSize and drawFocus: drawing helpers the controls share.
//   :rects         inside, intersect and isWithin: the point-in-rectangle test of hit testing and the controls'
//                  pointer handling, the clip intersection drawing and hit testing share, and the ancestor test of
//                  focus, popups and moving a control.
//   :utf8          decodeUtf8At and appendUtf8: UTF-8 one codepoint at a time.
export module aegis.ui;

export import :containers;
export import :control;
export import :control_tree;
export import :display;
export import :draw_list;
export import :error;
export import :font;
export import :geometry;
export import :input;
export import :interactive;
export import :item_list;
export import :label;
export import :line_edit;
export import :option_button;
export import :popup;
export import :registration;
export import :scroll_bar;
export import :scroll_container;
export import :text_layout;
export import :theme;
