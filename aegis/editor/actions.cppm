export module aegis.editor:actions;
import std;
import aegis.editor.core;
import aegis.engine;

export namespace aegis::editor
{
/// @brief One thing the user can do, from a menu or a shortcut.
struct Action
{
    /// @brief Names it, like "file.save".
    std::string id;
    /// @brief What menus, tooltips and the command palette call it.
    std::string label;
    /// @brief The icon its command palette row shows (one of theme::icons); none shows the generic command icon.
    const char* icon{ nullptr };
    /// @brief The shortcut menus show; none for an action that has no key.
    std::optional<Chord> chord;
    /// @brief A second shortcut that menus don't show (Redo's Ctrl+Shift+Z).
    std::optional<Chord> alternate;
    /// @brief Whether holding the keys runs it again and again (Undo).
    bool repeats{ false };
    /// @brief Whether it creates, replaces or destroys a world (Play, New): it is queued and runs once every panel has
    ///        drawn (ActionRegistry::runDeferred), since a panel that keeps a world or registry across the call would
    ///        read a destroyed world.
    bool deferred{ false };
    /// @brief Whether its chord also runs while a text field has the keyboard (Save, the view toggles). Its chords must
    ///        be none a text field takes itself (isTextFieldChord); the edit actions keep it off, so a chord that
    ///        reaches the field never duplicates or deletes an entity instead.
    bool whileTyping{ false };
    /// @brief Whether it can run now; empty means always.
    std::function<bool()> enabled;
    std::function<void(FrameContext& frame)> run;
};

/// @brief The editor's actions, read by the menus and the shortcut handler, so a chord is written once and
///        shown as it is bound. The viewport's own keys (Q/W/E/R, F, WASD) are not actions: they depend on its focus.
class ActionRegistry
{
public:
    /// @brief Adds 'action'. Its id and chords must not be taken yet, nor, if it runs while typing, a text field's.
    void add(Action action);

    [[nodiscard]] auto find(std::string_view id) const -> const Action*;
    /// @brief Every action, in the order they were added (the shortcut table's).
    [[nodiscard]] auto actions() const -> std::span<const Action> { return m_actions; }
    /// @brief The action's chord as menus show it ("Ctrl+S"); empty if it has none.
    [[nodiscard]] auto shortcut(std::string_view id) const -> std::string;
    /// @brief "Label (Ctrl+S)", for a tooltip.
    [[nodiscard]] auto tooltip(std::string_view id) const -> std::string;

    /// @brief Runs the action 'id' if it can run now; a deferred one is queued for runDeferred instead.
    void run(std::string_view id, FrameContext& frame);
    /// @brief Runs the deferred actions queued since the last call, in order, each once and only if it can still run. The
    ///        shell calls it once per frame, after every panel has drawn; one they queue waits for the next call.
    void runDeferred(FrameContext& frame);

    /// @brief A menu item for the action: its label (or 'label') and shortcut, checked while 'checked' (a toggle),
    ///        disabled while it can't run; a click runs it (run).
    void menuItem(std::string_view id, FrameContext& frame, std::string_view label = {}, bool checked = false);
    /// @brief Runs the action whose chord was pressed this frame. While a text box has the keyboard only the actions
    ///        marked whileTyping run: the rest leave their keys to the field (it has its own undo). While
    ///        'gameHasKeyboard' only chords with a modifier run (hasModifier): plain keys are the game's; while a canvas of
    ///        the game also had the text focus (FrameContext::canvasTextFocus) only the play chords run, so its text field
    ///        gets Ctrl+C, Ctrl+V and the rest (editorTakesChord). While 'document' waits for an answer in its dialog, the
    ///        scene behind it gets none (SceneDocument::takesShortcut). A deferred action is queued (run).
    void handleShortcuts(FrameContext& frame, const SceneDocument& document, bool gameHasKeyboard = false);
    /// @brief Whether the key of the last chord pressed for an action, enabled or not, is still held: the game
    ///        doesn't see it until it is released.
    [[nodiscard]] auto chordHeld() const -> bool;

private:
    // Runs 'action', or queues it if it is deferred; it can run.
    void trigger(const Action& action, FrameContext& frame);

    std::vector<Action> m_actions;
    std::vector<std::size_t> m_queued; // Deferred actions, by index, until runDeferred
    std::optional<Key> m_heldKey;      // The last chord's, until released
};
}
