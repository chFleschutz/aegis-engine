module aegis.editor:panels;
import std;
import aegis.editor.core;
import aegis.engine;
import :actions;
import :asset_editor;
import :panel;
import :preview_scene;
import :texture_preview;

namespace aegis::editor
{
// The built-in panels' names (Panel::name), for the few places that address one of them.
namespace panels
{
inline constexpr std::string_view scene = "Scene"; // Its window is titled "Hierarchy"
inline constexpr std::string_view inspector = "Inspector";
inline constexpr std::string_view content = "Content";
inline constexpr std::string_view console = "Console";
inline constexpr std::string_view preferences = "Preferences";
inline constexpr std::string_view shortcuts = "Keyboard Shortcuts";
inline constexpr std::string_view about = "About";
}

// The built-in panels, in their menus' order; each is defined in its own .cpp (ui/panels/). The dialogs are not
// listed in a menu: Edit > Preferences... and the Help menu open them.
// The hierarchy; its menus show the actions' labels and shortcuts, so 'actions' must outlive it.
[[nodiscard]] auto makeScenePanel(ActionRegistry& actions) -> std::unique_ptr<Panel>;
[[nodiscard]] auto makeAllEntitiesPanel() -> std::unique_ptr<Panel>;
[[nodiscard]] auto makeInspectorPanel() -> std::unique_ptr<Panel>;
[[nodiscard]] auto makeContentPanel() -> std::unique_ptr<Panel>;
[[nodiscard]] auto makeConsolePanel() -> std::unique_ptr<Panel>;
[[nodiscard]] auto makePreferencesPanel() -> std::unique_ptr<Panel>;
// The shortcuts of 'actions', which must outlive it, and the viewport's.
[[nodiscard]] auto makeShortcutsPanel(const ActionRegistry& actions) -> std::unique_ptr<Panel>;
[[nodiscard]] auto makeAboutPanel() -> std::unique_ptr<Panel>;
[[nodiscard]] auto makeRendererPanel(TexturePreview& preview) -> std::unique_ptr<Panel>;
[[nodiscard]] auto makeStatisticsPanel() -> std::unique_ptr<Panel>;
[[nodiscard]] auto makeProfilerPanel() -> std::unique_ptr<Panel>;

// The built-in asset editors' factories (AssetEditorFactory), each defined in its own .cpp (asset_editors/).
// The editor of the material file 'entry', with a preview shown through 'previews', which must outlive it: reads the file,
// unless it was opened before (then it keeps its edits).
[[nodiscard]] auto makeMaterialEditor(const assets::AssetEntry& entry, EditorContext& editor, FrameContext& frame, PreviewViews& previews)
    -> std::expected<std::unique_ptr<AssetEditor>, Error>;
// The editor of the skeleton 'entry', a part of a model file: requests it, and says that it loads until it has.
[[nodiscard]] auto makeSkeletonEditor(const assets::AssetEntry& entry, EditorContext& editor, FrameContext& frame)
    -> std::expected<std::unique_ptr<AssetEditor>, Error>;
// The editor of the texture 'entry', a file or a part of a model file: requests it, and says that it loads until it has.
[[nodiscard]] auto makeTextureEditor(const assets::AssetEntry& entry, EditorContext& editor, FrameContext& frame)
    -> std::expected<std::unique_ptr<AssetEditor>, Error>;
// The editor of the model file 'entry' and the viewer of the mesh 'entry', a part of a model file, with a preview shown through
// 'previews', which must outlive them: they request the asset, and say that it loads until it has.
[[nodiscard]] auto makeModelEditor(const assets::AssetEntry& entry, EditorContext& editor, FrameContext& frame, PreviewViews& previews)
    -> std::expected<std::unique_ptr<AssetEditor>, Error>;
[[nodiscard]] auto makeMeshEditor(const assets::AssetEntry& entry, EditorContext& editor, FrameContext& frame, PreviewViews& previews)
    -> std::expected<std::unique_ptr<AssetEditor>, Error>;
// The editor of the UI document 'asset', which the session has open (EditorSession::openUiDocument), with the document
// drawn through 'previews'. Its row menu shows the actions' labels and shortcuts. All but 'frame' must outlive it.
[[nodiscard]] auto makeUiDocumentEditor(std::uint64_t asset, EditorContext& editor, FrameContext& frame, ActionRegistry& actions, PreviewViews& previews)
    -> std::unique_ptr<AssetEditor>;
}
