// aegis.serialize: native files (scenes, save games, player data, materials, material templates, UI documents, themes) through the type registry.
//
// The serializer knows no component: it reads and writes whatever the reflect::TypeRegistry describes, so a
// game's own types save like the built-in ones. Files are JSON (docs/asset-system.md, "Formats and
// libraries"), chosen in one place (:json).
//
// Layers (each its own partition):
//   :error     Error / ErrorCode / makeError / describe. Errors about a file carry its line.
//   :json      reflect::Node <-> JSON text: JSONC on read, one fixed layout on write.
//   :file      Writing a file atomically (a temp file renamed over it), so a failed save never leaves it half written.
//   :migration A native file type's migration chain: one upgrade per version, run on load (upgradeFile).
//   :document  (module-internal) The `{type, id, version}` header and checks every native file shares.
//   :scene     Scene files: read and check them, write them, save a world, instantiate a scene into a world; subtrees
//              documents (copied entities).
//   :material  Material files: a template's ID and parameter values, read and written as data.
//   :material_template  Material template files (surface shader, typed parameters) and a surface shader's
//              reflected parameter block, read into aegis.assets.data's MaterialTemplateDesc and SurfaceBlock.
//   :model     An imported model as a scene asset (its node hierarchy).
//   :player_data  Player data files: an object a game keeps between its runs, read and written as its type describes it.
//   :save_game Save game files: a snapshot of a running world and the game state, and restoring one into an empty world.
//   :theme     Theme files: a ui::Theme's entries, states and style boxes, read and written as data.
//   :ui_document  UI document files: read and check them, write them, instantiate one into a control tree, save a tree.
export module aegis.serialize;

export import :document;
export import :error;
export import :file;
export import :json;
export import :material;
export import :material_template;
export import :migration;
export import :model;
export import :player_data;
export import :save_game;
export import :scene;
export import :theme;
export import :ui_document;
