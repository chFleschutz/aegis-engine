// aegis.ui: the engine's own retained UI (docs/adr/0016-own-retained-ui-for-games-and-editor.md).
//
// Partitions:
//   :error         Error, ErrorCode and describe.
//   :control       Control, the base of every control: anchors, offsets, size flags and children.
//   :containers    Row, Column, Grid, Margin and Center: controls that place their children.
//   :control_tree  ControlTree: owns the root control and lays the tree out in pixels by a scale mode.
//   :registration  registerControl, registerControls and createControl: controls in the type registry.
export module aegis.ui;

export import :containers;
export import :control;
export import :control_tree;
export import :error;
export import :registration;
