// aegis.ui: the engine's own retained UI (docs/adr/0016-own-retained-ui-for-games-and-editor.md).
//
// Partitions:
//   :error         Error, ErrorCode and describe.
//   :geometry      Rect and Sides: rectangles and per-edge values.
//   :control       Control, the base of every control: anchors, offsets, size flags and children.
//   :containers    Row, Column, Grid, Margin and Center: controls that place their children.
//   :control_tree  ControlTree: owns the root control and lays the tree out in pixels by a scale mode.
//   :font          Font and GlyphAtlas: a TrueType font's metrics and its signed-distance glyphs.
//   :text_layout   TextLayout: UTF-8 text laid out into glyph quads, wrapped, aligned and cut.
//   :theme         Theme, StyleBox and ControlState: how controls look, per control type and state.
//   :draw_list     DrawList: what a control tree draws, in pixels: style boxes, textures, glyphs and clip rectangles.
//   :display       Box, TextureRect and ProgressBar: controls that show a panel, a texture or a bar.
//   :label         Label: a control that shows text.
//   :registration  registerControl, registerControls and createControl: controls in the type registry.
export module aegis.ui;

export import :containers;
export import :control;
export import :control_tree;
export import :display;
export import :draw_list;
export import :error;
export import :font;
export import :geometry;
export import :label;
export import :registration;
export import :text_layout;
export import :theme;
