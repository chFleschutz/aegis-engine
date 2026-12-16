# A game uses the engine as a subproject

Decided 2026-12-14, see [`docs/asset-system.md`](../asset-system.md) ("Project layout").

A game outside this repository builds the engine from source as a CMake subproject: a submodule at
`engine/` (the recommended path), `FetchContent`, or a checkout named by `AEGIS_ENGINE_DIR`. Its
`CMakeLists.txt` adds the engine, then calls `aegis_add_game`, which builds the game's executables
and, in a Shipping build, its install rules (`cmake --install` lays out one folder per game,
[`games/README.md`](../../games/README.md) "Shipping a game"). The engine installs nothing else: no
headers, libraries or CMake package.

Why: the editor links the game module ([`0007-engine-hosts-the-game.md`](0007-engine-hosts-the-game.md)),
so a prebuilt, installed editor can't load a game's types until game modules are DLLs, and an
installed package of C++ modules ships interfaces whose BMIs the consumer rebuilds with its own
compiler and flags anyway. A submodule also pins the exact engine version, so `project.aegis`'s
engine version becomes a check rather than a constraint to resolve. An installed
`find_package(Aegis)` package, defining the same `Aegis::Engine`, waits for DLL game modules.
→ [#751](https://github.com/chFleschutz/aegis-engine/issues/751).

This answers the question [`0011-subproject-safe-paths.md`](0011-subproject-safe-paths.md) and
[`0007-engine-hosts-the-game.md`](0007-engine-hosts-the-game.md) left to the export step
([#134](https://github.com/chFleschutz/aegis-engine/issues/134)).
