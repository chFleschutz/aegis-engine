module;

#include <cassert>

#include <imgui.h>

module aegis.editor;
import std;
import :actions;

namespace aegis::editor
{
namespace
{
auto toImGui(Key key) -> ImGuiKey
{
    switch (key)
    {
    case Key::B:
        return ImGuiKey_B;
    case Key::C:
        return ImGuiKey_C;
    case Key::D:
        return ImGuiKey_D;
    case Key::F:
        return ImGuiKey_F;
    case Key::K:
        return ImGuiKey_K;
    case Key::N:
        return ImGuiKey_N;
    case Key::O:
        return ImGuiKey_O;
    case Key::P:
        return ImGuiKey_P;
    case Key::S:
        return ImGuiKey_S;
    case Key::V:
        return ImGuiKey_V;
    case Key::X:
        return ImGuiKey_X;
    case Key::Y:
        return ImGuiKey_Y;
    case Key::Z:
        return ImGuiKey_Z;
    case Key::Delete:
        return ImGuiKey_Delete;
    case Key::Space:
        return ImGuiKey_Space;
    case Key::F1:
        return ImGuiKey_F1;
    case Key::F2:
        return ImGuiKey_F2;
    case Key::F11:
        return ImGuiKey_F11;
    }
    std::unreachable();
}

auto canRun(const Action& action) -> bool
{
    return !action.enabled || action.enabled();
}

// Whether 'chord' was pressed this frame, with exactly its modifiers.
auto pressed(const Chord& chord, bool repeats) -> bool
{
    const auto& io = ImGui::GetIO();
    return io.KeyCtrl == chord.ctrl && io.KeyShift == chord.shift && io.KeyAlt == chord.alt && ImGui::IsKeyPressed(toImGui(chord.key), repeats);
}
}

void ActionRegistry::add(Action action)
{
    assert(!find(action.id) && "An action id is used twice");
    for (const auto& other : m_actions)
    {
        for (const auto& chord : { action.chord, action.alternate })
        {
            assert((!chord || (other.chord != chord && other.alternate != chord)) && "Two actions share a shortcut");
        }
    }
    for (const auto& chord : { action.chord, action.alternate })
    {
        assert((!action.whileTyping || !chord || !isTextFieldChord(*chord)) && "An action that runs while typing takes a text field's chord");
    }
    m_actions.push_back(std::move(action));
}

auto ActionRegistry::find(std::string_view id) const -> const Action*
{
    const auto it = std::ranges::find(m_actions, id, &Action::id);
    return it == m_actions.end() ? nullptr : &*it;
}

auto ActionRegistry::shortcut(std::string_view id) const -> std::string
{
    const auto* action = find(id);
    return action && action->chord ? describe(*action->chord) : std::string{};
}

auto ActionRegistry::tooltip(std::string_view id) const -> std::string
{
    const auto* action = find(id);
    if (!action)
        return {};
    return action->chord ? std::format("{} ({})", action->label, describe(*action->chord)) : action->label;
}

void ActionRegistry::run(std::string_view id, FrameContext& frame)
{
    if (const auto* action = find(id); action && canRun(*action))
        trigger(*action, frame);
}

void ActionRegistry::runDeferred(FrameContext& frame)
{
    for (const auto index : std::exchange(m_queued, {}))
    {
        if (const auto& action = m_actions[index]; canRun(action))
            action.run(frame);
    }
}

void ActionRegistry::trigger(const Action& action, FrameContext& frame)
{
    if (!action.deferred)
    {
        action.run(frame);
        return;
    }
    // Asked twice before it ran (a click and its chord), it runs once
    const auto index = static_cast<std::size_t>(&action - m_actions.data());
    if (!std::ranges::contains(m_queued, index))
        m_queued.push_back(index);
}

void ActionRegistry::menuItem(std::string_view id, FrameContext& frame, std::string_view label, bool checked)
{
    const auto* action = find(id);
    assert(action && "Unknown action");
    if (!action)
        return;
    const std::string text{ label.empty() ? std::string_view{ action->label } : label };
    const std::string chord = shortcut(id);
    if (ImGui::MenuItem(text.c_str(), chord.empty() ? nullptr : chord.c_str(), checked, canRun(*action)))
        trigger(*action, frame);
}

void ActionRegistry::handleShortcuts(FrameContext& frame, const SceneDocument& document, bool gameHasKeyboard)
{
    if (m_heldKey && !ImGui::IsKeyDown(toImGui(*m_heldKey)))
        m_heldKey.reset();
    const bool typing = ImGui::GetIO().WantTextInput;
    // A chord the editor leaves to the game is no hit, so its key isn't held from the game either (chordHeld)
    const auto hit = [&frame, gameHasKeyboard](const Action& action, const std::optional<Chord>& chord) {
        return chord && editorTakesChord(action.id, *chord, gameHasKeyboard, frame.canvasTextFocus) && pressed(*chord, action.repeats);
    };
    for (const auto& action : m_actions)
    {
        if (typing && !action.whileTyping)
            continue;
        const auto& chord = hit(action, action.chord) ? action.chord : action.alternate;
        if (!hit(action, chord))
            continue;
        m_heldKey = chord->key;
        if (canRun(action) && document.takesShortcut(action.id))
            trigger(action, frame);
        return;
    }
}

auto ActionRegistry::chordHeld() const -> bool
{
    return m_heldKey && ImGui::IsKeyDown(toImGui(*m_heldKey));
}
}
