// aegis.editor: the editor's ImGui layer, linked only into a game's <Game>-Editor (docs/editor.md).
//
// EditorShell is the engine's Shell for the editor flavor: it builds the editor's UI at the frame's safe
// point and keeps the world in edit mode. ImGui appears only in the .cpp files.
//
// Partitions:
//   :actions        ActionRegistry: the actions the menus and the shortcuts share.
//   :panel          Panel, one window of the editor, with its Placement and Menu.
//   :asset_editor   AssetEditor, the window of one open asset, and the factory that opens it.
//   :asset_files    saveAssetFile and createAssetFile: the editor's writes of asset files, which the asset database records.
//   :control_image  (internal) A canvas's controls in an image: picking and outlining them.
//   :preview_scene  PreviewScene, an asset editor's preview in a world of its own, and PreviewViews, the views they show in.
//   :editor_shell   EditorShell.
//   :session        EditorSession: what is edited and played, without the UI (the context, the scene document's
//                   saves, play, hot reload); EditorShell owns it. Not re-exported.
//   :options        EditorOptions: the editor's command-line options (parseOptions).
//   :texture_preview TexturePreview: the frame-graph texture the Renderer panel previews; EditorShell owns it.
//   :palette        CommandPalette: the Ctrl+K search over the actions, panels, entities, assets and scenes.
//   :view_modes     The viewport's view-mode menu's names of the lighting view modes, and the settings it sets.
//   :viewport       Viewport: the scene view with the editor camera, the gizmo and picking; EditorShell owns it.
//   :workspace      Workspace: the panels and the open asset editors, and where they sit (dock, column and side rail,
//                   drawer, full viewport).
//   :panels         (internal) The built-in panels, created by name.
export module aegis.editor;

export import aegis.editor.core;
export import :actions;
export import :asset_editor;
export import :asset_files;
export import :editor_shell;
export import :options;
export import :panel;
export import :preview_scene;
export import :texture_preview;
export import :view_modes;
export import :viewport;
export import :workspace;
