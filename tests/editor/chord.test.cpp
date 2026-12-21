#include <doctest/doctest.h>

import std;
import aegis.editor.core;

namespace
{
using aegis::editor::Chord;
using aegis::editor::Key;
}

TEST_SUITE("editor::Chord")
{
    TEST_CASE("describes the modifiers in a fixed order before the key")
    {
        CHECK(describe(Chord{ .key = Key::S, .ctrl = true }) == "Ctrl+S");
        CHECK(describe(Chord{ .key = Key::B, .ctrl = true }) == "Ctrl+B");
        CHECK(describe(Chord{ .key = Key::K, .ctrl = true }) == "Ctrl+K");
        CHECK(describe(Chord{ .key = Key::S, .ctrl = true, .shift = true }) == "Ctrl+Shift+S");
        CHECK(describe(Chord{ .key = Key::P, .ctrl = true, .alt = true }) == "Ctrl+Alt+P");
    }

    TEST_CASE("describes keys without modifiers by their name")
    {
        CHECK(describe(Chord{ .key = Key::Delete }) == "Del");
        CHECK(describe(Chord{ .key = Key::F1, .shift = true }) == "Shift+F1");
        CHECK(describe(Chord{ .key = Key::F2 }) == "F2");
        CHECK(describe(Chord{ .key = Key::F }) == "F");
        CHECK(describe(Chord{ .key = Key::Space, .ctrl = true, .shift = true }) == "Ctrl+Shift+Space");
    }

    TEST_CASE("chords with different modifiers are different")
    {
        CHECK(Chord{ .key = Key::S, .ctrl = true } == Chord{ .key = Key::S, .ctrl = true });
        CHECK_FALSE(Chord{ .key = Key::S, .ctrl = true } == Chord{ .key = Key::S, .ctrl = true, .shift = true });
    }

    TEST_CASE("a chord with Ctrl, Shift or Alt has a modifier")
    {
        CHECK(hasModifier(Chord{ .key = Key::P, .ctrl = true }));
        CHECK(hasModifier(Chord{ .key = Key::F1, .shift = true }));
        CHECK(hasModifier(Chord{ .key = Key::P, .alt = true }));
    }

    TEST_CASE("a plain key has no modifier")
    {
        CHECK_FALSE(hasModifier(Chord{ .key = Key::Delete }));
        CHECK_FALSE(hasModifier(Chord{ .key = Key::F }));
    }

    TEST_CASE("while a game's text field has the focus in play only the play chords are the editor's")
    {
        const std::array<std::pair<std::string_view, Chord>, 4> edits{ {
            { "edit.copy", Chord{ .key = Key::C, .ctrl = true } },
            { "edit.paste", Chord{ .key = Key::V, .ctrl = true } },
            { "edit.undo", Chord{ .key = Key::Z, .ctrl = true } },
            { "file.save", Chord{ .key = Key::S, .ctrl = true } },
        } };
        for (const auto& [id, chord] : edits)
        {
            CAPTURE(id);
            CHECK_FALSE(editorTakesChord(id, chord, true, true));
        }
        const std::array<std::pair<std::string_view, Chord>, 4> plays{ {
            { "play.toggle", Chord{ .key = Key::P, .ctrl = true } },
            { "play.pause", Chord{ .key = Key::P, .ctrl = true, .shift = true } },
            { "play.step", Chord{ .key = Key::P, .ctrl = true, .alt = true } },
            { "play.release", Chord{ .key = Key::F1, .shift = true } },
        } };
        for (const auto& [id, chord] : plays)
        {
            CAPTURE(id);
            CHECK(editorTakesChord(id, chord, true, true));
        }
    }

    TEST_CASE("without a game's text focus the game keeps only plain keys from the editor")
    {
        // Ctrl chords run beside the game, plain keys are the game's, and without the game every chord runs
        for (const auto& [id, chord] : { std::pair{ "edit.copy", Chord{ .key = Key::C, .ctrl = true } },
                 std::pair{ "file.save", Chord{ .key = Key::S, .ctrl = true } },
                 std::pair{ "play.toggle", Chord{ .key = Key::P, .ctrl = true } },
                 std::pair{ "play.release", Chord{ .key = Key::F1, .shift = true } } })
        {
            CAPTURE(id);
            CHECK(editorTakesChord(id, chord, true, false));
            CHECK(editorTakesChord(id, chord, false, false));
        }
        for (const auto& [id, chord] : { std::pair{ "edit.delete", Chord{ .key = Key::Delete } }, std::pair{ "edit.rename", Chord{ .key = Key::F2 } } })
        {
            CAPTURE(id);
            CHECK_FALSE(editorTakesChord(id, chord, true, false));
            CHECK(editorTakesChord(id, chord, false, false));
        }
    }

    TEST_CASE("a canvas's text focus without the game having the keyboard changes nothing")
    {
        // The text focus is the play world's; while the editor keeps the keyboard every chord is its own
        CHECK(editorTakesChord("edit.copy", Chord{ .key = Key::C, .ctrl = true }, false, true));
        CHECK(editorTakesChord("edit.delete", Chord{ .key = Key::Delete }, false, true));
    }

    TEST_CASE("a text field takes typing, Del and its own Ctrl shortcuts")
    {
        CHECK(isTextFieldChord(Chord{ .key = Key::F }));
        CHECK(isTextFieldChord(Chord{ .key = Key::S, .shift = true }));
        CHECK(isTextFieldChord(Chord{ .key = Key::Space }));
        CHECK(isTextFieldChord(Chord{ .key = Key::Delete }));
        CHECK(isTextFieldChord(Chord{ .key = Key::Delete, .shift = true }));
        for (const auto key : { Key::X, Key::C, Key::V, Key::Z, Key::Y, Key::Delete })
        {
            CAPTURE(describe(Chord{ .key = key, .ctrl = true }));
            CHECK(isTextFieldChord(Chord{ .key = key, .ctrl = true }));
            CHECK(isTextFieldChord(Chord{ .key = key, .ctrl = true, .shift = true }));
        }
    }

    TEST_CASE("a text field takes chords with Ctrl and Alt, which AltGr sends")
    {
        CHECK(isTextFieldChord(Chord{ .key = Key::P, .ctrl = true, .alt = true }));
        CHECK(isTextFieldChord(Chord{ .key = Key::F11, .ctrl = true, .alt = true }));
    }

    TEST_CASE("a text field leaves other Ctrl chords and function keys to the shortcuts")
    {
        CHECK_FALSE(isTextFieldChord(Chord{ .key = Key::S, .ctrl = true }));
        CHECK_FALSE(isTextFieldChord(Chord{ .key = Key::S, .ctrl = true, .shift = true }));
        CHECK_FALSE(isTextFieldChord(Chord{ .key = Key::K, .ctrl = true }));
        CHECK_FALSE(isTextFieldChord(Chord{ .key = Key::P, .ctrl = true }));
        CHECK_FALSE(isTextFieldChord(Chord{ .key = Key::Space, .ctrl = true }));
        CHECK_FALSE(isTextFieldChord(Chord{ .key = Key::F11 }));
        CHECK_FALSE(isTextFieldChord(Chord{ .key = Key::F1, .shift = true }));
    }
}
