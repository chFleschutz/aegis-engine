export module aegis.serialize:theme;
import std;
import aegis.ui;
import :error;

// Theme files (`.theme`, docs/adr/0016-own-retained-ui-for-games-and-editor.md):
//
//     {
//       "type": "Theme",
//       "id": "3c5e7a9b1d2f4608",
//       "version": 1,
//       "types": {
//         "Label": {
//           "normal": {
//             "colors": { "fontColor": [0.9, 0.9, 0.9, 1] },
//             "constants": { "outlineSize": 1 },
//             "font": "08e3f5b6a1c47d29",
//             "fontSize": 18
//           },
//           "hover": { "colors": { "fontColor": [1, 1, 1, 1] } }
//         },
//         "TitleLabel": {
//           "base": "Label",
//           "normal": {
//             "styleBoxes": {
//               "panel": { "kind": "flat", "fillColor": [0, 0, 0, 0.8], "cornerRadius": [4, 4, 4, 4], ... }
//             }
//           }
//         }
//       }
//     }
//
// - "types" holds one entry per control type or theme variation, by name. A variation names the entry it falls back
//   to in "base"; without one it falls back to the type of the control that picks it. A chain of bases that comes back
//   to an entry is an error.
// - An entry holds the properties of each state ("normal", "hover", "pressed", "disabled", "focused"), each optional.
//   A state holds "colors" (linear, 4 numbers), "constants" (numbers), "font" (a font's asset ID), "fontSize" and
//   "styleBoxes" by name, each optional.
// - A style box is "kind": "flat", with "fillColor", "cornerRadius" (top left, top right, bottom right, bottom left),
//   "borderWidth", "borderColor", "shadowColor", "shadowSize", "shadowOffset" and "contentMargins" (left, top, right,
//   bottom), or "kind": "texture", with "texture" (an asset ID, or null for none), "sliceMargins", "tint" and
//   "contentMargins". Members left out keep their defaults.
// - The writer emits entries sorted by name, states, properties and style box members in the order above and leaves
//   out what is empty, so reading and writing a file it wrote gives the same bytes.
export namespace aegis::serialize
{
inline constexpr std::uint32_t themeVersion = 1;

// A theme asset as its file holds it. Its font and texture references carry their IDs only: whoever loads the theme
// resolves them.
struct ThemeFile
{
    std::uint64_t id{ 0 };
    ui::Theme theme;
};

// Reads a theme file and checks its layout, every value's shape and that no chain of bases loops. Errors carry their
// line.
[[nodiscard]] auto parseTheme(std::string_view text) -> std::expected<ThemeFile, Error>;

// The file of `theme`: the same input gives the same bytes.
[[nodiscard]] auto writeTheme(const ThemeFile& theme) -> std::string;
}
