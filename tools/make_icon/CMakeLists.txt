# aegis-make-icon: the build step that turns a game's icon (project.aegis's 'icon') into its Windows executables'
# .ico (aegis_add_game, cmake/AegisGame.cmake). A build-time tool: no game or engine library links it.
# Module scanning is enabled here because the tool lives outside the aegis/ scope that sets it.
set(CMAKE_CXX_SCAN_FOR_MODULES ON)

add_executable(aegis-make-icon make_icon.cpp)
target_link_libraries(aegis-make-icon PRIVATE stb-image)
