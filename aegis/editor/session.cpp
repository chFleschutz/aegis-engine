module;

#include <cassert>

module aegis.editor;
import std;
import aegis.asset_library;
import aegis.assets;
import aegis.core;
import aegis.scripting;
import aegis.serialize;
import aegis.world;
import :edits;
import :panel;
import :session;

namespace aegis::editor
{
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

// The entry of the asset 'asset', whose file or sidecar Save writes; null for a file that is gone: 'database' has no
// entry of it, or the file (the model or texture of a sidecar) is not on disk.
auto savableEntry(const assets::AssetDatabase& database, assets::AssetId asset) -> const assets::AssetEntry*
{
    const auto* entry = database.find(asset);
    if (!entry)
        return nullptr;
    std::error_code error; // A file that can't be looked up may be there: its save says what is wrong
    return std::filesystem::status(database.absolutePath(*entry), error).type() == std::filesystem::file_type::not_found ? nullptr : entry;
}
}

auto saveAssetFile(AssetLibrary& library, const assets::AssetEntry& entry, std::string_view text) -> std::expected<void, Error>
{
    if (auto written = serialize::writeFileAtomically(projectDatabase(library).absolutePath(entry), text); !written)
        return makeError(written.error(), "cannot write the file");
    if (entry.root != 0)
        return {};
    const std::string path = entry.path; // A copy: adding the file moves the database's entries
    if (auto added = library.addFile(path); !added)
        log::warn("'{}' was saved, but the asset database does not take it: {}", path, describe(added.error()));
    return {};
}

auto createAssetFile(AssetLibrary& library, std::string_view path, std::string_view text) -> std::expected<assets::AssetId, Error>
{
    const auto file = projectDatabase(library).roots().front().path / std::filesystem::path{ std::u8string{ path.begin(), path.end() } };
    if (auto written = serialize::writeFileAtomically(file, text); !written)
        return makeError(written.error(), "cannot write the file");
    auto added = library.addFile(path);
    if (!added)
        return makeAssetError(describe(added.error()), "saved, but the asset database does not take it");
    return *added;
}

EditorSession::EditorSession(Hooks hooks) :
    m_hooks{ std::move(hooks) }
{
    assert(m_hooks.playStarted && m_hooks.playStopped && m_hooks.sceneClosing && m_hooks.sceneOpened && m_hooks.previewSceneWorlds && "EditorSession needs all its hooks");
    // The console sees every message from here on, and the log still writes to stderr.
    m_logSink = log::addSink([this](const log::Message& message) { m_context.console().push(message); });
}

EditorSession::~EditorSession()
{
    log::removeSink(m_logSink);
}

void EditorSession::start(Engine& engine, std::optional<assets::AssetId> startupScene)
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
        else if (const auto kept = keepBrokenPreferences(m_preferencesFile))
            log::warn("The editor preferences are reset, and their file is kept as '{}': {}", kept->string(), describe(loaded.error()));
        else
        {
            log::warn("The editor preferences are reset, and not saved in this session, so their file stays as it is: {}; {}", describe(loaded.error()), describe(kept.error()));
            m_preferencesFile.clear();
        }
        m_savedPreferences = m_context.preferences(); // What the file holds
        if (!engine.project().empty())
            m_context.preferences().addRecentProject(engine.project());
        savePreferencesIfChanged();
    }
    rememberScene(projectDatabase(engine.assets()));
    offerRecovery(projectDatabase(engine.assets()));
}

void EditorSession::beginFrame(FrameContext& frame)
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

void EditorSession::endFrame(FrameContext& frame)
{
    publishUiDocuments(frame); // Before the worlds update, so their canvases rebuild this frame
    updateWorlds(frame);
}

void EditorSession::setPanelsDrawing(bool drawing)
{
    m_drawing = drawing;
}

void EditorSession::runSceneActions(FrameContext& frame)
{
    // A restore that fails asks to reopen the scene: that runs in the same frame
    while (auto action = m_document.takeAction())
        run(*action, frame);
}

void EditorSession::run(const SceneAction& action, FrameContext& frame)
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

auto EditorSession::currentScene() const -> std::optional<assets::AssetId>
{
    return m_document.scene().transform([](std::uint64_t scene) { return assets::AssetId{ scene }; });
}

auto EditorSession::currentSceneFile(const assets::AssetDatabase& database) const -> std::filesystem::path
{
    return sceneFile(database, currentScene());
}

void EditorSession::pollAssets(FrameContext& frame)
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
        // The first poll compares with the scan before Engine::start loaded the scene; EditorSession::start read the file after it
        if (firstPoll)
            m_document.fileUnknown();
        if (m_document.fileChanged(database.absolutePath(*entry)))
            log::warn("'{}' changed on disk; the editor keeps the scene as it was opened, and Save asks before it overwrites the change", entry->path);
    }
    followMovedFiles(frame); // First, so the warnings of the reloads name the files as they are now
    reloadImportSettings(frame, *changes);
    const auto reloaded = frame.assets.reload(*changes);
    applyReloaded(frame, reloaded.resync, reloaded.reloaded);
}

void EditorSession::followMovedFiles(FrameContext& frame)
{
    const auto& database = projectDatabase(frame.assets);
    // Whether 'document', of the file 'file', got another path
    const auto follow = [&database](auto& document, std::uint64_t file) {
        const auto* entry = database.find(assets::AssetId{ file });
        if (!entry || entry->path == document.path())
            return false;
        document.setPath(entry->path);
        return true;
    };
    for (auto* document : m_context.materials().all())
        follow(*document, document->asset());
    for (auto* document : m_context.uiDocuments().all())
        follow(*document, document->asset());
    for (auto* document : m_context.skeletons().all())
    {
        if (follow(*document, document->model()))
            document->setReadOnlyReason(sidecarReadOnlyReason(frame, document->model(), document->path()));
    }
}

void EditorSession::applyReloaded(FrameContext& frame, bool resync, std::span<const assets::AssetId> reloaded)
{
    if (resync)
    {
        // Static instances keep the mesh and material objects they read until their static set is read again
        auto worlds = m_hooks.previewSceneWorlds();
        worlds.push_back(m_context.editWorld());
        worlds.push_back(playWorld());
        for (auto* world : worlds)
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

namespace
{
// The material file at 'path' as it is on disk now, or why the editor cannot show it.
auto readMaterialFile(const std::filesystem::path& path) -> std::expected<serialize::MaterialFile, std::string>
{
    const auto text = core::readText(path);
    if (!text)
        return std::unexpected{ std::string{ "cannot be read again" } };
    auto file = serialize::parseMaterial(*text);
    if (!file)
        return std::unexpected{ std::format("does not parse ({})", serialize::describe(file.error())) };
    return std::move(*file);
}

// Says that the file at 'path' of a document the editor 'editor' shows left the project, and what becomes of the document.
void warnGone(std::string_view path, std::string_view editor, bool dirty)
{
    if (dirty)
        log::warn("'{}' is no longer in the project: its unsaved edits stay in the editor and cannot be saved", path);
    else
        log::warn("'{}' is no longer in the project; the {} shows it as it was", path, editor);
}
}

void EditorSession::reloadMaterialDocuments(FrameContext& frame, std::span<const assets::AssetId> materials)
{
    const auto& database = projectDatabase(frame.assets);
    for (const auto material : materials)
    {
        auto* document = m_context.materials().find(material.value);
        if (!document)
            continue;
        const auto* entry = database.find(material);
        if (!entry)
        {
            warnGone(document->path(), "material editor", document->dirty());
            continue;
        }
        auto file = readMaterialFile(database.absolutePath(*entry));
        if (!file && !document->dirty())
        {
            log::warn("'{}' changed on disk and {}; the material editor shows it as it was", document->path(), file.error());
            continue;
        }
        // A file that cannot be read names no other template: the edits stay
        switch (file ? document->reload(std::move(*file)) : MaterialReload::EditsKept)
        {
        case MaterialReload::Read: break;
        case MaterialReload::EditsDropped:
            log::warn("'{}' changed on disk and names another template; its unsaved edits are dropped", document->path());
            break;
        case MaterialReload::EditsKept:
            // The loaded material is the file's now: the edits go back on it
            if (auto applied = frame.assets.applyMaterialFile(material, document->file()); !applied)
                log::warn("'{}' changed on disk, and its unsaved edits cannot be applied again: {}", document->path(), describe(applied.error()));
            else
                log::warn("'{}' changed on disk; the material editor keeps its unsaved edits, which Save writes over the change", document->path());
            break;
        }
    }
}

void EditorSession::saveMaterials(FrameContext& frame, SaveOutcome& outcome)
{
    const auto& database = projectDatabase(frame.assets);
    for (auto* document : m_context.materials().unsaved())
    {
        const auto* entry = savableEntry(database, assets::AssetId{ document->asset() });
        if (!entry)
        {
            outcome.gone.insert(document->path());
            continue;
        }
        const auto text = serialize::writeMaterial(document->file());
        if (!text)
        {
            log::warn("Cannot save '{}': {}", document->path(), serialize::describe(text.error()));
            outcome.failed = true;
            continue;
        }
        // The database records the file as written, so the next poll does not reload what the material already shows
        if (auto written = saveAssetFile(frame.assets, *entry, *text); !written)
        {
            log::warn("Cannot save '{}': {}", document->path(), describe(written.error()));
            outcome.failed = true;
            continue;
        }
        document->markSaved();
    }
}

void EditorSession::revertMaterials(FrameContext& frame)
{
    const auto& database = projectDatabase(frame.assets);
    for (const auto material : m_context.materials().revert())
    {
        if (!database.find(assets::AssetId{ material }))
            continue; // The file is gone: its loaded material failed
        const auto* document = m_context.materials().find(material);
        if (auto applied = frame.assets.applyMaterialFile(assets::AssetId{ material }, document->file()); !applied)
            log::warn("Cannot revert '{}': {}", document->path(), describe(applied.error()));
    }
}

void EditorSession::reloadSkeletonDocuments(FrameContext& frame, std::span<const assets::AssetId> skeletons)
{
    for (const auto id : skeletons)
    {
        auto* document = m_context.skeletons().find(id.value);
        if (!document)
            continue;
        const auto skeleton = frame.assets.request<assets::Skeleton>(id); // Published: its slot is ready or failed
        if (skeleton.state() != assets::AssetState::Ready)
        {
            // A broken file (a half-written export) or one that is gone for now may come back with the skeleton
            if (skeleton.slot() && !skeleton.slot()->missing)
            {
                if (document->dirty())
                    log::warn("'{}' failed to load: the unsaved socket edits of {} stay in the editor", document->path(), document->key());
            }
            else if (document->markRemoved())
                log::warn("'{}' no longer has the skeleton {}: its unsaved socket edits are dropped", document->path(), document->key());
            continue;
        }
        document->setReadOnlyReason(sidecarReadOnlyReason(frame, document->model(), document->path()));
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
            log::warn("'{}' changed on disk; the skeleton editor keeps the unsaved socket edits of {}, which Save writes over the change",
                document->sidecarName(), document->key());
    }
}

void EditorSession::saveSkeletons(FrameContext& frame, SaveOutcome& outcome)
{
    // One write per sidecar, with the sockets of each of its model's skeletons
    std::map<std::uint64_t, std::vector<SkeletonDocument*>> byModel;
    for (auto* document : m_context.skeletons().unsaved())
        byModel[document->model()].push_back(document);
    auto* project = frame.assets.projectStore();
    for (const auto& [model, documents] : byModel)
    {
        const auto name = documents.front()->sidecarName();
        const auto* entry = project ? savableEntry(project->database(), assets::AssetId{ model }) : nullptr;
        if (!entry)
        {
            outcome.gone.insert(documents.front()->path());
            continue;
        }
        // Read again: the library may have recorded new parts in it since the skeleton was opened
        auto sidecar = frame.assets.fileSidecar(assets::AssetId{ model });
        if (!sidecar)
        {
            log::warn("Cannot save '{}': {}", name, describe(sidecar.error()));
            outcome.failed = true;
            continue;
        }
        if (!sidecar->keepReason.empty())
        {
            log::warn("Cannot save the sockets to '{}': {}", name, sidecar->keepReason);
            outcome.failed = true;
            continue;
        }
        for (const auto* document : documents)
            document->writeTo(sidecar->sidecar);
        // A copy: the write moves the database's entries
        const assets::AssetEntry file = *entry;
        if (auto written = project->writeSidecar(file, sidecar->sidecar); !written)
        {
            log::warn("Cannot save '{}': {}", name, assets::describe(written.error()));
            outcome.failed = true;
            continue;
        }
        for (auto* document : documents)
            document->markSaved();
    }
}

void EditorSession::revertSkeletons(FrameContext& frame)
{
    for (const auto skeleton : m_context.skeletons().revert())
    {
        if (frame.assets.request<assets::Skeleton>(assets::AssetId{ skeleton }).state() == assets::AssetState::Failed)
            continue; // Its model is broken or gone: once it loads, the skeleton has the sidecar's sockets
        const auto* document = m_context.skeletons().find(skeleton);
        if (auto set = frame.assets.setSkeletonSockets(assets::AssetId{ skeleton }, document->sockets()); !set)
            log::warn("Cannot revert the sockets of '{}' {}: {}", document->path(), document->key(), describe(set.error()));
    }
}

void EditorSession::reloadImportSettings(FrameContext& frame, const assets::SourceChanges& changes)
{
    const auto& store = frame.assets.store();
    for (auto* document : m_context.importSettings().all())
    {
        const assets::AssetId file{ document->asset() };
        const auto* entry = store.find(file);
        if (entry && entry->path != document->path())
        {
            document->setPath(entry->path); // It moved, which keeps the ID
            document->setReadOnlyReason(sidecarReadOnlyReason(frame, file.value, document->path()));
        }
        if (!entry)
        {
            if (document->markRemoved())
                log::warn("'{}' is no longer in the project: its unsaved import settings are dropped", document->path());
            continue;
        }
        const assets::SourceFile source{ .root = entry->root, .path = entry->path };
        if (std::ranges::contains(changes.removed, source))
        {
            // Its sidecar, which has the settings, is still there
            if (document->dirty())
                log::warn("'{}' is gone: its unsaved import settings stay in the editor and cannot be saved until it is back", document->path());
            continue;
        }
        if (!std::ranges::contains(changes.changed, source) && !std::ranges::contains(changes.added, source) && !document->removed())
            continue;
        const auto sidecar = frame.assets.fileSidecar(file);
        if (!sidecar)
            continue; // Not for a foreign file, which has one
        document->setReadOnlyReason(sidecarReadOnlyReason(frame, file.value, document->path()));
        const bool kept = document->reload(sidecar->sidecar);
        if (document->dirty() && !document->editable())
            log::warn("'{}' changed on disk and is read-only now ({}): Save cannot write its unsaved import settings, so undo them or choose "
                      "Don't Save",
                document->sidecarName(), document->readOnlyReason());
        else if (kept)
            log::warn("'{}' changed on disk; the editor keeps its unsaved import settings, which Save writes over the change", document->sidecarName());
    }
}

void EditorSession::saveImportSettings(FrameContext& frame, SaveOutcome& outcome)
{
    for (auto* document : m_context.importSettings().unsaved())
    {
        const assets::AssetId file{ document->asset() };
        if (!savableEntry(projectDatabase(frame.assets), file))
        {
            outcome.gone.insert(document->path());
            continue;
        }
        // Read again: it may hold sockets just saved, and the library may have recorded new parts in it
        auto sidecar = frame.assets.fileSidecar(file);
        if (!sidecar)
        {
            log::warn("Cannot save '{}': {}", document->sidecarName(), describe(sidecar.error()));
            outcome.failed = true;
            continue;
        }
        // Checked as the editor turned it on, but an undo turns it on too, and the file may have changed since
        if (document->dirty(std::string_view{}) && document->value({}, ImportSetting::StrictNames))
        {
            if (const auto checked = frame.assets.checkStrictNames(file); !checked)
            {
                log::warn("Cannot save the import settings to '{}' with Strict Names: {}", document->sidecarName(), describe(checked.error()));
                outcome.failed = true;
                continue;
            }
        }
        document->writeTo(sidecar->sidecar);
        const auto reloaded = frame.assets.saveSidecar(file, *sidecar);
        if (!reloaded)
        {
            log::warn("Cannot save the import settings to '{}': {}", document->sidecarName(), describe(reloaded.error()));
            outcome.failed = true;
            continue;
        }
        document->reload(sidecar->sidecar);
        applyReloaded(frame, reloaded->resync, reloaded->reloaded);
    }
}

auto EditorSession::openUiDocument(std::uint64_t asset, FrameContext& frame) -> std::expected<void, Error>
{
    auto& documents = m_context.uiDocuments();
    if (documents.find(asset))
        return {};
    const auto& database = projectDatabase(frame.assets);
    const auto* entry = database.find(assets::AssetId{ asset });
    if (!entry || entry->type != serialize::UiDocument::assetType)
        return makeError(ErrorCode::AssetFailed, std::format("The project has no UI document {}", assets::AssetId{ asset }));
    const auto text = core::readText(database.absolutePath(*entry));
    if (!text)
        return makeError(ErrorCode::FileFailed, std::format("Cannot read '{}': {}", entry->path, text.error()));
    // Against the game's types, which its controls may be of
    const auto parsed = serialize::parseUiDocument(*text, frame.types);
    if (!parsed)
        return makeError(parsed.error(), std::format("Cannot open '{}'", entry->path));
    auto opened = documents.open(asset, entry->path, *parsed, frame.types);
    if (!opened)
    {
        auto error = std::move(opened.error()); // Keeps its cause
        error.message = std::format("Cannot open '{}': {}", entry->path, error.message);
        return std::unexpected{ std::move(error) };
    }
    (*opened)->keepLoaded(frame.assets.request<serialize::UiDocument>(assets::AssetId{ asset }));
    return {};
}

void EditorSession::publishUiDocuments(FrameContext& frame)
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

void EditorSession::reloadUiDocuments(FrameContext& frame, std::span<const assets::AssetId> documents)
{
    const auto& database = projectDatabase(frame.assets);
    for (const auto asset : documents)
    {
        auto* document = m_context.uiDocuments().find(asset.value);
        if (!document)
            continue;
        if (!database.find(asset))
        {
            document->markChanged(); // The slot failed: the document goes back in it, so the image shows what the rows do
            warnGone(document->path(), "UI document editor", document->dirty(frame.types));
            continue;
        }
        if (document->dirty(frame.types))
        {
            // The slot holds the file's document now: the edits go back over it
            document->markChanged();
            log::warn("'{}' changed on disk; the UI document editor keeps its unsaved edits, which Save writes over the change", document->path());
            continue;
        }
        const auto reloaded = frame.assets.load<serialize::UiDocument>(asset);
        if (reloaded.state() != assets::AssetState::Ready || !reloaded.get())
        {
            document->markChanged(); // As above
            log::warn("'{}' changed on disk and cannot be read again; the UI document editor shows it as it was", document->path());
            continue;
        }
        if (auto done = document->reload(*reloaded.get(), frame.types); !done)
        {
            document->markChanged(); // As above
            log::warn("'{}' changed on disk and cannot be shown ({}); the UI document editor shows it as it was", document->path(), describe(done.error()));
        }
    }
    pruneControlSelection();
}

void EditorSession::saveUiDocuments(FrameContext& frame, SaveOutcome& outcome)
{
    const auto& database = projectDatabase(frame.assets);
    for (auto* document : m_context.uiDocuments().unsaved(frame.types))
    {
        const auto* entry = savableEntry(database, assets::AssetId{ document->asset() });
        if (!entry)
        {
            outcome.gone.insert(document->path());
            continue;
        }
        auto text = document->text(frame.types);
        if (!text)
        {
            log::warn("Cannot save '{}': {}", document->path(), describe(text.error()));
            outcome.failed = true;
            continue;
        }
        // The database records the file as written, so the next poll does not reload what the canvases already show
        if (auto written = saveAssetFile(frame.assets, *entry, *text); !written)
        {
            log::warn("Cannot save '{}': {}", document->path(), describe(written.error()));
            outcome.failed = true;
            continue;
        }
        document->markSaved(std::move(*text));
    }
}

void EditorSession::revertUiDocuments(FrameContext& frame)
{
    if (auto reverted = m_context.uiDocuments().revert(frame.types); !reverted)
        log::warn("Cannot revert the UI documents: {}", describe(reverted.error()));
    pruneControlSelection();
}

void EditorSession::pruneControlSelection()
{
    auto& selection = m_context.controlSelection();
    if (const auto* document = m_context.uiDocuments().find(selection.document()))
        selection.prune(document->tree());
}

void EditorSession::save(FrameContext& frame)
{
    // Every file is tried, so one that fails doesn't keep the others unsaved
    SaveOutcome outcome;
    saveMaterials(frame, outcome);
    saveSkeletons(frame, outcome);
    saveImportSettings(frame, outcome);
    saveUiDocuments(frame, outcome);
    for (const auto& path : outcome.gone)
        log::warn("Cannot save the edits of '{}': the file is no longer in the project. They stay in the editor", path);
    if (outcome.failed)
    {
        m_document.saveFailed(); // Nothing is discarded: the pending action is dropped
        return;
    }
    // With the edits of a gone file left, this drops the pending action
    if (m_document.save(currentSceneFile(projectDatabase(frame.assets))))
        writeScene(frame);
}

void EditorSession::overwrite(FrameContext& frame)
{
    if (m_document.overwrite(currentSceneFile(projectDatabase(frame.assets))))
        writeScene(frame);
}

void EditorSession::discardChanges(FrameContext& frame)
{
    revertMaterials(frame); // The loaded materials show their files again
    revertSkeletons(frame); // And the loaded skeletons their sockets
    m_context.importSettings().revert();
    revertUiDocuments(frame); // And the canvases their documents, once published
    m_document.discard();
}

void EditorSession::writeScene(FrameContext& frame)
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

auto EditorSession::saveAs(FrameContext& frame, std::string_view typed) -> std::expected<void, Error>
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

auto EditorSession::sceneFileName() const -> std::string
{
    const auto scene = currentScene();
    const auto* entry = scene && m_engine ? projectDatabase(m_engine->assets()).find(*scene) : nullptr;
    return entry ? std::filesystem::path{ entry->path }.filename().string() : std::string{ "Untitled" };
}

auto EditorSession::sceneName() const -> std::string
{
    return std::format("{}{}", sceneFileName(), m_document.unsaved() ? "*" : "");
}

auto EditorSession::recentScenes(const assets::AssetDatabase& database) -> std::vector<RecentScene>
{
    // One lookup per path: prune asks about each path once, in the list's order (std::erase_if), and the paths it keeps
    // are the result
    std::vector<RecentScene> scenes;
    scenes.reserve(m_recent.paths.size());
    const bool pruned = m_recent.prune([&database, &scenes](std::string_view path) {
        const auto scene = findProjectScene(database, path);
        if (scene)
            scenes.push_back({ .path = std::string{ path }, .scene = *scene });
        return scene.has_value();
    });
    assert(std::ranges::equal(scenes, m_recent.paths, {}, &RecentScene::path) && "RecentScenes::prune asks in the list's order");
    if (pruned)
        saveRecentScenes();
    return scenes;
}

void EditorSession::rememberScene(const assets::AssetDatabase& database)
{
    const auto scene = currentScene();
    const auto* entry = scene ? database.find(*scene) : nullptr;
    if (!entry || database.roots()[entry->root].readOnly)
        return;
    m_recent.add(entry->path);
    saveRecentScenes();
}

void EditorSession::saveRecentScenes()
{
    if (m_recentFile.empty())
        return;
    if (const auto saved = aegis::editor::saveRecentScenes(m_recent, m_recentFile); !saved)
        log::warn("The recent scenes are not saved: {}", describe(saved.error()));
}

void EditorSession::updateWorlds(FrameContext& frame)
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

auto EditorSession::playWorld() const -> world::World*
{
    return m_context.playing() ? m_context.world() : nullptr;
}

void EditorSession::togglePause()
{
    if (m_play.state() == PlaySession::State::Paused)
        m_play.play();
    else
        m_play.pause();
}

void EditorSession::stepPlay()
{
    m_play.step();
}

void EditorSession::startPlay(FrameContext& frame)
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

void EditorSession::stopPlay(FrameContext& frame)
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

void EditorSession::selectByName(std::string_view name)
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

void EditorSession::savePreferencesIfChanged()
{
    auto& preferences = m_context.preferences();
    if (m_preferencesFile.empty() || preferences == m_savedPreferences)
        return;
    preferences.clamp();
    m_savedPreferences = preferences; // Also after a failure: it is reported once, not every frame
    if (const auto saved = savePreferences(preferences, m_preferencesFile); !saved)
        log::warn("The editor preferences are not saved: {}", describe(saved.error()));
}

void EditorSession::autosave(FrameContext& frame)
{
    if (auto written = m_document.autosave(frame.types, std::chrono::steady_clock::now()); !written)
        log::warn("The scene is not autosaved: {}", describe(written.error()));
}

void EditorSession::offerRecovery(const assets::AssetDatabase& database)
{
    m_document.offerRecovery(currentSceneFile(database));
}

void EditorSession::restoreAutosave(const std::filesystem::path& file, FrameContext& frame)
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
}
