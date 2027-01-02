module aegis.editor.core;
import std;
import aegis.core;
import aegis.reflect;
import aegis.serialize;
import aegis.world;

namespace aegis::editor
{
void SceneDocument::opened(std::optional<std::uint64_t> scene, std::optional<FileVersion> file)
{
    m_scene = scene;
    m_file = file;
    m_context.setScene(scene);
    m_context.resetScene();
    m_autosaveFrom.reset();
    m_recovery.reset();
}

void SceneDocument::restored()
{
    m_context.resetScene();
    m_context.undoStack().markUnsaved(); // The saved state is the file, which is not in the history
    m_autosaveFrom.reset();
}

void SceneDocument::restoreFailed()
{
    m_ready = m_scene ? SceneAction{ .kind = SceneAction::Kind::Open, .scene = *m_scene } : SceneAction{ .kind = SceneAction::Kind::New };
}

void SceneDocument::request(SceneAction action)
{
    if (!unsaved())
    {
        m_ready = std::move(action);
        return;
    }
    m_pending = std::move(action);
    m_wait = Wait::Prompt;
}

auto SceneDocument::canClose() -> bool
{
    if (!unsaved())
        return true;
    if (m_wait == Wait::None)
        request({ .kind = SceneAction::Kind::Quit });
    return false;
}

auto SceneDocument::takesShortcut(std::string_view action) const -> bool
{
    return m_wait == Wait::None || action == "play.release";
}

auto SceneDocument::save(const std::filesystem::path& file) -> bool
{
    if (m_context.documentsUnsaved())
        m_pending.reset(); // It would lose them
    if (file.empty())
    {
        m_wait = Wait::SaveAs;
        return false;
    }
    const bool edited = m_context.sceneUnsaved();
    if (!edited)
        m_context.markSaved(); // Only edits of the other files are on the history
    // Leaving a scene that has nothing to write needs no answer
    if ((edited || !m_pending) && fileChanged(file))
    {
        m_wait = Wait::FileChanged;
        return false;
    }
    if (!edited)
        runPending();
    return edited;
}

auto SceneDocument::fileChanged(const std::filesystem::path& file) const -> bool
{
    std::error_code error;
    if (!std::filesystem::exists(file, error))
        return false;
    const auto now = readFileVersion(file);
    return !now || now != m_file;
}

auto SceneDocument::overwrite(const std::filesystem::path& file) -> bool
{
    m_wait = file.empty() ? Wait::SaveAs : Wait::None;
    return !file.empty();
}

auto SceneDocument::reload(const std::filesystem::path& file, const reflect::TypeRegistry& types) -> std::expected<void, Error>
{
    // Before anything is discarded: opening a scene empties the world first
    const auto text = readSceneText(file);
    if (!text)
        return std::unexpected{ text.error() };
    const auto scene = serialize::parseScene(*text, types);
    if (!scene)
        return makeError(scene.error(), "cannot reload the scene");
    if (scene->id != m_scene)
        return makeError(ErrorCode::FileFailed, "the file holds another scene now");
    if (m_context.sceneUnsaved())
        deleteAutosave(m_scene);
    cancel();
    m_ready = SceneAction{ .kind = SceneAction::Kind::Open, .scene = scene->id };
    return {};
}

void SceneDocument::saved(FileVersion file)
{
    m_file = file;
    if (m_context.sceneUnsaved()) // Otherwise it holds changes this world never had
        deleteAutosave(m_scene);
    m_context.markSaved();
    runPending();
}

void SceneDocument::savedAs(std::uint64_t scene, FileVersion file)
{
    m_file = file;
    if (m_context.sceneUnsaved()) // The old scene's autosave holds the changes this saved
        deleteAutosave(m_scene);
    m_recovery.reset(); // Restore and Discard would act on the new scene
    m_scene = scene;
    m_context.setScene(scene);
    m_context.markSaved();
    runPending();
}

void SceneDocument::saveFailed()
{
    cancel();
}

void SceneDocument::discard()
{
    if (m_context.sceneUnsaved())
        deleteAutosave(m_scene);
    runPending();
}

void SceneDocument::cancel()
{
    m_pending.reset();
    m_wait = Wait::None;
}

auto SceneDocument::autosaveFile() const -> std::filesystem::path
{
    if (m_autosaveFolder.empty())
        return {};
    return autosavePath(m_autosaveFolder, m_scene);
}

auto SceneDocument::update(std::chrono::steady_clock::time_point now) -> bool
{
    // An edit instead of Restore: the autosave stays until the next one replaces it
    const bool edited = m_context.sceneUnsaved();
    if (m_recovery && edited)
        m_recovery.reset();
    if (m_autosaveFolder.empty() || !edited)
    {
        m_autosaveFrom.reset();
        return false;
    }
    if (!m_autosaveFrom)
        m_autosaveFrom = now;
    const int minutes = m_context.preferences().autosaveMinutes;
    return minutes > 0 && now - *m_autosaveFrom >= std::chrono::minutes{ minutes };
}

auto SceneDocument::autosave(const reflect::TypeRegistry& types, std::chrono::steady_clock::time_point now) -> std::expected<void, Error>
{
    m_autosaveFrom = now; // Also after a failure: it is retried at the next interval
    auto* world = m_context.editWorld();
    if (m_autosaveFolder.empty() || m_context.preferences().autosaveMinutes == 0 || !world || !m_context.sceneUnsaved())
        return {};
    return writeAutosave(world->registry(), types, m_scene.value_or(0), autosaveFile());
}

void SceneDocument::offerRecovery(const std::filesystem::path& sceneFile)
{
    m_recovery.reset();
    if (m_autosaveFolder.empty())
        return;
    auto file = autosaveFile();
    if (const auto written = findAutosave(file, sceneFile))
        m_recovery = Recovery{ .file = std::move(file), .written = *written };
}

void SceneDocument::restoreRecovery()
{
    if (m_recovery)
        m_ready = SceneAction{ .kind = SceneAction::Kind::Restore, .autosave = std::exchange(m_recovery, std::nullopt)->file };
}

void SceneDocument::discardRecovery()
{
    if (m_recovery)
        deleteAutosave(m_scene);
}

void SceneDocument::deleteAutosave(std::optional<std::uint64_t> scene)
{
    if (m_autosaveFolder.empty())
        return;
    const auto file = autosavePath(m_autosaveFolder, scene);
    std::error_code error;
    std::filesystem::remove(file, error);
    if (error)
        log::warn("Cannot delete the autosave '{}': {}", file.string(), error.message());
    if (m_recovery && m_recovery->file == file)
        m_recovery.reset();
}

void SceneDocument::runPending()
{
    m_wait = Wait::None;
    if (m_pending)
        m_ready = std::exchange(m_pending, std::nullopt);
}

auto fileChangedText(std::string_view path, bool unsaved) -> std::string
{
    return std::format("{} changed on disk since it was opened or saved here.\n"
                       "Overwrite replaces the file with the scene as it is here.\n"
                       "Reload opens the file as it is on disk{}",
        path, unsaved ? "; the scene's unsaved changes will be lost." : ".");
}
}
