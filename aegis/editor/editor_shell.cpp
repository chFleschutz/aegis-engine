module;

#include <cassert>
#include <cfloat>

#include <imgui.h>
#include <imgui_internal.h>
#include <imgui_stdlib.h>
#include <ImGuizmo.h>

#include "aegis/editor/theme.h"

module aegis.editor;
import std;
import aegis.assets;
import aegis.core;
import aegis.paths;
import aegis.reflect;
import aegis.render_graph;
import aegis.render_passes;
import aegis.scripting;
import aegis.serialize;
import aegis.world;
import :actions;
import :edits;
import :options;
import :panels;
import :session;
import :statistics;
import :theme;
import :widgets;

namespace aegis::editor
{
auto projectDatabase(const AssetLibrary& library) -> const assets::AssetDatabase&
{
    const auto* project = library.projectStore();
    assert(project && "the editor runs on the development store");
    return project->database();
}

namespace
{
// How often the editor looks for changed asset files (hot reload): polling is portable, and a rescan rereads only
// the files that changed.
constexpr auto assetPollInterval = std::chrono::milliseconds{ 500 };

// The file of 'scene'; empty for none, or one that is not in 'database'.
auto sceneFile(const assets::AssetDatabase& database, std::optional<assets::AssetId> scene) -> std::filesystem::path
{
    const auto* entry = scene ? database.find(*scene) : nullptr;
    return entry ? database.absolutePath(*entry) : std::filesystem::path{};
}

// A window over the whole display, behind the panels, so mouse events reach the editor everywhere.
void beginMainWindow()
{
    ImGuiViewport* viewport = ImGui::GetMainViewport();
    ImGui::SetNextWindowPos(viewport->Pos);
    ImGui::SetNextWindowSize(viewport->Size);
    ImGui::SetNextWindowViewport(viewport->ID);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));

    // The dockspace is wider than the window while the right column is folded: the window never scrolls to it
    ImGui::SetNextWindowScroll(ImVec2{ 0.0f, 0.0f });
    const ImGuiWindowFlags windowFlags = ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoCollapse |
                                         ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoBringToFrontOnFocus |
                                         ImGuiWindowFlags_NoNavFocus | ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar |
                                         ImGuiWindowFlags_NoScrollWithMouse;
    ImGui::Begin("Main Window", nullptr, windowFlags);
    ImGui::PopStyleVar(3);
}

// The menu bar's frame padding: taller than a frame's, so its buttons have room above and below them.
auto menuBarPadding() -> ImVec2
{
    return ImVec2{ ImGui::GetStyle().FramePadding.x, theme::menuBarPaddingY() };
}

// A slim vertical line at 'x' on the bar's text line starting at 'top', between groups of the status bar.
void drawBarLine(ImDrawList* drawList, float x, float top)
{
    const float fontSize = ImGui::GetFontSize();
    const float width = std::max(1.0f, std::round(theme::scale()));
    const float height = std::round(fontSize * 0.8f);
    const float lineTop = std::round(top + (fontSize - height) * 0.5f);
    drawList->AddRectFilled(ImVec2{ x, lineTop }, ImVec2{ x + width, lineTop + height }, theme::packed(theme::bgFrameActive));
}

// A timing of the status bar: a muted label, the number in tabular digits and its muted unit, in a slot as wide as
// 'widest' (a sample of the widest usual number) takes; a wider number widens it.
struct TimingSlot
{
    std::string_view label;
    std::string number;
    std::string_view unit;
    std::string_view widest;
};

// The status bar's loading indicator, its right end at 'right': while asset requests are in flight
// (AssetLibrary::jobsInFlight, those held back included), a spinner and "Loading N assets", a slim line apart from what
// is right of it if 'apart'; its tooltip counts the Pending slots. Loads report no progress, so the spinner turns
// without one. Returns its left end, 'right' when nothing loads.
auto drawLoading(const AssetLibrary& assets, float right, bool apart) -> float
{
    const std::size_t loading = assets.jobsInFlight();
    if (loading == 0)
        return right;
    const std::string label = std::format("Loading {} {}", loading, loading == 1 ? "asset" : "assets");
    const TabularText tabular;
    const float gap = ImGui::GetStyle().ItemSpacing.x;
    const float fontSize = ImGui::GetFontSize();
    const float top = ImGui::GetCursorScreenPos().y + ImGui::GetCurrentWindow()->DC.CurrLineTextBaseOffset;
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    float x = right;
    if (apart)
    {
        x -= gap + std::max(1.0f, std::round(theme::scale()));
        drawBarLine(drawList, x, top);
        x -= gap;
    }
    const float textWidth = tabular.width(label);
    tabular.draw(x - textWidth, top, theme::packed(theme::textDim), label);

    // A three-quarter ring that turns once a second, as tall as the text
    const float left = x - textWidth - gap * 0.5f - fontSize;
    const ImVec2 center{ left + fontSize * 0.5f, top + fontSize * 0.5f };
    constexpr float turn = 2.0f * std::numbers::pi_v<float>;
    const float start = static_cast<float>(std::fmod(ImGui::GetTime(), 1.0)) * turn;
    drawList->PathArcTo(center, fontSize * 0.35f, start, start + turn * 0.75f);
    drawList->PathStroke(theme::packed(theme::accent), ImDrawFlags_None, std::max(1.0f, std::round(1.5f * theme::scale())));

    if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(ImVec2{ left, top }, ImVec2{ x, top + fontSize }))
    {
        const std::size_t pending = assets.pendingCount();
        ImGui::SetTooltip("%s", std::format("{} asset {} pending", pending, pending == 1 ? "slot" : "slots").c_str());
    }
    return left;
}

// Tints the windows while a play session runs, so nobody mistakes the play world for the edit world. Returns how
// many colors to pop.
auto pushPlayTint() -> int
{
    const ImVec4 tint = theme::playTint;
    constexpr std::array tinted{ ImGuiCol_WindowBg, ImGuiCol_MenuBarBg, ImGuiCol_TitleBg, ImGuiCol_TitleBgActive, ImGuiCol_TitleBgCollapsed };
    for (const auto color : tinted)
    {
        const ImVec4 base = ImGui::GetStyle().Colors[color];
        ImGui::PushStyleColor(color, ImVec4{ std::lerp(base.x, tint.x, 0.35f), std::lerp(base.y, tint.y, 0.35f), std::lerp(base.z, tint.z, 0.35f), base.w });
    }
    return static_cast<int>(tinted.size());
}

// The layout file of 'project' as UTF-8, which ImGui expects; its folder is created. Empty if it can't be.
auto layoutFile(const std::filesystem::path& project) -> std::string
{
    const auto folder = project / ".aegis" / "editor";
    std::error_code error;
    std::filesystem::create_directories(folder, error);
    if (error)
    {
        log::warn("The editor layout is not kept: cannot create '{}' ({})", folder.string(), error.message());
        return {};
    }
    const auto file = (folder / "imgui.ini").u8string();
    return std::string{ file.begin(), file.end() };
}

// The scene file at 'path' in one of the project's (writable) roots, if the database has it and it is still there.
auto findProjectScene(const assets::AssetDatabase& database, std::string_view path) -> std::optional<assets::AssetId>
{
    for (std::size_t root = 0; root < database.roots().size(); ++root)
    {
        if (database.roots()[root].readOnly)
            continue;
        const auto id = database.find(root, path);
        const auto* entry = id ? database.find(*id) : nullptr;
        std::error_code error;
        if (entry && entry->type == "Scene" && std::filesystem::exists(database.absolutePath(*entry), error))
            return id;
    }
    return std::nullopt;
}

// Runs 'edit', an edit of the selected entities ('verb' names it: "delete"), and logs its failure about the entity that
// was active before it: the edit may destroy or deselect it. Returns the text of an edit that gives one (Copy, Cut),
// empty after a failure.
template<class Edit>
auto editSelection(EditorContext& editor, std::string_view verb, Edit&& edit)
{
    const auto subject = editor.selectedEntity() ? log::Subject::entity(editor.selection().active()->value) : log::Subject{};
    auto result = edit(editor);
    if (!result)
    {
        const log::SubjectScope scope{ subject };
        log::warn("Cannot {} the selection: {}", verb, describe(result.error()));
    }
    if constexpr (std::same_as<decltype(result), std::expected<std::string, Error>>)
        return result ? std::move(*result) : std::string{};
}

}

EditorShell::EditorShell() :
    m_hooks{
        .playStarted = [this] {
            m_playedFrames = 0;
            m_viewport.leaveUiMode(m_context); // UI mode is for edit mode
            m_viewport.setGameView(true);
            m_workspace.play(m_context.preferences().fullViewportOnPlay); },
        .playStopped = [this] {
            ++m_stops;
            m_viewport.setGameView(false);
            m_workspace.stop(); },
        .sceneClosing = [this] { m_viewport.leaveUiMode(m_context); }, // Its canvas is in the scene being replaced
        .sceneOpened = [this] { m_viewport.resetCamera(); },
    }
{
    // The console sees every message from here on, and the log still writes to stderr.
    m_logSink = log::addSink([this](const log::Message& message) { m_context.console().push(message); });

    m_workspace.add(makeScenePanel(m_actions));
    m_workspace.add(makeInspectorPanel());
    m_workspace.add(makeUiDocumentPanel(m_actions)); // A column panel after the two the default layout stacks
    m_workspace.add(makeContentPanel());
    m_workspace.add(makeConsolePanel());
    m_workspace.add(makeMaterialPanel());
    m_workspace.add(makeSkeletonPanel());
    m_workspace.add(makeRendererPanel(m_preview));
    m_workspace.add(makeStatisticsPanel());
    m_workspace.add(makeProfilerPanel());
    m_workspace.add(makeAllEntitiesPanel());
    m_workspace.add(makePreferencesPanel()); // The dialogs: Edit > Preferences... and the Help menu open them
    m_workspace.add(makeShortcutsPanel(m_actions));
    m_workspace.add(makeAboutPanel());
    buildActions();
    m_viewport.setReleaseHint(std::format("{} releases the input", m_actions.shortcut("play.release")));
}

EditorShell::~EditorShell()
{
    log::removeSink(m_logSink);
}

auto EditorShell::onStartup(Engine& engine, ShellReply& first) -> std::expected<void, EngineError>
{
    const auto options = parseOptions(engine.desc().shellOptions);
    if (!options)
        return std::unexpected{ options.error() };
    for (const auto& name : options->panels)
    {
        const Panel* panel = m_workspace.find(name);
        if (panel && panel->placement() == Placement::Drawer)
            continue;
        std::string drawers;
        for (const auto& candidate : m_workspace.panels())
        {
            if (candidate->placement() == Placement::Drawer)
                drawers += std::format("{}{}", drawers.empty() ? "" : ", ", candidate->name());
        }
        return std::unexpected{ EngineError{ .code = EngineErrorCode::InvalidArguments,
            .message = std::format("--editor-panels names drawer panels ({}) or 'all', got '{}'", drawers, name) } };
    }
    m_engine = &engine;
    theme::loadFonts(paths::content() / "fonts");
    // A drag in a window's body is the viewport's (orbit, gizmo), not a window move
    ImGui::GetIO().ConfigWindowsMoveFromTitleBarOnly = true;
    if (options->allPanels)
        m_workspace.openAll();
    m_workspace.pinPanels(options->panels);
    m_playAfterFirstFrame = options->play;
    m_stopAfter = options->stopAfter;
    if (options->fullViewport)
        m_workspace.toggleFullViewport();
    m_foldOnFirstFrame = options->fold;
    if (options->checkStats)
        m_statisticsCheck = std::make_unique<StatisticsCheck>();
    if (options->checkGraph)
        m_graphBuilds = 0;
    m_editUi = options->editUi;
    m_editSkeleton = options->editSkeleton;
    if (!options->inspect.empty())
    {
        m_preview.inspect(options->inspect);
        m_inspectCheck = true;
        m_workspace.pinPanels(std::array{ std::string{ "Renderer" } });
    }
    first.graphRevision = m_preview.revision();
    m_showTimings = !options->noTimings;
    // A headless run (a test, a screenshot) neither reads nor changes the user's layout.
    if (!engine.headless() && !engine.project().empty())
    {
        m_layoutFile = layoutFile(engine.project());
        m_palette.setRecentFile(recentPicksPath(engine.project()));
    }
    m_workspace.addSettingsHandler(); // Before the layout file is read
    ImGui::GetIO().IniFilename = m_layoutFile.empty() ? nullptr : m_layoutFile.c_str();
    // Now rather than at the first frame (ImGui's NewFrame, which then skips it), for the viewport's size it keeps
    if (!m_layoutFile.empty() && std::filesystem::exists(m_layoutFile))
        ImGui::LoadIniSettingsFromDisk(m_layoutFile.c_str());
    // The frame graph is built for the viewport's view before the first frame, so the first frame's reply, which names
    // it, doesn't rebuild it; only its extent may still change, which resizes the view's textures alone.
    const auto target = engine.targetExtent();
    first.renderViews.push_back(m_viewport.firstView({ .width = target.x, .height = target.y }));

    // The world, the scene Engine::start loaded and the preferences, which the style below reads
    start(engine, engine.startupScene());
    if (!options->select.empty())
        selectByName(options->select);
    updateStyle();
    return {};
}

void EditorShell::start(Engine& engine, std::optional<assets::AssetId> startupScene)
{
    m_engine = &engine;
    // The edits are recorded through the types, and the UI documents' unsaved changes are compared through them
    m_context.setTypes(engine.types());
    // What the edits need of the asset library (EditorContext::edits): it resolves the references of written components,
    // and material and socket edits show in the loaded material and skeleton. Control edits change the context's UI
    // documents, which publishUiDocuments gives to their asset slots
    auto& library = engine.assets();
    m_context.setAssetHooks(
        resolveAssets(library),
        [&library](const MaterialDocument& document) -> std::expected<void, Error> {
            if (auto applied = library.applyMaterialFile(assets::AssetId{ document.asset() }, document.file()); !applied)
                return makeAssetError(describe(applied.error()), std::format("cannot show the edit of '{}'", document.fileName()));
            return {};
        },
        [&library](const SkeletonDocument& document) -> std::expected<void, Error> {
            if (auto set = library.setSkeletonSockets(assets::AssetId{ document.asset() }, document.sockets()); !set)
                return makeAssetError(describe(set.error()), std::format("cannot show the sockets of '{}'", document.fileName()));
            return {};
        });
    m_context.setWorld(engine.world()); // Now, so the first frame keeps a selection made at startup
    // The scene file Engine::start loaded is the document's; none starts with a new scene
    m_document.opened(startupScene ? std::optional{ startupScene->value } : std::nullopt, readFileVersion(sceneFile(projectDatabase(engine.assets()), startupScene)));
    // A headless run (a test, a screenshot) neither reads nor changes the project's recent scenes and autosaves.
    if (!engine.headless() && !engine.project().empty())
    {
        m_recentFile = recentScenesPath(engine.project());
        m_document.setAutosaveFolder(autosaveFolder(engine.project()));
        if (auto loaded = loadRecentScenes(m_recentFile))
            m_recent = std::move(*loaded);
        else
            log::warn("The recent scenes are reset: {}", describe(loaded.error()));
    }
    // Likewise the preferences: a headless run neither reads nor changes them.
    if (!engine.headless())
    {
        m_preferencesFile = preferencesPath();
        if (m_preferencesFile.empty())
            log::warn("The editor preferences are not kept: no user config folder");
        else if (auto loaded = loadPreferences(m_preferencesFile))
            m_context.preferences() = std::move(*loaded);
        else
            log::warn("The editor preferences are reset: {}", describe(loaded.error()));
        m_savedPreferences = m_context.preferences(); // What the file holds
        if (!engine.project().empty())
            m_context.preferences().addRecentProject(engine.project());
        savePreferencesIfChanged();
    }
    rememberScene(projectDatabase(engine.assets()));
    offerRecovery(projectDatabase(engine.assets()));
}

void EditorShell::beginFrame(FrameContext& frame)
{
    if (!m_context.playing())
        m_context.setWorld(frame.world);
    // Before the panels draw, so they show what was reloaded
    pollAssets(frame);
    m_context.selection().prune(m_context.world()->registry());
    pruneControlSelection();
    if (m_document.update(std::chrono::steady_clock::now()))
        autosave(frame);
}

void EditorShell::endFrame(FrameContext& frame)
{
    publishUiDocuments(frame); // Before the worlds update, so their canvases rebuild this frame
    updateWorlds(frame);
}

void EditorShell::setPanelsDrawing(bool drawing)
{
    m_drawing = drawing;
}

void EditorShell::onShutdown()
{
    if (m_statisticsCheck)
        m_statisticsCheck->onShutdown();
    if (m_editUiAsset && !m_editUiFailed)
    {
        if (m_viewport.uiModeDocument() != *m_editUiAsset)
            log::error("Editor UI check failed: UI mode on '{}' was left before the run ended", m_editUi);
        else if (!uiModeCanvasLaidOut())
            log::error("Editor UI check failed: the canvas UI mode edits '{}' on was never laid out, so it was not drawn", m_editUi);
        else
            log::info("Editor UI check passed: '{}' was edited in UI mode on its drawn canvas until the run ended", m_editUi);
    }
    if (m_editSkeletonRequested && !m_editSkeletonFailed)
    {
        const auto* document = m_context.skeletons().find(*m_editSkeleton);
        if (m_context.shownSkeleton() != *m_editSkeleton || !document)
            log::error("Editor skeleton check failed: the Skeleton panel never showed {}", assets::AssetId{ *m_editSkeleton });
        else
            log::info("Editor skeleton check passed: the Skeleton panel showed '{}' {} with {} socket(s)", document->path(), document->key(),
                document->sockets().size());
    }
    if (m_stopAfter && m_stops == 0)
        log::error("--editor-stop: play never stopped");
    if (m_inspectCheck)
    {
        const auto state = m_preview.state();
        if (m_preview.wasShown())
            log::info("Editor inspect check passed: the Renderer panel previewed '{}'", m_preview.inspection().name);
        else
            log::error("Editor inspect check failed: the Renderer panel never previewed '{}' ({})", m_preview.inspection().name,
                state == TexturePreview::State::Missing         ? "the viewport's view declares no such texture"
                : state == TexturePreview::State::Uninspectable ? "its format can't be previewed"
                                                                : "the panel never showed it");
    }
    if (m_graphBuilds == 1u)
        log::info("Editor graph check passed: the frame graph was built once, before the first frame");
    else if (m_graphBuilds)
        log::error("Editor graph check failed: the frame graph was built {} times, not once before the first frame", *m_graphBuilds);
    savePreferencesIfChanged();
    // ImGui would save on destroying its context, after this shell (and the file name) are gone.
    if (!m_layoutFile.empty())
    {
        ImGui::SaveIniSettingsToDisk(m_layoutFile.c_str());
        ImGui::GetIO().IniFilename = nullptr;
    }
    m_workspace.removeSettingsHandler();
}

auto EditorShell::canClose() -> bool
{
    return m_document.canClose();
}

void EditorShell::reply(ShellReply& reply) const
{
    // ImGui's capture flags change only in NewFrame, and a chord is a held key: as the engine reads them later this
    // frame and at the next frame's start
    const auto& io = ImGui::GetIO();
    if (m_viewport.givesInputToGame())
    {
        // The play world's game has it, but for the key of an editor chord until it is released
        reply.capture = { .keyboard = m_actions.chordHeld() };
        reply.gameCursor = m_viewport.viewCursor();
    }
    else if (m_context.playing())
        reply.capture = { .keyboard = true, .mouse = true };
    else
    {
        const bool viewport = m_viewport.capturesInput();
        reply.capture = { .keyboard = io.WantCaptureKeyboard || viewport, .mouse = io.WantCaptureMouse || viewport };
    }

    // In play the visible canvases, the default
    if (!m_context.playing())
    {
        if (m_viewport.uiMode())
            reply.shownCanvases = { .kind = CanvasFilter::Kind::Only, .only = m_viewport.uiModeCanvas(m_context) };
        else if (!m_viewport.showsCanvases())
            reply.shownCanvases = { .kind = CanvasFilter::Kind::None };
    }

    if (auto view = m_viewport.renderView())
        reply.renderViews.push_back(std::move(*view));
    // Every reply: one left at 0 after a step would rebuild the graph again
    reply.graphRevision = m_preview.revision();
}

void EditorShell::onFrame(FrameContext& frame)
{
    beginFrame(frame);

    recordFrameTimes(frame);

    // --editor-edit-ui: the first frame asks to open the document, which enters UI mode as drawUi opens it
    const bool checkUiMode = !m_editUi.empty() && !m_editUiAsset && !m_editUiFailed && requestEditUi(frame);
    // --editor-edit-skeleton: the first frame asks the Skeleton panel to show it, which it does once it has loaded
    if (m_editSkeleton && !std::exchange(m_editSkeletonRequested, true))
        m_editSkeletonFailed = !requestEditSkeleton(frame);
    drawUi(frame);
    if (checkUiMode && m_viewport.uiModeDocument() != *m_editUiAsset)
    {
        log::error("Editor UI check failed: no canvas of the scene shows '{}', so it is not edited in UI mode", m_editUi);
        m_editUiFailed = true;
    }
    endFrame(frame);
    if (m_statisticsCheck)
        m_statisticsCheck->onFrame(m_context, frame);
    if (m_graphBuilds)
        m_graphBuilds = frame.presentation.graphBuilds(); // This frame's follow of the views came before
    // --editor-play: the first frame shows edit mode; the next one clicks Play
    if (std::exchange(m_playAfterFirstFrame, false))
        m_clickPlay = true;
    // --editor-stop: once play has run that many frames, the next one clicks Stop
    if (m_stopAfter && playing() && ++m_playedFrames == *m_stopAfter)
        m_clickPlay = true;
    updateTitle();

    // Not while a value is being dragged: that would write the file every frame
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
        savePreferencesIfChanged();
    // After the panels drew: the shapes follow this frame's selection, edits and Show menu
    m_viewport.drawShapes(m_context, m_debugLines);
    reply(frame.reply);
}

void EditorShell::onQuitRequested(FrameContext& frame, world::World& world)
{
    if (&world == playWorld())
        stopPlay(frame);
}

void EditorShell::buildGraph(render_graph::GraphBuilder& graph, const render_passes::DefaultPassesDesc& desc, const render_passes::ViewContext& view)
{
    graph.add<render_passes::DebugLinePass>(m_debugLines, desc, view);
    // After the lines: the preview shows a view's texture as the frame leaves it
    m_preview.declare(graph, desc, view);
}

void EditorShell::drawUi(FrameContext& frame)
{
    const ScopeProfiler profiler{ "Editor UI" };
    setPanelsDrawing(true);
    updateStyle();
    ImGuizmo::BeginFrame();

    const int tint = m_context.playing() ? pushPlayTint() : 0;
    beginMainWindow();
    // --editor-fold: on the first frame, once ImGui read the layout file, which keeps the folded state too
    if (std::exchange(m_foldOnFirstFrame, false))
        m_workspace.foldInto(panels::inspector);
    m_workspace.drawDragTooltip(frame); // First, so a drop target's own tooltip replaces it
    m_actions.handleShortcuts(frame, m_document, m_viewport.givesInputToGame());
    if (m_context.renameRequested())
        m_workspace.reveal(panels::inspector); // The name field is there
    if (m_context.controlRenameRequested())
        m_workspace.reveal(panels::uiDocument); // The control's row is there
    if (m_context.materialRequested())
    {
        m_workspace.reveal(panels::material); // It takes the request when it draws
        ImGui::SetWindowFocus(windowName(panels::material).c_str());
    }
    if (m_context.skeletonRequested())
    {
        m_workspace.reveal(panels::skeleton); // It takes the request when it draws
        ImGui::SetWindowFocus(windowName(panels::skeleton).c_str());
    }
    if (const auto document = m_context.takeUiDocumentRequest(); document && openUiDocument(*document, frame))
    {
        // On the canvas of the edit world that shows it (the selected entity's, a canvas's Edit button), if one does
        m_viewport.enterUiMode(m_context, *document);
        m_workspace.reveal(panels::uiDocument);
        ImGui::SetWindowFocus(windowName(panels::uiDocument).c_str()); // Also selects its tab
    }
    if (m_context.revealRequested())
    {
        m_workspace.reveal(panels::content);     // Out of full viewport, which hides the drawer
        m_workspace.showDrawer(panels::content); // It takes the request when it draws
    }
    // In full viewport the menu bar, the status bar and the floating windows are not drawn
    const bool full = m_workspace.fullViewport();
    if (!full)
        drawMenuBar(frame);
    m_workspace.drawLayout(frame);
    std::function<void()> bar;
    if (m_document.recovery())
        bar = [this] { drawRecoveryBar(); };
    std::function<void()> topBar;
    if (full)
        topBar = [this, &frame] { drawFullViewportBar(frame); };
    m_viewport.draw(m_actions, m_context, frame, bar, topBar);
    m_workspace.drawOverlays(frame);
    if (const auto scene = m_context.takeSceneRequest())
        m_document.request({ .kind = SceneAction::Kind::Open, .scene = *scene });
    if (!m_workspace.fullViewport())
    {
        m_workspace.drawRail();
        drawStatusBar(frame);
        drawStyleEditor();
    }
    m_palette.draw(frame);
    drawSaveAsPopup(frame);
    drawUnsavedPrompt(frame);
    drawFileChangedPrompt(frame);
    // Once the panels and the popups are drawn: these create, replace or destroy the world they show
    setPanelsDrawing(false);
    m_actions.runDeferred(frame);
    runSceneActions(frame);
    ImGui::End();
    ImGui::PopStyleColor(tint);
}

void EditorShell::runSceneActions(FrameContext& frame)
{
    // A restore that fails asks to reopen the scene: that runs in the same frame
    while (auto action = m_document.takeAction())
        run(*action, frame);
}

void EditorShell::run(const SceneAction& action, FrameContext& frame)
{
    assert(!m_drawing && "A scene action replaces the world while the panels draw: run it from runSceneActions");
    std::optional<std::uint64_t> opened;
    std::optional<FileVersion> file;
    if (action.kind != SceneAction::Kind::Quit)
        m_hooks.sceneClosing();
    switch (action.kind)
    {
    case SceneAction::Kind::Quit:
        frame.engine.quit();
        return;
    case SceneAction::Kind::Restore:
        restoreAutosave(action.autosave, frame);
        return;
    case SceneAction::Kind::New:
        stopPlay(frame);
        frame.engine.newScene();
        break;
    case SceneAction::Kind::Open:
        stopPlay(frame);
        file = readFileVersion(sceneFile(projectDatabase(frame.assets), assets::AssetId{ action.scene })); // Before the load reads it
        if (auto loaded = frame.engine.loadScene(assets::AssetId{ action.scene }); loaded)
        {
            opened = action.scene;
            // The editor keeps drawing while its assets arrive; a headless run (a test) renders them from the next frame
            if (frame.engine.headless())
                frame.engine.waitForAssets();
        }
        else
            log::warn("Cannot open the scene: {}", describe(loaded.error()));
        break;
    }
    m_document.opened(opened, opened ? file : std::nullopt);
    rememberScene(projectDatabase(frame.assets));
    m_hooks.sceneOpened();
    offerRecovery(projectDatabase(frame.assets));
}

auto EditorShell::currentScene() const -> std::optional<assets::AssetId>
{
    return m_document.scene().transform([](std::uint64_t scene) { return assets::AssetId{ scene }; });
}

auto EditorShell::currentSceneFile(const assets::AssetDatabase& database) const -> std::filesystem::path
{
    return sceneFile(database, currentScene());
}

void EditorShell::pollAssets(FrameContext& frame)
{
    // The reloads run in the background; the last safe point published these
    const auto published = frame.assets.takeReloaded();
    applyReloaded(frame, published.resync, published.reloaded);

    // The walk of the folders runs on a worker, one at a time; the database takes it here once it is done
    const auto now = std::chrono::steady_clock::now();
    if (!frame.assets.rescanPending() && (m_context.takeRescanRequest() || now >= m_nextAssetPoll))
    {
        m_nextAssetPoll = now + assetPollInterval;
        frame.assets.beginRescan();
    }
    auto finished = frame.assets.finishRescan();
    if (!finished)
        return;
    auto& changes = *finished;
    if (!changes)
    {
        // A broken file stays broken until it is fixed: said once, not twice a second
        auto message = describe(changes.error());
        if (message != m_assetPollError)
            log::warn("Cannot look for changed assets: {}", message);
        m_assetPollError = std::move(message);
        return;
    }
    m_assetPollError.clear();
    const bool firstPoll = !std::exchange(m_assetsPolled, true);
    if (changes->empty())
        return;
    m_context.assetsChanged();
    // The editor's own saves are no change: the database records them (addFile)
    const auto& database = projectDatabase(frame.assets);
    const auto scene = currentScene();
    const auto* entry = scene ? database.find(*scene) : nullptr;
    if (entry && std::ranges::contains(changes->changed, assets::SourceFile{ .root = entry->root, .path = entry->path }))
    {
        // The first poll compares with the scan before Engine::start loaded the scene; onStartup read the file after it
        if (firstPoll)
            m_document.fileUnknown();
        if (m_document.fileChanged(database.absolutePath(*entry)))
            log::warn("'{}' changed on disk; the editor keeps the scene as it was opened, and Save asks before it overwrites the change", entry->path);
    }
    const auto reloaded = frame.assets.reload(*changes);
    applyReloaded(frame, reloaded.resync, reloaded.reloaded);
}

void EditorShell::applyReloaded(FrameContext& frame, bool resync, std::span<const assets::AssetId> reloaded)
{
    if (resync)
    {
        // Static instances keep the mesh and material objects they read until their static set is read again
        for (auto* world : { m_context.editWorld(), playWorld() })
        {
            if (world)
                world->registry().invalidateStatic();
        }
    }
    if (reloaded.empty())
        return;
    reloadMaterialDocuments(frame, reloaded);
    reloadSkeletonDocuments(frame, reloaded);
    reloadUiDocuments(frame, reloaded);
}

void EditorShell::reloadMaterialDocuments(FrameContext& frame, std::span<const assets::AssetId> materials)
{
    const auto& database = projectDatabase(frame.assets);
    for (const auto material : materials)
    {
        auto* document = m_context.materials().find(material.value);
        if (!document)
            continue;
        if (document->dirty())
        {
            // The loaded material is the file's now: the edits go back on it
            if (auto applied = frame.assets.applyMaterialFile(material, document->file()); !applied)
                log::warn("'{}' changed on disk, and its unsaved edits cannot be applied again: {}", document->path(), describe(applied.error()));
            else
                log::warn("'{}' changed on disk; the Material panel keeps its unsaved edits, which Save writes over the change", document->path());
            continue;
        }
        const auto* entry = database.find(material);
        const auto text = entry ? core::readText(database.absolutePath(*entry)) : std::unexpected{ std::string{} };
        if (!text)
        {
            log::warn("'{}' changed on disk and cannot be read again; the Material panel shows it as it was", document->path());
            continue;
        }
        auto file = serialize::parseMaterial(*text);
        if (!file)
        {
            log::warn("'{}' changed on disk and does not parse ({}); the Material panel shows it as it was", document->path(), serialize::describe(file.error()));
            continue;
        }
        document->reload(std::move(*file));
    }
}

auto EditorShell::saveMaterials(FrameContext& frame) -> bool
{
    const auto& database = projectDatabase(frame.assets);
    bool saved = true;
    for (auto* document : m_context.materials().unsaved())
    {
        const auto* entry = database.find(assets::AssetId{ document->asset() });
        if (!entry)
        {
            log::warn("Cannot save '{}': the file is no longer in the project", document->path());
            saved = false;
            continue;
        }
        const auto text = serialize::writeMaterial(document->file());
        if (!text)
        {
            log::warn("Cannot save '{}': {}", document->path(), serialize::describe(text.error()));
            saved = false;
            continue;
        }
        // The database records the file as written, so the next poll does not reload what the material already shows
        if (auto written = saveAssetFile(frame.assets, *entry, *text); !written)
        {
            log::warn("Cannot save '{}': {}", document->path(), describe(written.error()));
            saved = false;
            continue;
        }
        document->markSaved();
    }
    return saved;
}

void EditorShell::revertMaterials(FrameContext& frame)
{
    for (const auto material : m_context.materials().revert())
    {
        const auto* document = m_context.materials().find(material);
        if (auto applied = frame.assets.applyMaterialFile(assets::AssetId{ material }, document->file()); !applied)
            log::warn("Cannot revert '{}': {}", document->path(), describe(applied.error()));
    }
}

void EditorShell::reloadSkeletonDocuments(FrameContext& frame, std::span<const assets::AssetId> skeletons)
{
    for (const auto id : skeletons)
    {
        auto* document = m_context.skeletons().find(id.value);
        if (!document)
            continue;
        const auto skeleton = frame.assets.request<assets::Skeleton>(id); // Published: its slot is ready or failed
        if (skeleton.state() != assets::AssetState::Ready)
        {
            if (document->markRemoved())
                log::warn("'{}' no longer has the skeleton {}: its unsaved socket edits are dropped", document->path(), document->key());
            continue;
        }
        document->setReadOnlyReason(skeletonReadOnlyReason(frame, *document));
        // Kept edits that match the disk now leave nothing unsaved
        if (!document->reload(skeleton->sockets) || !document->dirty())
            continue;
        // The new skeleton has the sockets on disk: the edits go back on it
        if (auto set = frame.assets.setSkeletonSockets(id, document->sockets()); !set)
            log::warn("'{}' changed on disk, and the unsaved socket edits of {} cannot be applied again: {}", document->sidecarName(), document->key(),
                describe(set.error()));
        else if (!document->editable())
            log::warn("'{}' changed on disk and is read-only now ({}): Save cannot write the unsaved socket edits of {}, so undo them or "
                      "choose Don't Save",
                document->sidecarName(), document->readOnlyReason(), document->key());
        else
            log::warn("'{}' changed on disk; the Skeleton panel keeps the unsaved socket edits of {}, which Save writes over the change",
                document->sidecarName(), document->key());
    }
}

auto EditorShell::saveSkeletons(FrameContext& frame) -> bool
{
    // One write per sidecar, with the sockets of each of its model's skeletons
    std::map<std::uint64_t, std::vector<SkeletonDocument*>> byModel;
    for (auto* document : m_context.skeletons().unsaved())
        byModel[document->model()].push_back(document);
    auto* project = frame.assets.projectStore();
    bool saved = true;
    for (const auto& [model, documents] : byModel)
    {
        const auto name = documents.front()->sidecarName();
        // Read again: the library may have recorded new parts in it since the skeleton was opened
        auto sidecar = frame.assets.modelSidecar(assets::AssetId{ model });
        const auto* entry = project ? project->database().find(assets::AssetId{ model }) : nullptr;
        if (!sidecar || !entry)
        {
            log::warn("Cannot save '{}': {}", name, sidecar ? std::string{ "the model is no longer in the project" } : describe(sidecar.error()));
            saved = false;
            continue;
        }
        if (!sidecar->keepReason.empty())
        {
            log::warn("Cannot save the sockets to '{}': {}", name, sidecar->keepReason);
            saved = false;
            continue;
        }
        for (const auto* document : documents)
            document->writeTo(sidecar->sidecar);
        // A copy: the write moves the database's entries
        const assets::AssetEntry file = *entry;
        if (auto written = project->writeSidecar(file, sidecar->sidecar); !written)
        {
            log::warn("Cannot save '{}': {}", name, assets::describe(written.error()));
            saved = false;
            continue;
        }
        for (auto* document : documents)
            document->markSaved();
    }
    return saved;
}

void EditorShell::revertSkeletons(FrameContext& frame)
{
    for (const auto skeleton : m_context.skeletons().revert())
    {
        const auto* document = m_context.skeletons().find(skeleton);
        if (auto set = frame.assets.setSkeletonSockets(assets::AssetId{ skeleton }, document->sockets()); !set)
            log::warn("Cannot revert the sockets of '{}' {}: {}", document->path(), document->key(), describe(set.error()));
    }
}

auto EditorShell::openUiDocument(std::uint64_t asset, FrameContext& frame) -> bool
{
    auto& documents = m_context.uiDocuments();
    if (!documents.find(asset))
    {
        const log::SubjectScope subject{ log::Subject::asset(asset) };
        const auto& database = projectDatabase(frame.assets);
        const auto* entry = database.find(assets::AssetId{ asset });
        if (!entry || entry->type != serialize::UiDocument::assetType)
        {
            log::warn("Cannot open the UI document {}: the project has no such file", assets::AssetId{ asset });
            return false;
        }
        const auto text = core::readText(database.absolutePath(*entry));
        if (!text)
        {
            log::warn("Cannot open '{}': the file cannot be read", entry->path);
            return false;
        }
        // Against the game's types, which its controls may be of
        const auto parsed = serialize::parseUiDocument(*text, frame.types);
        if (!parsed)
        {
            log::warn("Cannot open '{}': {}", entry->path, serialize::describe(parsed.error()));
            return false;
        }
        if (auto opened = documents.open(asset, entry->path, *parsed, frame.types); !opened)
        {
            log::warn("Cannot open '{}': {}", entry->path, describe(opened.error()));
            return false;
        }
    }
    m_context.showUiDocument(asset);
    return true;
}

void EditorShell::publishUiDocuments(FrameContext& frame)
{
    for (auto* document : m_context.uiDocuments().all())
    {
        if (!document->unpublished())
            continue;
        // Said once per change, not every frame: the canvases keep showing the tree as last published
        document->markPublished();
        auto captured = document->capture(frame.types);
        if (!captured)
        {
            log::warn("Cannot show the edits of '{}': {}", document->path(), describe(captured.error()));
            continue;
        }
        (void)frame.assets.fill<serialize::UiDocument>(assets::AssetId{ document->asset() }, std::move(*captured));
    }
}

void EditorShell::reloadUiDocuments(FrameContext& frame, std::span<const assets::AssetId> documents)
{
    for (const auto asset : documents)
    {
        auto* document = m_context.uiDocuments().find(asset.value);
        if (!document)
            continue;
        if (document->dirty(frame.types))
        {
            // The slot holds the file's document now: the edits go back over it
            document->markChanged();
            log::warn("'{}' changed on disk; the UI Document panel keeps its unsaved edits, which Save writes over the change", document->path());
            continue;
        }
        const auto reloaded = frame.assets.load<serialize::UiDocument>(asset);
        if (reloaded.state() != assets::AssetState::Ready || !reloaded.get())
        {
            log::warn("'{}' changed on disk and cannot be read again; the UI Document panel shows it as it was", document->path());
            continue;
        }
        if (auto done = document->reload(*reloaded.get(), frame.types); !done)
            log::warn("'{}' changed on disk and cannot be shown ({}); the UI Document panel shows it as it was", document->path(), describe(done.error()));
    }
    pruneControlSelection();
}

auto EditorShell::saveUiDocuments(FrameContext& frame) -> bool
{
    const auto& database = projectDatabase(frame.assets);
    bool saved = true;
    for (auto* document : m_context.uiDocuments().unsaved(frame.types))
    {
        const auto* entry = database.find(assets::AssetId{ document->asset() });
        if (!entry)
        {
            log::warn("Cannot save '{}': the file is no longer in the project", document->path());
            saved = false;
            continue;
        }
        auto text = document->text(frame.types);
        if (!text)
        {
            log::warn("Cannot save '{}': {}", document->path(), describe(text.error()));
            saved = false;
            continue;
        }
        // The database records the file as written, so the next poll does not reload what the canvases already show
        if (auto written = saveAssetFile(frame.assets, *entry, *text); !written)
        {
            log::warn("Cannot save '{}': {}", document->path(), describe(written.error()));
            saved = false;
            continue;
        }
        document->markSaved(std::move(*text));
    }
    return saved;
}

void EditorShell::revertUiDocuments(FrameContext& frame)
{
    if (auto reverted = m_context.uiDocuments().revert(frame.types); !reverted)
        log::warn("Cannot revert the UI documents: {}", describe(reverted.error()));
    pruneControlSelection();
}

void EditorShell::pruneControlSelection()
{
    auto& selection = m_context.controlSelection();
    if (const auto* document = m_context.uiDocuments().find(selection.document()))
        selection.prune(document->tree());
}

void EditorShell::save(FrameContext& frame)
{
    // Every file is tried, so one that fails doesn't keep the others unsaved
    const bool materials = saveMaterials(frame);
    const bool skeletons = saveSkeletons(frame);
    const bool documents = saveUiDocuments(frame);
    if (!materials || !skeletons || !documents)
    {
        m_document.saveFailed(); // Nothing is discarded: the pending action is dropped
        return;
    }
    if (m_document.save(currentSceneFile(projectDatabase(frame.assets))))
        writeScene(frame);
}

void EditorShell::overwrite(FrameContext& frame)
{
    if (m_document.overwrite(currentSceneFile(projectDatabase(frame.assets))))
        writeScene(frame);
}

void EditorShell::discardChanges(FrameContext& frame)
{
    revertMaterials(frame);   // The loaded materials show their files again
    revertSkeletons(frame);   // And the loaded skeletons their sockets
    revertUiDocuments(frame); // And the canvases their documents, once published
    m_document.discard();
}

void EditorShell::writeScene(FrameContext& frame)
{
    const auto scene = currentScene();
    const auto* entry = scene ? projectDatabase(frame.assets).find(*scene) : nullptr;
    assert(entry && "SceneDocument asks to write only a scene that has a file");
    const auto text = sceneText(m_context.editWorld()->registry(), frame.types, scene->value);
    // The database records the file as written, so the next poll does not take the save for a change
    const auto written = text ? saveAssetFile(frame.assets, *entry, *text) : std::unexpected{ text.error() };
    if (!written)
    {
        log::warn("Cannot save the scene: {}", describe(written.error()));
        m_document.saveFailed();
        return;
    }
    m_document.saved(fileVersion(*text));
    rememberScene(projectDatabase(frame.assets));
}

auto EditorShell::saveAs(FrameContext& frame, std::string_view typed) -> std::expected<void, Error>
{
    const auto path = sceneFilePath(typed);
    if (!path)
        return std::unexpected{ path.error() };
    const auto& database = projectDatabase(frame.assets);
    const auto file = database.roots().front().path / std::filesystem::path{ std::u8string{ path->begin(), path->end() } };
    std::error_code error;
    if (std::filesystem::exists(file, error))
        return makeError(ErrorCode::FileExists, std::format("'{}' exists already", *path));
    std::filesystem::create_directories(file.parent_path(), error);
    if (error)
        return makeError(ErrorCode::FileFailed, std::format("cannot create the folder of '{}': {}", *path, error.message()));
    const auto id = assets::AssetId::generate();
    const auto text = sceneText(m_context.editWorld()->registry(), frame.types, id.value);
    if (!text)
        return std::unexpected{ text.error() };
    const auto created = createAssetFile(frame.assets, *path, *text);
    if (!created)
        return std::unexpected{ created.error() };
    m_document.savedAs(created->value, fileVersion(*text));
    rememberScene(database);
    return {};
}

auto EditorShell::sceneFileName() const -> std::string
{
    const auto scene = currentScene();
    const auto* entry = scene && m_engine ? projectDatabase(m_engine->assets()).find(*scene) : nullptr;
    return entry ? std::filesystem::path{ entry->path }.filename().string() : std::string{ "Untitled" };
}

auto EditorShell::sceneName() const -> std::string
{
    return std::format("{}{}", sceneFileName(), m_document.unsaved() ? "*" : "");
}

void EditorShell::updateTitle()
{
    auto title = std::format("{} - Aegis Editor", sceneName());
    if (title == m_title || !m_engine)
        return;
    m_title = std::move(title);
    m_engine->setTitle(m_title);
}

void EditorShell::drawFileMenu(FrameContext& frame)
{
    if (!ImGui::BeginMenu("File"))
        return;
    m_actions.menuItem("file.new", frame);
    m_actions.menuItem("file.open", frame);
    drawOpenRecentMenu(frame);
    ImGui::Separator();
    m_actions.menuItem("file.save", frame);
    m_actions.menuItem("file.saveAs", frame);
    ImGui::EndMenu();
}

void EditorShell::drawOpenRecentMenu(FrameContext& frame)
{
    const auto recent = recentScenes(projectDatabase(frame.assets));
    if (!ImGui::BeginMenu("Open Recent", !recent.empty()))
        return;
    const auto current = currentScene();
    std::optional<assets::AssetId> chosen;
    for (const auto& [path, scene] : recent)
    {
        if (ImGui::MenuItem(path.c_str(), nullptr, current == scene))
            chosen = scene;
    }
    ImGui::EndMenu();
    if (chosen)
        m_document.request({ .kind = SceneAction::Kind::Open, .scene = chosen->value });
}

auto EditorShell::recentScenes(const assets::AssetDatabase& database) -> std::vector<RecentScene>
{
    if (m_recent.prune([&database](std::string_view path) { return findProjectScene(database, path).has_value(); }))
        saveRecentScenes();
    std::vector<RecentScene> scenes;
    scenes.reserve(m_recent.paths.size());
    for (const auto& path : m_recent.paths)
    {
        if (const auto scene = findProjectScene(database, path))
            scenes.push_back({ .path = path, .scene = *scene });
    }
    return scenes;
}

void EditorShell::rememberScene(const assets::AssetDatabase& database)
{
    const auto scene = currentScene();
    const auto* entry = scene ? database.find(*scene) : nullptr;
    if (!entry || database.roots()[entry->root].readOnly)
        return;
    m_recent.add(entry->path);
    saveRecentScenes();
}

void EditorShell::saveRecentScenes()
{
    if (m_recentFile.empty())
        return;
    if (const auto saved = aegis::editor::saveRecentScenes(m_recent, m_recentFile); !saved)
        log::warn("The recent scenes are not saved: {}", describe(saved.error()));
}

void EditorShell::openPalette(FrameContext& frame, std::string_view query)
{
    // The palette's field needs the keyboard the game has
    if (m_viewport.givesInputToGame())
    {
        m_viewport.releaseInput();
        frame.engine.restoreCursor();
    }
    m_palette.open(query);
}

void EditorShell::drawSaveAsPopup(FrameContext& frame)
{
    if (m_document.waiting() == SceneDocument::Wait::SaveAs && !ImGui::IsPopupOpen("Save Scene As"))
    {
        const auto scene = currentScene();
        const auto* entry = scene ? projectDatabase(frame.assets).find(*scene) : nullptr;
        m_saveAsPath = entry ? entry->path : "scenes/untitled.scene";
        m_fileError.clear();
        ImGui::OpenPopup("Save Scene As");
    }
    if (!ImGui::BeginPopupModal("Save Scene As", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        return;
    ImGui::TextUnformatted("A path in the project's content folder:");
    if (ImGui::IsWindowAppearing())
        ImGui::SetKeyboardFocusHere();
    ImGui::SetNextItemWidth(360.0f * theme::scale());
    const bool entered = ImGui::InputText("##path", &m_saveAsPath, ImGuiInputTextFlags_EnterReturnsTrue);
    if (!m_fileError.empty())
        ImGui::TextColored(theme::error, "%s", m_fileError.c_str());
    bool done = false;
    if (ImGui::Button("Save") || entered)
    {
        if (auto saved = saveAs(frame, m_saveAsPath); saved)
            done = true;
        else
            m_fileError = describe(saved.error());
    }
    ImGui::SameLine();
    const bool cancelled = ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape);
    if (cancelled)
        m_document.cancel(); // A prompt's Save that went through Save As drops its action
    if (done || cancelled)
        ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
}

void EditorShell::drawUnsavedPrompt(FrameContext& frame)
{
    if (m_document.waiting() == SceneDocument::Wait::Prompt && !ImGui::IsPopupOpen("Unsaved Changes"))
        ImGui::OpenPopup("Unsaved Changes");
    if (!ImGui::BeginPopupModal("Unsaved Changes", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        return;
    // The files Save writes besides the scene: the material files, the skeletons' sidecars, then the UI documents
    std::string files;
    for (const auto* document : m_context.materials().unsaved())
        files += std::format("{}{}", files.empty() ? "" : ", ", document->fileName());
    std::set<std::uint64_t> models; // A sidecar once, whichever of its skeletons changed
    for (const auto* document : m_context.skeletons().unsaved())
    {
        if (models.insert(document->model()).second)
            files += std::format("{}{}", files.empty() ? "" : ", ", document->sidecarName());
    }
    for (const auto* document : m_context.uiDocuments().unsaved(frame.types))
        files += std::format("{}{}", files.empty() ? "" : ", ", document->fileName());
    if (files.empty())
        ImGui::TextUnformatted("The scene has unsaved changes. Save them first?");
    else
        ImGui::Text("Unsaved changes in %s%s. Save them first?", m_context.sceneUnsaved() ? "the scene, " : "", files.c_str());
    ImGui::Spacing();
    if (ImGui::Button("Save"))
    {
        ImGui::CloseCurrentPopup();
        save(frame); // Its action runs once saved, maybe through Save As; a failed save drops it
    }
    ImGui::SameLine();
    if (ImGui::Button("Don't Save"))
    {
        ImGui::CloseCurrentPopup();
        discardChanges(frame);
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape))
    {
        ImGui::CloseCurrentPopup();
        m_document.cancel();
    }
    ImGui::EndPopup();
}

void EditorShell::drawFileChangedPrompt(FrameContext& frame)
{
    if (m_document.waiting() == SceneDocument::Wait::FileChanged && !ImGui::IsPopupOpen("Scene Changed on Disk"))
    {
        m_fileError.clear();
        ImGui::OpenPopup("Scene Changed on Disk");
    }
    if (!ImGui::BeginPopupModal("Scene Changed on Disk", nullptr, ImGuiWindowFlags_AlwaysAutoResize))
        return;
    ImGui::TextUnformatted(fileChangedText(sceneFileName(), m_context.sceneUnsaved()).c_str());
    if (!m_fileError.empty())
        ImGui::TextColored(theme::error, "%s", m_fileError.c_str());
    ImGui::Spacing();
    if (ImGui::Button("Overwrite"))
    {
        ImGui::CloseCurrentPopup();
        overwrite(frame);
    }
    ImGui::SameLine();
    if (ImGui::Button("Reload"))
    {
        if (auto reloading = m_document.reload(currentSceneFile(projectDatabase(frame.assets)), frame.types); reloading)
            ImGui::CloseCurrentPopup(); // The scene opens once the panels are drawn
        else
            m_fileError = describe(reloading.error());
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel") || ImGui::IsKeyPressed(ImGuiKey_Escape))
    {
        ImGui::CloseCurrentPopup();
        m_document.cancel();
    }
    ImGui::EndPopup();
}

void EditorShell::updateWorlds(FrameContext& frame)
{
    auto* play = playWorld();
    if (!play)
    {
        frame.update(frame.world, world::UpdateMode::Edit); // Moved entities update and particle emitters preview; nothing else plays
        return;
    }
    // Paused, edits still show (as in the edit world), but nothing plays.
    frame.update(*play, m_play.shouldUpdate() ? world::UpdateMode::Play : world::UpdateMode::Edit);
    frame.render(*play);
}

auto EditorShell::playWorld() const -> world::World*
{
    return m_context.playing() ? m_context.world() : nullptr;
}

void EditorShell::togglePause()
{
    if (m_play.state() == PlaySession::State::Paused)
        m_play.play();
    else
        m_play.pause();
}

void EditorShell::stepPlay()
{
    m_play.step();
}

void EditorShell::startPlay(FrameContext& frame)
{
    assert(!m_drawing && "Play creates a world while the panels draw: make its action deferred");
    assert(m_play.active() == m_context.playing() && "The play session runs exactly while the context shows a play world");
    if (m_context.playing())
        return;
    // The game's code runs in this process from here on: a crash must not take the scene's unsaved changes with it
    autosave(frame);
    frame.engine.beginPlay(); // Before the world is set up: the game's setup may read the game state
    auto& play = frame.engine.createWorld();
    if (auto copied = copyWorld(frame.world.registry(), play.registry(), frame.types, resolveAssets(frame.assets)); !copied)
    {
        log::warn("Cannot play: {}", describe(copied.error()));
        frame.engine.destroyWorld(play);
        return;
    }
    // So a script can start the scene again: from its file, as last saved
    if (auto* changes = play.registry().context<scripting::SceneChanges>())
        changes->setScene(play, currentScene());
    m_context.undoStack().seal();
    m_context.enterPlay(play);
    m_play.play();
    m_hooks.playStarted();
    assert(m_play.active() == m_context.playing() && "The play session runs exactly while the context shows a play world");
}

void EditorShell::stopPlay(FrameContext& frame)
{
    assert(!m_drawing && "Stop destroys a world while the panels draw: make its action deferred");
    assert(m_play.active() == m_context.playing() && "The play session runs exactly while the context shows a play world");
    auto* play = playWorld();
    if (!play)
        return;
    m_context.exitPlay();
    frame.engine.destroyWorld(*play);
    m_play.stop();
    frame.engine.restoreCursor(); // The game may have hidden it
    m_hooks.playStopped();
    assert(m_play.active() == m_context.playing() && "The play session runs exactly while the context shows a play world");
}

auto EditorShell::requestEditUi(FrameContext& frame) -> bool
{
    const auto id = frame.assets.find(m_editUi);
    const auto* entry = id ? projectDatabase(frame.assets).find(*id) : nullptr;
    if (!entry || entry->type != serialize::UiDocument::assetType)
    {
        log::error("Editor UI check failed: '{}' is not a UI document of the project", m_editUi);
        m_editUiFailed = true;
        return false;
    }
    m_editUiAsset = id->value;
    m_context.requestOpenUiDocument(id->value);
    return true;
}

auto EditorShell::requestEditSkeleton(FrameContext& frame) -> bool
{
    const auto* entry = projectDatabase(frame.assets).find(assets::AssetId{ *m_editSkeleton });
    if (!entry || entry->type != assets::Skeleton::assetType)
    {
        log::error("Editor skeleton check failed: {} is not a skeleton of the project", assets::AssetId{ *m_editSkeleton });
        return false;
    }
    m_context.requestOpenSkeleton(*m_editSkeleton);
    return true;
}

auto EditorShell::uiModeCanvasLaidOut() const -> bool
{
    const auto entity = m_viewport.uiModeCanvas(m_context);
    if (!entity)
        return false;
    const auto* tree = m_context.editWorld()->registry().get<UiCanvas>(entity).tree();
    return tree && tree->root().rect().size.x > 0.0f && tree->root().rect().size.y > 0.0f;
}

void EditorShell::selectByName(std::string_view name)
{
    auto& registry = m_context.world()->registry();
    // The view runs from the newest entity to the oldest, so its last match is the first one created
    std::optional<StableId> found;
    for (const auto handle : registry.view<StableId>())
    {
        const world::Entity entity{ handle };
        if (registry.has<Name>(entity) && registry.get<Name>(entity).name == name)
            found = registry.get<StableId>(entity);
    }
    if (found)
        m_context.selection().select(*found);
    else
        log::warn("--editor-select: no entity is called '{}'", name);
}

void EditorShell::savePreferencesIfChanged()
{
    auto& preferences = m_context.preferences();
    if (m_preferencesFile.empty() || preferences == m_savedPreferences)
        return;
    preferences.clamp();
    m_savedPreferences = preferences; // Also after a failure: it is reported once, not every frame
    if (const auto saved = savePreferences(preferences, m_preferencesFile); !saved)
        log::warn("The editor preferences are not saved: {}", describe(saved.error()));
}

void EditorShell::autosave(FrameContext& frame)
{
    if (auto written = m_document.autosave(frame.types, std::chrono::steady_clock::now()); !written)
        log::warn("The scene is not autosaved: {}", describe(written.error()));
}

void EditorShell::offerRecovery(const assets::AssetDatabase& database)
{
    m_document.offerRecovery(currentSceneFile(database));
}

void EditorShell::drawRecoveryBar()
{
    const auto* zone = std::chrono::current_zone();
    const auto local = zone->to_local(std::chrono::clock_cast<std::chrono::system_clock>(m_document.recovery()->written));
    const auto today = std::chrono::floor<std::chrono::days>(zone->to_local(std::chrono::system_clock::now()));
    const auto label = recoveryLabel(sceneFileName(), std::chrono::floor<std::chrono::seconds>(local), today);
    ImGui::AlignTextToFramePadding();
    ImGui::TextColored(theme::warning, "%s", theme::icons::recovery);
    ImGui::SameLine();
    ImGui::TextUnformatted(label.c_str());
    ImGui::SameLine();
    {
        const theme::AccentFillScope fill;
        if (ImGui::Button("Restore"))
            m_document.restoreRecovery(); // Runs once the panels are drawn (runSceneActions)
    }
    ImGui::SetItemTooltip("Open the autosaved changes as the scene, unsaved");
    ImGui::SameLine();
    if (ImGui::Button("Discard"))
        m_document.discardRecovery();
    ImGui::SetItemTooltip("Delete the autosave");
}

void EditorShell::restoreAutosave(const std::filesystem::path& file, FrameContext& frame)
{
    assert(!m_drawing && "Restore replaces the world while the panels draw: run it from runSceneActions");
    const auto text = readAutosave(file);
    if (!text)
    {
        log::warn("Cannot restore the autosave: {}", describe(text.error()));
        return;
    }
    const auto scene = serialize::parseScene(*text, frame.types);
    if (!scene)
    {
        log::warn("Cannot restore the autosave '{}': {}", file.string(), serialize::describe(scene.error()));
        return;
    }
    stopPlay(frame);
    frame.engine.newScene();
    if (auto created = serialize::instantiate(frame.world.registry(), frame.types, *scene, resolveAssets(frame.assets)); !created)
    {
        // Nothing was created: the scene as its file has it again (runSceneActions reopens it), and the bar with it
        log::warn("Cannot restore the autosave '{}': {}", file.string(), serialize::describe(created.error()));
        m_document.restoreFailed();
        return;
    }
    m_document.restored();
}

void EditorShell::drawStatusBar(FrameContext& frame)
{
    const ImGuiViewport* viewport = ImGui::GetMainViewport();
    const float height = theme::statusBarHeight();
    ImGui::SetNextWindowPos(ImVec2{ viewport->Pos.x, viewport->Pos.y + viewport->Size.y - height });
    ImGui::SetNextWindowSize(ImVec2{ viewport->Size.x, height });
    const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar;
    // A frame's row centered in the bar: the inset above and below it
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{ 8.0f * theme::scale(), (height - ImGui::GetFrameHeight()) * 0.5f });
    ImGui::PushStyleColor(ImGuiCol_WindowBg, theme::bgDeep);
    const bool visible = ImGui::Begin(statusBarWindow, nullptr, flags);
    ImGui::PopStyleColor();
    ImGui::PopStyleVar();
    if (visible)
    {
        ImGui::AlignTextToFramePadding(); // Its text and buttons centered in the bar, as in the menu bar
        drawPanelButtons();
        // A slim line apart from the selection
        const float gap = ImGui::GetStyle().ItemSpacing.x;
        ImGui::SameLine(0.0f, gap);
        const ImVec2 line = ImGui::GetCursorScreenPos();
        drawBarLine(ImGui::GetWindowDrawList(), line.x, line.y + ImGui::GetCurrentWindow()->DC.CurrLineTextBaseOffset);
        ImGui::Dummy(ImVec2{ std::max(1.0f, std::round(theme::scale())), ImGui::GetTextLineHeight() });
        ImGui::SameLine(0.0f, gap);
        ImGui::TextUnformatted(selectionLabel().c_str());
        ImGui::SameLine();
        const float left = ImGui::GetCursorPosX();

        // The key hints centered between the selection and the loading indicator left of the timings, which keep their
        // place as the numbers change
        const float right = ImGui::GetWindowPos().x + ImGui::GetWindowWidth() - ImGui::GetStyle().WindowPadding.x;
        const float timings = m_showTimings ? drawTimings(right) : right;
        const float loading = drawLoading(frame.assets, timings, m_showTimings);
        drawKeyHints(keyHints(), left, loading - ImGui::GetWindowPos().x);
    }
    ImGui::End();
}

void EditorShell::recordFrameTimes(const FrameContext& frame)
{
    // The last frame's: the profiler records "Frame Time" as a frame ends, after the shell's frame
    const auto& profiler = Profiler::instance();
    if (!profiler.times().contains("Frame Time"))
        return; // No frame has ended yet
    const double frameMs = profiler.lastTime("Frame Time");
    const double cpuMs = std::max(frameMs - profiler.lastTime("Frame Wait"), 0.0);
    m_passTimes.clear();
    for (const auto& timing : frame.frameGraph.timings())
        m_passTimes.push_back({ .name = timing.name, .gpuMs = timing.gpuMs });
    m_context.frameTimes().add(frameMs, cpuMs, m_passTimes);
}

auto EditorShell::drawTimings(float right) -> float
{
    // Rolling averages: the frame's time, the part of it the renderer did not wait for the GPU and the display (the
    // CPU's work), and the frame graph's passes on the GPU
    const auto& times = m_context.frameTimes();
    const double frameMs = times.average(FrameTime::Frame);
    const double fps = frameMs > 0.0 ? 1000.0 / frameMs : 0.0;
    const std::array slots{
        TimingSlot{ .label = "", .number = std::format("{:.0f}", fps), .unit = " fps", .widest = "000" },
        TimingSlot{ .label = "CPU ", .number = std::format("{:.2f}", times.average(FrameTime::Cpu)), .unit = " ms", .widest = "00.00" },
        TimingSlot{ .label = "GPU ", .number = std::format("{:.2f}", times.average(FrameTime::Gpu)), .unit = " ms", .widest = "00.00" },
    };

    // Right to left, each slot's label, number and unit together at its right end (the room kept for a wider number is
    // at its left), a slim line between two slots
    const TabularText tabular;
    const ImGuiStyle& style = ImGui::GetStyle();
    const float gap = style.ItemSpacing.x;
    const float lineWidth = std::max(1.0f, std::round(theme::scale()));
    const float fontSize = ImGui::GetFontSize();
    const float top = ImGui::GetCursorScreenPos().y + ImGui::GetCurrentWindow()->DC.CurrLineTextBaseOffset;
    const ImU32 muted = theme::packed(theme::textMuted);
    const ImU32 value = theme::packed(theme::textDim);
    ImDrawList* drawList = ImGui::GetWindowDrawList();
    float x = right;
    for (auto slot = slots.rbegin(); slot != slots.rend(); ++slot)
    {
        if (slot != slots.rbegin())
        {
            x -= gap + lineWidth;
            drawBarLine(drawList, x, top);
            x -= gap;
        }
        const float labelWidth = tabular.width(slot->label);
        const float unitWidth = tabular.width(slot->unit);
        const float numberWidth = tabular.width(slot->number);
        const float slotWidth = labelWidth + std::max(numberWidth, tabular.width(slot->widest)) + unitWidth;
        x -= slotWidth;
        tabular.draw(x + slotWidth - unitWidth - numberWidth - labelWidth, top, muted, slot->label);
        tabular.draw(x + slotWidth - unitWidth - numberWidth, top, value, slot->number);
        tabular.draw(x + slotWidth - unitWidth, top, muted, slot->unit);
    }
    if (ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(ImVec2{ x, top }, ImVec2{ right, top + fontSize }))
        ImGui::SetTooltip("Frame %.2f ms (%.0f fps)\nCPU: the frame less the time it waited for the GPU and the display\nGPU: the render graph's passes", frameMs, fps);
    return x;
}

void EditorShell::drawPanelButtons()
{
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{ 0.0f, 0.0f, 0.0f, 0.0f });
    const ImU32 text = ImGui::GetColorU32(ImGuiCol_Text);
    const ImGuiStyle& style = ImGui::GetStyle();
    const float near = std::round(style.ItemInnerSpacing.x * 0.5f);
    const float apart = style.ItemSpacing.x;
    bool first = true;
    for (const auto& panel : m_workspace.panels())
    {
        if (!panel->statusButton())
            continue;
        if (!std::exchange(first, false))
            ImGui::SameLine();
        // The icon and the name, then each count after its icon in its level's color
        const std::string name{ panel->name() };
        std::vector<LabelPart> parts{ { panel->icon(), text, 0.0f }, { name, text, near } };
        for (const auto& badge : panel->statusBadges(m_context))
        {
            const ImU32 color = theme::packed(badge.level == log::Level::Warn ? theme::warning : theme::error);
            parts.push_back({ badge.icon, color, apart });
            parts.push_back({ std::to_string(badge.count), color, near });
        }
        if (labelButton(name.c_str(), parts, m_workspace.drawers().isShown(name)))
            m_workspace.toggleDrawer(name);
        const auto action = m_actions.tooltip(panel->toggleAction());
        const auto more = panel->statusTooltip(m_context);
        const auto tooltip = more.empty() ? action : std::format("{}\n{}", action, more);
        ImGui::SetItemTooltip("%s", tooltip.c_str());
    }
    ImGui::PopStyleColor();
}

auto EditorShell::keyHints() const -> std::vector<KeyHint>
{
    // The viewport's own keys are no actions (they depend on its focus); the others come from the registry
    if (m_viewport.flying())
        return { { "W A S D", "move" }, { "Q", "down" }, { "E", "up" }, { "Wheel", "speed" } };
    if (m_viewport.hovered())
    {
        if (m_viewport.gameView())
            return { { "Click", "give the game the input" }, { m_actions.shortcut("play.release"), "take it back" } };
        if (m_viewport.uiMode())
            return { { "Click", "pick a control" }, { "Drag", "move or resize" }, { "Ctrl", "invert snap" }, { "Esc", "leave UI mode" }, { "RMB", "fly" }, { "Alt+LMB", "orbit" } };
        return { { "Q", "select" }, { "W", "move" }, { "E", "rotate" }, { "R", "scale" }, { m_actions.shortcut("edit.focus"), "focus" }, { "RMB", "fly" }, { "Alt+LMB", "orbit" }, { "MMB", "pan" } };
    }
    if (m_workspace.hovers(panels::scene))
        return { { m_actions.shortcut("edit.rename"), "rename" }, { "Drag", "reparent" }, { m_actions.shortcut("edit.duplicate"), "duplicate" }, { m_actions.shortcut("edit.delete"), "delete" } };
    if (m_workspace.hovers(panels::uiDocument))
        return { { m_actions.shortcut("edit.rename"), "rename" }, { "Drag", "reparent" }, { m_actions.shortcut("edit.duplicate"), "duplicate" }, { m_actions.shortcut("edit.delete"), "delete" } };
    return {};
}

void EditorShell::drawKeyHints(const std::vector<KeyHint>& hints, float left, float right)
{
    if (hints.empty())
        return;
    // Each key in the text color and what it does muted, the pairs apart by a wider gap
    const ImGuiStyle& style = ImGui::GetStyle();
    const float gap = style.ItemSpacing.x * 2.0f;
    float width = 0.0f;
    for (const auto& hint : hints)
        width += ImGui::CalcTextSize(hint.keys.c_str()).x + style.ItemSpacing.x + ImGui::CalcTextSize(hint.does.data(), hint.does.data() + hint.does.size()).x + gap;
    width -= gap;
    const float space = right - left - 2.0f * gap;
    if (width > space)
        return; // No room between the selection and the timing
    ImGui::SameLine(left + gap + (space - width) * 0.5f);
    for (const auto& hint : hints)
    {
        if (&hint != &hints.front())
            ImGui::SameLine(0.0f, gap);
        ImGui::TextUnformatted(hint.keys.c_str());
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Text, theme::textMuted);
        ImGui::TextUnformatted(hint.does.data(), hint.does.data() + hint.does.size());
        ImGui::PopStyleColor();
    }
}

auto EditorShell::selectionLabel() const -> std::string
{
    const auto entity = m_context.selectedEntity();
    if (!entity)
        return "No selection";
    auto& registry = m_context.world()->registry();
    std::string label = registry.has<Name>(entity) ? registry.get<Name>(entity).name : "Entity";
    if (const auto count = m_context.selection().ids().size(); count > 1)
        label += std::format(" and {} more", count - 1);
    return label;
}

void EditorShell::buildActions()
{
    const auto chord = [](Key key, bool ctrl = true, bool shift = false, bool alt = false) { return Chord{ .key = key, .ctrl = ctrl, .shift = shift, .alt = alt }; };
    // The entity actions act on the entities only while the inspector shows them: with controls inspected, Delete or
    // Duplicate would reach entities out of view
    const auto hasSelection = [this] { return m_context.inspected() == Inspected::Entities && static_cast<bool>(m_context.selectedEntity()); };
    // Delete, Duplicate and Rename act on the selected controls while the inspector shows them: one action per chord, so
    // neither the Hierarchy nor the UI Document panel takes the other's shortcuts
    const auto controlsInspected = [this] { return m_context.inspected() == Inspected::Controls; };
    const auto hasControls = [this, controlsInspected] { return controlsInspected() && !editableSelectedControls(m_context).empty(); };

    m_actions.add({ .id = "file.new",
        .label = "New",
        .icon = theme::icons::newScene,
        .chord = chord(Key::N),
        .deferred = true,
        .whileTyping = true,
        .run = [this](FrameContext&) { m_document.request({ .kind = SceneAction::Kind::New }); } });
    // The command palette's scenes
    m_actions.add({ .id = "file.open", .label = "Open...", .icon = theme::icons::openScene, .chord = chord(Key::O), .whileTyping = true, .run = [this](FrameContext& frame) { openPalette(frame, ":"); } });
    m_actions.add({ .id = "file.save", .label = "Save", .icon = theme::icons::save, .chord = chord(Key::S), .whileTyping = true, .run = [this](FrameContext& frame) { save(frame); } });
    m_actions.add({ .id = "file.saveAs", .label = "Save As...", .icon = theme::icons::saveAs, .chord = chord(Key::S, true, true), .whileTyping = true, .run = [this](FrameContext&) { m_document.requestSaveAs(); } });

    m_actions.add({ .id = "edit.undo",
        .label = "Undo",
        .icon = theme::icons::undo,
        .chord = chord(Key::Z),
        .repeats = true,
        .enabled = [this] { return m_context.undoStack().canUndo(); },
        .run = [this](FrameContext&) { undoEdit(m_context); } });
    m_actions.add({ .id = "edit.redo",
        .label = "Redo",
        .icon = theme::icons::redo,
        .chord = chord(Key::Y),
        .alternate = chord(Key::Z, true, true),
        .repeats = true,
        .enabled = [this] { return m_context.undoStack().canRedo(); },
        .run = [this](FrameContext&) { redoEdit(m_context); } });
    // The system clipboard holds copied entities as subtrees text, so they paste into another scene or editor
    m_actions.add({ .id = "edit.copy",
        .label = "Copy",
        .icon = theme::icons::copy,
        .chord = chord(Key::C),
        .enabled = hasSelection,
        .run = [this](FrameContext&) {
            if (const auto text = editSelection(m_context, "copy", copySelected); !text.empty())
                ImGui::SetClipboardText(text.c_str());
        } });
    m_actions.add({ .id = "edit.cut",
        .label = "Cut",
        .icon = theme::icons::cut,
        .chord = chord(Key::X),
        .enabled = hasSelection,
        .run = [this](FrameContext&) {
            if (const auto text = editSelection(m_context, "cut", cutSelected); !text.empty())
                ImGui::SetClipboardText(text.c_str());
        } });
    m_actions.add({ .id = "edit.paste",
        .label = "Paste",
        .icon = theme::icons::paste,
        .chord = chord(Key::V),
        .enabled = [this] { return clipboardHoldsSubtrees(); },
        .run = [this](FrameContext&) {
            const char* text = ImGui::GetClipboardText();
            editSelection(m_context, "paste", [text](EditorContext& editor) { return pasteText(editor, text ? text : ""); }); } });
    m_actions.add({ .id = "edit.duplicate",
        .label = "Duplicate",
        .icon = theme::icons::duplicate,
        .chord = chord(Key::D),
        .enabled = [hasSelection, hasControls] { return hasSelection() || hasControls(); },
        .run = [this, controlsInspected](FrameContext&) {
            if (controlsInspected())
                duplicateSelectedControls(m_context);
            else
                editSelection(m_context, "duplicate", duplicateSelected); } });
    m_actions.add({ .id = "edit.delete",
        .label = "Delete",
        .icon = theme::icons::destroy,
        .chord = chord(Key::Delete, false),
        .enabled = [hasSelection, hasControls] { return hasSelection() || hasControls(); },
        .run = [this, controlsInspected](FrameContext&) {
            if (controlsInspected())
                deleteSelectedControls(m_context);
            else
                editSelection(m_context, "delete", destroySelected); } });
    m_actions.add({ .id = "edit.unpack",
        .label = "Unpack",
        .icon = theme::icons::unpack,
        .enabled = [this] { return m_context.inspected() == Inspected::Entities && canUnpackSelected(m_context); },
        .run = [this](FrameContext&) { editSelection(m_context, "unpack", unpackSelected); } });
    m_actions.add({ .id = "edit.preferences", .label = "Preferences...", .icon = theme::icons::preferences, .run = [this](FrameContext&) { m_workspace.open(panels::preferences); } });
    m_actions.add({ .id = "edit.rename",
        .label = "Rename",
        .icon = theme::icons::rename,
        .chord = chord(Key::F2, false),
        .enabled = [this, hasSelection, controlsInspected] { return hasSelection() || (controlsInspected() && m_context.controlSelection().controls().size() == 1); },
        .run = [this, controlsInspected](FrameContext&) { controlsInspected() ? m_context.requestControlRename() : m_context.requestRename(); } });
    m_actions.add({ .id = "edit.focus",
        .label = "Focus",
        .icon = theme::icons::focus,
        .chord = chord(Key::F, false),
        .enabled = hasSelection,
        .run = [this](FrameContext&) { m_context.requestFocus(); } });

    // The drawer panels' toggle actions, each named after its panel
    const std::array<std::pair<std::string_view, Chord>, 2> drawerChords{ { { "view.content", chord(Key::Space) }, { "view.console", chord(Key::Space, true, true) } } };
    for (const auto& panel : m_workspace.panels())
    {
        const auto id = panel->toggleAction();
        if (id.empty())
            continue;
        const auto bound = std::ranges::find(drawerChords, id, &std::pair<std::string_view, Chord>::first);
        m_actions.add({ .id = std::string{ id },
            .label = std::string{ panel->name() },
            .icon = panel->icon(),
            .chord = bound != drawerChords.end() ? std::optional{ bound->second } : std::nullopt,
            .whileTyping = true,
            .run = [this, name = std::string{ panel->name() }](FrameContext&) { m_workspace.toggleDrawer(name); } });
    }
    m_actions.add({ .id = "view.palette", .label = "Command Palette...", .icon = theme::icons::palette, .chord = chord(Key::K), .whileTyping = true, .run = [this](FrameContext& frame) { openPalette(frame); } });
    m_actions.add({ .id = "view.foldColumn", .label = "Fold Side Column", .icon = theme::icons::foldColumn, .chord = chord(Key::B), .whileTyping = true, .run = [this](FrameContext&) { m_workspace.toggleFold(); } });
    m_actions.add({ .id = "view.fullViewport", .label = "Full Viewport", .icon = theme::icons::fullViewport, .chord = chord(Key::F11, false), .whileTyping = true, .run = [this](FrameContext&) { m_workspace.toggleFullViewport(); } });

    m_actions.add({ .id = "help.shortcuts", .label = "Keyboard Shortcuts", .icon = theme::icons::shortcuts, .run = [this](FrameContext&) { m_workspace.open(panels::shortcuts); } });
    m_actions.add({ .id = "help.about", .label = "About", .icon = theme::icons::about, .run = [this](FrameContext&) { m_workspace.open(panels::about); } });

    m_actions.add({ .id = "play.toggle",
        .label = "Play",
        .icon = theme::icons::play,
        .chord = chord(Key::P),
        .deferred = true,
        .whileTyping = true,
        .run = [this](FrameContext& frame) {
            if (playing())
            {
                stopPlay(frame);
                return;
            }
            // An edit still being dragged ends here, so the autosave on entering play holds it
            m_viewport.endGizmoDrag(m_context);
            startPlay(frame); } });
    m_actions.add({ .id = "play.pause",
        .label = "Pause",
        .icon = theme::icons::pause,
        .chord = chord(Key::P, true, true),
        .whileTyping = true,
        .enabled = [this] { return playing(); },
        .run = [this](FrameContext&) { togglePause(); } });
    m_actions.add({ .id = "play.step",
        .label = "Step",
        .icon = theme::icons::step,
        .chord = chord(Key::P, true, false, true),
        .enabled = [this] { return playState() == PlaySession::State::Paused; },
        .run = [this](FrameContext&) { stepPlay(); } });
    m_actions.add({ .id = "play.release",
        .label = "Release Input",
        .icon = theme::icons::releaseInput,
        .chord = chord(Key::F1, false, true),
        .whileTyping = true,
        .enabled = [this] { return playing(); },
        .run = [this](FrameContext& frame) {
            m_viewport.releaseInput();
            frame.engine.restoreCursor(); } });
}

void EditorShell::updateStyle()
{
    const float contentScale = m_engine->contentScale();
    const float uiScale = m_context.preferences().uiScale;
    if (contentScale == m_contentScale && uiScale == m_uiScale)
        return;
    m_contentScale = contentScale;
    m_uiScale = uiScale;
    theme::applyStyle(contentScale, uiScale);
}

void EditorShell::drawFullViewportBar(FrameContext& frame)
{
    drawPlayButtons(frame);
    ImGui::SameLine(0.0f, ImGui::GetStyle().ItemSpacing.x * 2.0f);
    // The way back stays in sight: the button, and its shortcut next to it
    const auto shortcut = m_actions.shortcut("view.fullViewport");
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{ 0.0f, 0.0f, 0.0f, 0.0f });
    const bool leave = barButton(theme::icons::leaveFullViewport);
    ImGui::PopStyleColor();
    ImGui::SetItemTooltip("%s", std::format("Leave full viewport ({}, Esc)", shortcut).c_str());
    ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
    ImGui::TextDisabled("%s", shortcut.c_str());
    if (leave)
        runAction("view.fullViewport", frame);
}

void EditorShell::drawStyleEditor()
{
    if (m_demoWindow)
        ImGui::ShowDemoWindow(&m_demoWindow); // Every widget, for reference while building panels
    if (!m_styleEditor)
        return;
    if (ImGui::Begin("Style Editor", &m_styleEditor))
        ImGui::ShowStyleEditor();
    ImGui::End();
}

void EditorShell::drawMenuBar(FrameContext& frame)
{
    // The padding sets the bar's height and where its text sits; its menus and their popups keep the usual one
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, menuBarPadding());
    const bool open = ImGui::BeginMainMenuBar();
    ImGui::PopStyleVar();
    if (!open)
        return;

    drawFileMenu(frame);

    if (ImGui::BeginMenu("Edit"))
    {
        m_actions.menuItem("edit.undo", frame, editLabel("Undo", m_context.undoStack().nextUndo(), m_context.undoStack().nextUndoTitle()));
        m_actions.menuItem("edit.redo", frame, editLabel("Redo", m_context.undoStack().nextRedo(), m_context.undoStack().nextRedoTitle()));
        ImGui::Separator();
        m_actions.menuItem("edit.cut", frame);
        m_actions.menuItem("edit.copy", frame);
        m_actions.menuItem("edit.paste", frame);
        m_actions.menuItem("edit.duplicate", frame);
        m_actions.menuItem("edit.delete", frame);
        m_actions.menuItem("edit.rename", frame);
        m_actions.menuItem("edit.unpack", frame);
        ImGui::Separator();
        m_actions.menuItem("edit.preferences", frame);
        ImGui::EndMenu();
    }

    if (ImGui::BeginMenu("Entity"))
    {
        drawCreateMenu(m_context, frame);
        ImGui::Separator();
        m_actions.menuItem("edit.focus", frame);
        ImGui::EndMenu();
    }

    if (ImGui::BeginMenu("Play"))
    {
        const auto state = playState();
        m_actions.menuItem("play.toggle", frame, state == PlaySession::State::Stopped ? "Play" : "Stop");
        m_actions.menuItem("play.pause", frame, state == PlaySession::State::Paused ? "Resume" : "Pause");
        m_actions.menuItem("play.step", frame);
        ImGui::Separator();
        m_actions.menuItem("play.release", frame);
        ImGui::EndMenu();
    }

    if (ImGui::BeginMenu("View"))
    {
        for (const auto& panel : m_workspace.panels())
        {
            if (panel->menu() != Menu::View)
                continue;
            const std::string name{ panel->name() };
            if (panel->placement() == Placement::Drawer)
            {
                // Opens the drawer (its button and chord also close it)
                const auto chord = m_actions.shortcut(panel->toggleAction());
                if (ImGui::MenuItem(name.c_str(), chord.c_str(), m_workspace.drawers().isShown(name) || m_workspace.drawers().isPinned(name)))
                    m_workspace.showDrawer(name);
                continue;
            }
            if (ImGui::MenuItem(name.c_str(), nullptr, panel->isOpen()))
                panel->setOpen(!panel->isOpen());
        }
        ImGui::Separator();
        m_actions.menuItem("view.palette", frame);
        m_actions.menuItem("view.foldColumn", frame, {}, m_workspace.folded());
        m_actions.menuItem("view.fullViewport", frame, {}, m_workspace.fullViewport());
        if (ImGui::MenuItem("Reset Layout"))
            m_workspace.resetLayout();
        ImGui::EndMenu();
    }

    if (ImGui::BeginMenu("Debug"))
    {
        for (const auto& panel : m_workspace.panels())
        {
            if (panel->menu() != Menu::Debug)
                continue;
            // A drawer panel shows in the drawer (it closes as the drawer does), or comes to the front pinned (its tab
            // closes it); another is checked while open and toggles
            const std::string name{ panel->name() };
            if (panel->placement() == Placement::Drawer)
            {
                if (ImGui::MenuItem(name.c_str()))
                    m_workspace.showDrawer(name);
            }
            else if (ImGui::MenuItem(name.c_str(), nullptr, panel->isOpen()))
                panel->setOpen(!panel->isOpen());
        }
        ImGui::MenuItem("ImGui Demo", nullptr, &m_demoWindow);
        ImGui::MenuItem("Style Editor", nullptr, &m_styleEditor);
        ImGui::EndMenu();
    }

    if (ImGui::BeginMenu("Help"))
    {
        m_actions.menuItem("help.shortcuts", frame);
        ImGui::Separator();
        m_actions.menuItem("help.about", frame);
        ImGui::EndMenu();
    }

    drawPlayControls(frame);
    drawSceneName(frame);
    ImGui::EndMainMenuBar();
}

auto EditorShell::clipboardHoldsSubtrees() -> bool
{
    // Read again only when the clipboard changed: the menus ask every frame they are open
    if (!m_engine)
        return false;
    const char* text = ImGui::GetClipboardText();
    const std::string_view current = text ? text : "";
    if (current != m_clipboardText)
    {
        m_clipboardText = current;
        m_clipboardSubtrees = holdsSubtrees(m_engine->types(), current);
    }
    return m_clipboardSubtrees;
}

auto EditorShell::editLabel(std::string_view verb, std::span<const Edit> edits, std::string_view title) const -> std::string
{
    if (edits.empty())
        return std::string{ verb };
    return std::format("{} {}", verb, entryTitle(edits, title, m_context.world()->registry()));
}

void EditorShell::drawSceneName(FrameContext& frame)
{
    const auto name = sceneName();
    const auto& style = ImGui::GetStyle();
    const float right = ImGui::GetWindowWidth() - style.WindowPadding.x;
    const char* fold = m_workspace.folded() ? theme::icons::unfoldColumn : theme::icons::foldColumn;
    const float buttons = ImGui::CalcTextSize(fold).x + ImGui::CalcTextSize(theme::icons::fullViewport).x + 4.0f * style.FramePadding.x + style.ItemSpacing.x;
    // The buttons at the right end, and the name left of them when there is room for both; the name goes first
    const float nameX = right - ImGui::CalcTextSize(name.c_str()).x;
    const bool showName = nameX - style.ItemSpacing.x - buttons > ImGui::GetCursorPosX();
    const float buttonsX = showName ? nameX - style.ItemSpacing.x - buttons : right - buttons;
    if (buttonsX <= ImGui::GetCursorPosX())
        return; // No room next to the menus and play controls
    ImGui::SetCursorPosX(buttonsX);
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4{ 0.0f, 0.0f, 0.0f, 0.0f });
    if (barButton(fold))
        runAction("view.foldColumn", frame);
    const auto foldTooltip = m_workspace.folded() ? std::format("Unfold Side Column ({})", m_actions.shortcut("view.foldColumn")) : m_actions.tooltip("view.foldColumn");
    ImGui::SetItemTooltip("%s", foldTooltip.c_str());
    if (barButton(theme::icons::fullViewport))
        runAction("view.fullViewport", frame);
    ImGui::PopStyleColor();
    ImGui::SetItemTooltip("%s", m_actions.tooltip("view.fullViewport").c_str());
    if (!showName)
        return;
    ImGui::SetCursorPosX(nameX);
    ImGui::TextUnformatted(name.c_str());
}

void EditorShell::runAction(std::string_view id, FrameContext& frame)
{
    m_actions.run(id, frame);
}

void EditorShell::drawPlayControls(FrameContext& frame)
{
    // The three buttons centered on the bar; the play state's label hangs off their right
    const auto& style = ImGui::GetStyle();
    const char* toggle = playState() == PlaySession::State::Stopped ? theme::icons::play : theme::icons::stop;
    float width = 6.0f * style.FramePadding.x + 2.0f * style.ItemSpacing.x;
    for (const char* icon : { toggle, theme::icons::pause, theme::icons::step })
        width += ImGui::CalcTextSize(icon).x;
    ImGui::SetCursorPosX(std::max(ImGui::GetCursorPosX(), std::round((ImGui::GetWindowWidth() - width) * 0.5f)));
    drawPlayButtons(frame);
}

void EditorShell::drawPlayButtons(FrameContext& frame)
{
    const auto state = playState();

    // A small icon button that shows its action's name and shortcut; 'lit' colors the icon, 'filled' fills the button
    // with the play color instead.
    const auto button = [&](const char* icon, const char* id, std::string_view action, bool lit, const ImVec4& color, bool filled = false) {
        ImGui::PushID(id);
        int colors = 0;
        if (filled)
        {
            ImGui::PushStyleColor(ImGuiCol_Text, theme::bgDeep);
            ImGui::PushStyleColor(ImGuiCol_Button, theme::playFrame);
            ImGui::PushStyleColor(ImGuiCol_ButtonHovered, theme::playHover);
            ImGui::PushStyleColor(ImGuiCol_ButtonActive, theme::playActive);
            colors = 4;
        }
        else if (lit)
        {
            ImGui::PushStyleColor(ImGuiCol_Text, color);
            colors = 1;
        }
        const bool clicked = barButton(icon);
        ImGui::PopStyleColor(colors);
        ImGui::PopID();
        ImGui::SetItemTooltip("%s", m_actions.tooltip(action).c_str());
        return clicked;
    };
    const auto run = [&](std::string_view id) { runAction(id, frame); };

    const bool active = state != PlaySession::State::Stopped;
    // --editor-play and --editor-stop click it here, where the user does: in full viewport, while the viewport draws
    const bool scripted = std::exchange(m_clickPlay, false);
    if (button(active ? theme::icons::stop : theme::icons::play, "play", "play.toggle", false, theme::text, active) || scripted)
        run("play.toggle");
    ImGui::SameLine(); // A menu bar lays its items out in a row by itself; full viewport's top bar doesn't
    ImGui::BeginDisabled(!playing());
    if (button(theme::icons::pause, "pause", "play.pause", state == PlaySession::State::Paused, theme::accentHover))
        run("play.pause");
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(state != PlaySession::State::Paused);
    if (button(theme::icons::step, "step", "play.step", false, theme::text))
        run("play.step");
    ImGui::EndDisabled();
    if (active)
    {
        ImGui::SameLine();
        ImGui::TextColored(theme::playFrame, "%s", state == PlaySession::State::Paused ? "Paused" : "Playing");
    }
}
}
