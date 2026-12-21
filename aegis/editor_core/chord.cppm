export module aegis.editor.core:chord;
import std;

export namespace aegis::editor
{
/// @brief A key a shortcut can use. The ImGui layer maps it to its own key.
enum class Key
{
    B,
    C,
    D,
    F,
    K,
    N,
    O,
    P,
    S,
    V,
    X,
    Y,
    Z,
    Delete,
    Space,
    F1,
    F2,
    F11,
};

/// @brief A key with the modifiers that must be held with it (exactly these: Ctrl+S is not Ctrl+Shift+S).
struct Chord
{
    Key key{ Key::S };
    bool ctrl{ false };
    bool shift{ false };
    bool alt{ false };

    [[nodiscard]] auto operator==(const Chord&) const -> bool = default;
};

/// @brief The chord as menus show it: "Ctrl+Shift+S", "Del", "F2", "Ctrl+Space".
[[nodiscard]] auto describe(const Chord& chord) -> std::string;

/// @brief Whether 'chord' holds Ctrl, Shift or Alt. While the game has the keyboard only these run in the editor; a
///        plain key (Del, F2, F) is the game's.
[[nodiscard]] constexpr auto hasModifier(const Chord& chord) -> bool
{
    return chord.ctrl || chord.shift || chord.alt;
}

/// @brief Whether the editor runs the action 'actionId' for 'chord' rather than leave the keys to a playing game.
///        While 'gameHasKeyboard' only chords with a modifier run (hasModifier), and while a canvas of the game had
///        the text focus last frame ('canvasTextFocus') only the play actions ("play." ids: Play/Stop, Pause, Step,
///        release the input) do, so the game's text field gets its Ctrl shortcuts. Without the game, every chord runs.
[[nodiscard]] constexpr auto editorTakesChord(std::string_view actionId, const Chord& chord, bool gameHasKeyboard, bool canvasTextFocus) -> bool
{
    if (!gameHasKeyboard)
        return true;
    return hasModifier(chord) && (!canvasTextFocus || actionId.starts_with("play."));
}

/// @brief Whether a text field takes 'chord' itself, so no shortcut that runs while one has the keyboard may use it:
///        a key without Ctrl and Alt that is no function key (typing, Del), any chord with Ctrl and Alt (AltGr types
///        characters on Windows), and Ctrl or Ctrl+Shift with X, C, V, Z, Y or Del (the keys of ImGui's text field list
///        that Key has; a key added to Key that the list names joins it).
[[nodiscard]] constexpr auto isTextFieldChord(const Chord& chord) -> bool
{
    const bool functionKey = chord.key == Key::F1 || chord.key == Key::F2 || chord.key == Key::F11;
    if (!chord.ctrl && !chord.alt)
        return !functionKey;
    if (chord.ctrl && chord.alt)
        return true;
    if (!chord.ctrl)
        return false;
    constexpr std::array textKeys{ Key::X, Key::C, Key::V, Key::Z, Key::Y, Key::Delete };
    return std::ranges::contains(textKeys, chord.key);
}
}
