# A game outside the engine's repository, as docs/adr/0019-engine-is-a-subproject.md has it: it builds the engine as a
# subproject and calls aegis_add_game. CI's `Subproject (linux)` job configures it in Release and Shipping and builds
# Sub in Release, so a change that breaks such a project fails there (tests/README.md, "What CI covers").
cmake_minimum_required(VERSION 4.5)

project(AegisSubproject)

set(AEGIS_ENGINE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../.." CACHE PATH "The engine's source folder")

# Right after project(): the engine's build types, their flags and the C++ runtime hold for this project's targets too
include("${AEGIS_ENGINE_DIR}/cmake/AegisBuildTypes.cmake")

add_subdirectory("${AEGIS_ENGINE_DIR}" engine)

# After the engine: aegis_add_game reads what its folders define
aegis_add_game(Sub SOURCES game.cpp PROJECT project)
