// aegis.editor.core: the editor's model, with no ImGui and no GPU (docs/editor.md).
//
// The ImGui layer (aegis.editor) reads and changes the world through it; everything here is testable on a
// plain world (aegis-tests-editor).
//
// Partitions:
//   :component_text The text a component's fields copy to the clipboard and paste from.
//   :asset_browser  AssetTree: the content browser's folders, files and filter, and the asset drag payload.
//   :chord          Chord: a shortcut's key and modifiers.
//   :color          The sRGB transfer function, and the edit of a linear color shown in sRGB.
//   :console        ConsoleBuffer: the log lines the console shows, with filters.
//   :drawers        Drawers: which drawer panel the drawer shows and which ones are pinned into the layout.
//   :full_viewport  FullViewport: whether the viewport has the whole window, and whether Play entered it.
//   :preferences    EditorPreferences: the user's settings, kept in the config folder.
//   :preview_view_pool PreviewViewPool: which preview scene each preview view of the frame graph shows.
//   :recent_scenes  RecentScenes: the project's scenes opened or saved last, for File > Open Recent.
//   :palette        The command palette's entries, its query's prefixes, and how it matches and ranks them.
//   :recent_picks   RecentPicks: the project's last palette picks, which its empty query lists.
//   :selection      The selected entities, by StableId.
//   :side_rail      SideRail: whether the right column is folded into the rail, and which panel its flyout shows.
//   :context        EditorContext: the edited world and the selection, shared by the panels.
//   :picking        Rays and bounding spheres: what a click in the viewport selects.
//   :property_model PropertyRow: how the inspector shows a registered field (its widget, label and limits).
//   :inspector      The components and scripts the inspector lists and offers, and edits through the registry.
//   :hierarchy      HierarchyRow: the rows of the hierarchy panel, in sibling order, with the closed nodes' subtrees left out;
//                   a Shift+click range over them, and the selected roots the actions act on.
//   :image_zoom     ImageZoom: where the texture editor's image lies in its window, fitted or zoomed and panned.
//   :editor_camera  EditorCamera: the viewport's camera (fly, orbit, pan, dolly, focus), never an entity.
//   :frame_time_history FrameTimeHistory: the last frames' frame, CPU and GPU times and each GPU pass's, for the Profiler
//                   panel and the status bar.
//   :graph_resources GraphResourceRow: the Renderer panel's rows of the frame graph's resources, their sort and total, the
//                   pass list's scope groups, and the editor's megabytes.
//   :material_document MaterialDocuments: the material files the material editor edits, their parameters' values and
//                   saved state, and new material files' names.
//   :skeleton_document SkeletonDocuments: the skeletons whose sockets the skeleton editor edits, their saved state, and
//                   the rules of a socket's name.
//   :import_settings_document ImportSettingsDocuments: the import settings of foreign files the texture and model editors
//                   edit, and their saved state.
//   :ui_document    EditedUiDocuments: the UI documents the editor edits, as live control trees with their saved text,
//                   ControlSelection and the rules of a control's name.
//   :ui_mode        The viewport's UI mode as data: which control a click picks, the resize handles, and what a drag
//                   does to the controls' offsets.
//   :theme_overrides The inspector's Theme Overrides section as data: a control's set overrides, what its Add menu
//                   offers, and the fields of the values and style boxes as registered types.
//   :edits          The edits the editor makes (fields, components, scripts, names, hierarchy, subtrees, material
//                   parameters, controls' fields, names and theme overrides, sockets, import settings) and applyEdit.
//   :error          Error: what the editor returns when an edit, a file or a copy fails, and describe().
//   :undo_stack     UndoStack: the history of edits (merged drags, the saved marker).
//   :commands       The structural edits (create, destroy, duplicate, move, ...), applied and recorded.
//   :selection_edits The edits of the selected entities the menus and shortcuts run: Duplicate, Delete, Copy, Cut, Paste
//                   and Unpack.
//   :canvas_size    The sizes the UI document editor draws its document at, and how its image fits the window.
//   :settled_extent SettledExtent: the viewport's render size, applied once the panel's size settles.
//   :play           PlaySession and copyWorld: play-in-editor's state and the play world's copy of the edit world.
//   :scene_file     Writing the edited scene to its file (atomically), and Save As's file names.
//   :autosave       The autosaves of the edited scenes: their files, which one to offer, and the recovery bar's text.
//   :scene_document SceneDocument: the current scene file, its unsaved changes, the action waiting for them, autosave
//                   timing and recovery.
//
// Implementation partitions, aegis.editor.core's own and not exported:
//   :settings_file  readSettingsText and writeSettingsText: the file around the JSON of the preferences, the recent
//                   scenes and the recent picks.
export module aegis.editor.core;

export import :asset_browser;
export import :autosave;
export import :chord;
export import :color;
export import :canvas_size;
export import :commands;
export import :component_text;
export import :console;
export import :context;
export import :drawers;
export import :edits;
export import :error;
export import :editor_camera;
export import :frame_time_history;
export import :graph_resources;
export import :full_viewport;
export import :hierarchy;
export import :image_zoom;
export import :import_settings_document;
export import :inspector;
export import :material_document;
export import :palette;
export import :picking;
export import :play;
export import :preferences;
export import :preview_view_pool;
export import :property_model;
export import :recent_picks;
export import :recent_scenes;
export import :scene_document;
export import :scene_file;
export import :selection;
export import :selection_edits;
export import :side_rail;
export import :skeleton_document;
export import :settled_extent;
export import :theme_overrides;
export import :ui_document;
export import :ui_mode;
export import :undo_stack;
