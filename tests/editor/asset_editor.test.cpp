#include <doctest/doctest.h>

import std;
import aegis.editor;

namespace
{
using aegis::editor::assetEditorLabel;
using aegis::editor::assetWindowTitle;
using aegis::editor::windowName;
}

TEST_SUITE("editor::assetEditorLabel")
{
    TEST_CASE("shows the icon and the file's name as written")
    {
        CHECK(assetEditorLabel("*i*", "Brushed_metal.material", false, 0x60d74f2e68ca9922) == "*i* Brushed_metal.material###Asset/60d74f2e68ca9922");
    }

    TEST_CASE("marks unsaved edits with a star and keeps the window's name")
    {
        const auto label = assetEditorLabel("i", "a.material", true, 0x2a);
        CHECK(label == "i a.material*###Asset/000000000000002a");
        CHECK(label.ends_with(windowName(assetWindowTitle(0x2a))));
    }

    TEST_CASE("shows a name with number signs in full")
    {
        CHECK(assetEditorLabel("i", "a#1.material", false, 0x2a) == "i a#1.material###Asset/000000000000002a");
        CHECK(assetEditorLabel("i", "a###b.material", true, 0x2a) == "i a# # #b.material*###Asset/000000000000002a");
    }
}
