module;

#include <cassert>

module aegis.editor.core;
import std;

namespace aegis::editor
{
void EditorContext::setWorld(world::World& world)
{
    assert(!playing() && "EditorContext::setWorld: stop playing first (exitPlay)");
    if (m_world != &world)
    {
        m_selection.clear();
        m_undo.clear();
    }
    m_world = &world;
}

void EditorContext::resetScene()
{
    assert(!playing() && "EditorContext::resetScene: stop playing first (exitPlay)");
    m_selection.clear();
    m_undo.clear();
}

void EditorContext::enterPlay(world::World& play)
{
    assert(!playing() && "EditorContext::enterPlay: already playing");
    m_editWorld = m_world;
    m_world = &play;
    m_editUndo = std::exchange(m_undo, UndoStack{});
}

void EditorContext::exitPlay()
{
    assert(playing() && "EditorContext::exitPlay: not playing");
    m_world = std::exchange(m_editWorld, nullptr);
    auto played = std::exchange(m_undo, std::exchange(m_editUndo, UndoStack{}));
    m_undo.appendDocumentEdits(std::move(played)); // Both worlds share the documents, which keep these edits
}

void EditorContext::setAssetHooks(PrepareField prepare, ApplyMaterial applyMaterial, ApplySockets applySockets)
{
    m_prepare = std::move(prepare);
    m_applyMaterial = std::move(applyMaterial);
    m_applySockets = std::move(applySockets);
}

auto EditorContext::edits() -> EditWorld
{
    assert(m_types && "EditorContext::edits: set the types first (setTypes)");
    assert(m_world && "EditorContext::edits: set the world first (setWorld)");
    return EditWorld{
        .types = *m_types,
        .registry = m_world->registry(),
        .prepare = m_prepare,
        .materials = &m_materials,
        .applyMaterial = m_applyMaterial,
        .uiDocuments = &m_uiDocuments,
        .skeletons = &m_skeletons,
        .applySockets = m_applySockets,
        .importSettings = &m_importSettings,
        .scene = m_scene.value_or(0),
    };
}

auto EditorContext::selectedEntity() const -> world::Entity
{
    const auto active = m_selection.active();
    if (!m_world || !active)
        return {};
    return m_world->registry().find(*active);
}

auto EditorContext::isSelected(world::Entity entity) const -> bool
{
    const auto id = idOf(entity);
    return id && m_selection.contains(*id);
}

void EditorContext::select(world::Entity entity)
{
    if (const auto id = idOf(entity))
        m_selection.select(*id);
    else
        m_selection.clear();
}

auto EditorContext::idOf(world::Entity entity) const -> std::optional<StableId>
{
    if (!m_world)
        return std::nullopt;
    auto& registry = m_world->registry();
    if (!registry.valid(entity) || !registry.has<StableId>(entity))
        return std::nullopt;
    return registry.get<StableId>(entity);
}
}
