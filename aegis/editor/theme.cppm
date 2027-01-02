module aegis.editor:theme;
import std;
import :lucide;

// The editor's look (docs/editor.md, "UI design"): the fonts, the style built from the tokens of theme.h and the
// icons. The tokens are in that header, which the .cpp files include for their ImGui types.
namespace aegis::editor::theme
{
// The Lucide icons the editor uses (lucide.dev, ISC) under the editor's names. :lucide, generated from the font by
// tools/update-lucide.py, has every icon.
namespace icons
{
inline constexpr const char* select = lucide::mousePointer2;
inline constexpr const char* move = lucide::move;
inline constexpr const char* rotate = lucide::rotate3D;
inline constexpr const char* scale = lucide::scaling;
inline constexpr const char* local = lucide::box;
inline constexpr const char* world = lucide::globe;
inline constexpr const char* snap = lucide::magnet;
inline constexpr const char* shown = lucide::eye;
inline constexpr const char* hidden = lucide::eyeOff;
// The viewport's view-mode menu (the lighting view modes).
inline constexpr const char* viewMode = lucide::layers2;
// The viewport's toggle of the game's UI canvases in edit mode.
inline constexpr const char* canvases = lucide::layoutDashboard;
inline constexpr const char* uiMode = lucide::boxSelect;
// UI mode's and the inspector's Anchors popup (the anchor presets).
inline constexpr const char* anchors = lucide::anchor;
// The viewport's stats overlay toggle, and the mark of its camera speed field.
inline constexpr const char* stats = lucide::barChart3;
inline constexpr const char* speed = lucide::gauge;
inline constexpr const char* play = lucide::play;
inline constexpr const char* pause = lucide::pause;
inline constexpr const char* stop = lucide::square;
inline constexpr const char* step = lucide::stepForward;
// The menu bar's full viewport button, and the button in full viewport's top bar that leaves it.
inline constexpr const char* fullViewport = lucide::maximize2;
inline constexpr const char* leaveFullViewport = lucide::minimize2;
// The menu bar's button that folds the right column into the side rail, and unfolds it; the rail's panel buttons.
inline constexpr const char* foldColumn = lucide::panelRightClose;
inline constexpr const char* unfoldColumn = lucide::panelRightOpen;
inline constexpr const char* hierarchy = lucide::listTree;
inline constexpr const char* inspector = lucide::slidersHorizontal;
// The other panels' tabs (Content, Console and Statistics show their buttons' icons).
inline constexpr const char* renderer = lucide::gpu;
inline constexpr const char* profiler = lucide::activity;
inline constexpr const char* allEntities = lucide::list;
inline constexpr const char* camera = lucide::camera;
inline constexpr const char* light = lucide::lightbulb;
inline constexpr const char* spotLight = lucide::spotlight;
inline constexpr const char* sun = lucide::sun;
inline constexpr const char* particles = lucide::sparkles;
inline constexpr const char* decal = lucide::stamp;
inline constexpr const char* billboard = lucide::image;
inline constexpr const char* audio = lucide::volume2;

// The hierarchy's button that opens the Create menu, the inspector's Add button, and the search fields' mark.
inline constexpr const char* create = lucide::plus;
inline constexpr const char* search = lucide::search;

// The inspector's components without an entity kind's icon (the camera, lights, mesh, sky and instance have those) or one
// in the viewport (the emitter, decal, billboard and audio source above), the scripts, and a component the editor has no
// icon for (a game's).
inline constexpr const char* transform = lucide::move3D;
inline constexpr const char* dynamic = lucide::zap;
inline constexpr const char* mainCamera = lucide::video;
inline constexpr const char* ambientLight = lucide::sunDim;
inline constexpr const char* viewModel = lucide::hand;
inline constexpr const char* tint = lucide::palette;
inline constexpr const char* script = lucide::fileCode;
inline constexpr const char* genericComponent = lucide::puzzle;
// An open and a closed section of the inspector.
inline constexpr const char* expanded = lucide::chevronDown;
inline constexpr const char* collapsed = lucide::chevronRight;

// The kinds of entities in the hierarchy (the camera, light and sun above, the ambient light, the sky's environment
// and the script below are the rest).
inline constexpr const char* mesh = lucide::box;
inline constexpr const char* instance = lucide::component;
inline constexpr const char* group = lucide::group;
inline constexpr const char* empty = lucide::boxSelect;

// An empty asset slot.
inline constexpr const char* none = lucide::ban;

// The material editor's button that resets a parameter to the template's default.
inline constexpr const char* resetValue = lucide::rotateCcw;
// The shapes the material editor's preview shows the material on.
inline constexpr const char* previewSphere = lucide::circle;
inline constexpr const char* previewCube = lucide::box;
inline constexpr const char* previewPlane = lucide::square;
// The menu of a row of the inspector's Theme Overrides section (Remove).
inline constexpr const char* rowMenu = lucide::ellipsisVertical;

// The content browser's folders (the drawer button's folder is a closed one), its roots (the project's content and the
// engine's), its toolbar's Rescan and view buttons, the breadcrumb's Up button and a grid tile's button that shows a
// model's parts after it, and hides them.
inline constexpr const char* folder = lucide::folder;
inline constexpr const char* folderOpen = lucide::folderOpen;
inline constexpr const char* projectRoot = lucide::folderRoot;
inline constexpr const char* engineRoot = lucide::package;
inline constexpr const char* rescan = lucide::refreshCw;
inline constexpr const char* listView = lucide::layoutList;
inline constexpr const char* gridView = lucide::layoutGrid;
inline constexpr const char* up = lucide::arrowUp;
inline constexpr const char* showParts = lucide::chevronRight;
inline constexpr const char* hideParts = lucide::chevronLeft;
// Its toolbar's New Material and New UI Document.
inline constexpr const char* newMaterial = lucide::filePlus;
inline constexpr const char* newUiDocument = lucide::layoutPanelTop;

// The UI document editor's tab, and its rows' controls by their type; a control the editor has no icon for (a game's).
inline constexpr const char* uiDocument = lucide::layoutTemplate;
inline constexpr const char* control = lucide::square;
inline constexpr const char* rowControl = lucide::columns3;
inline constexpr const char* columnControl = lucide::rows2;
inline constexpr const char* gridControl = lucide::layoutGrid;
inline constexpr const char* marginControl = lucide::squareSquare;
inline constexpr const char* centerControl = lucide::alignCenter;
inline constexpr const char* labelControl = lucide::type;
inline constexpr const char* boxControl = lucide::rectangleHorizontal;
inline constexpr const char* textureRectControl = lucide::image;
inline constexpr const char* progressBarControl = lucide::loader;
inline constexpr const char* buttonControl = lucide::mousePointerClick;
inline constexpr const char* checkBoxControl = lucide::checkSquare;
inline constexpr const char* sliderControl = lucide::slidersHorizontal;
inline constexpr const char* genericControl = lucide::puzzle;

// The kinds of assets in the asset list (the mesh above is the static mesh).
inline constexpr const char* material = lucide::palette;
inline constexpr const char* skeleton = lucide::bone; // A skeleton part, its editor and its joints
inline constexpr const char* texture = lucide::image;
inline constexpr const char* buffer = lucide::database; // A frame-graph buffer (the Renderer panel)
inline constexpr const char* scene = lucide::clapperboard;
inline constexpr const char* environment = lucide::cloudSun;
inline constexpr const char* model = lucide::boxes;
inline constexpr const char* animationClip = lucide::film; // In the model editor's list
inline constexpr const char* file = lucide::file;

// The status bar's drawer buttons, and the pin button of a drawer panel.
inline constexpr const char* assets = lucide::folder;
inline constexpr const char* console = lucide::terminal;
inline constexpr const char* pin = lucide::pin;

// The status bar's warning and error counts.
inline constexpr const char* warning = lucide::alertTriangle;
inline constexpr const char* error = lucide::circleX;
// A console line that links to its subject (an entity, an asset or a file).
inline constexpr const char* subject = lucide::link;

// Read-only content: the members of a scene instance, the engine content.
inline constexpr const char* locked = lucide::lock;

// The recovery bar's mark: an autosave of unsaved changes.
inline constexpr const char* recovery = lucide::history;

// The command palette's rows: an action and a panel without an icon of their own, and the actions' icons (the play
// controls, the drawers, full viewport and the fold take the icons above).
inline constexpr const char* command = lucide::command;
inline constexpr const char* panel = lucide::appWindow;
inline constexpr const char* palette = lucide::search;
inline constexpr const char* newScene = lucide::filePlus2;
inline constexpr const char* openScene = lucide::folderOpen;
inline constexpr const char* save = lucide::save;
inline constexpr const char* saveAs = lucide::filePenLine;
inline constexpr const char* undo = lucide::undo2;
inline constexpr const char* redo = lucide::redo2;
inline constexpr const char* copy = lucide::copy;
inline constexpr const char* cut = lucide::scissors;
inline constexpr const char* paste = lucide::clipboardPaste;
inline constexpr const char* duplicate = lucide::copyPlus;
inline constexpr const char* destroy = lucide::trash2;
inline constexpr const char* unpack = lucide::ungroup;
inline constexpr const char* rename = lucide::pencil;
inline constexpr const char* focus = lucide::focus;
inline constexpr const char* preferences = lucide::settings;
inline constexpr const char* shortcuts = lucide::keyboard;
inline constexpr const char* about = lucide::info;
inline constexpr const char* releaseInput = lucide::mouseOff;
}

/// @brief The UI font (Inter) with the Lucide icons merged into it, and the monospace font (JetBrains Mono), from
///        'folder' (the engine content's `fonts/`), as ImGui's default font and theme::fonts(). Without the files it
///        warns and keeps ImGui's font. Call it once, before the first frame.
void loadFonts(const std::filesystem::path& folder);

/// @brief Rebuilds ImGui's style from the tokens: the colors, and the metrics times 'contentScale' (the monitor's)
///        times 'uiScale' (the user's). The fonts scale with the same two factors.
void applyStyle(float contentScale, float uiScale);

/// @brief The menu bar's vertical frame padding: taller than a frame's, so its buttons have room above and below them.
[[nodiscard]] auto menuBarPaddingY() -> float;
[[nodiscard]] auto menuBarHeight() -> float;
/// @brief The status bar's height: a frame's and an inset above and below, around its buttons.
[[nodiscard]] auto statusBarHeight() -> float;
}
