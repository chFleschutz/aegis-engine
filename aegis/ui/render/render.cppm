// aegis.ui.render: draws aegis.ui's draw lists onto a view through the canvas pass
// (docs/adr/0016-own-retained-ui-for-games-and-editor.md), so aegis.ui itself stays free of rhi.
export module aegis.ui.render;
export import :canvas_pass;
export import :canvas_quads;
export import :canvas_source;
export import :glyph_atlas_images;
export import :gpu_types;
