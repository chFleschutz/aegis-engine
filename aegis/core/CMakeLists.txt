add_library(aegis-core STATIC)
add_library(Aegis::Core ALIAS aegis-core)

# flags.h (AEGIS_FLAGS) is included as <aegis/core/flags.h>.
target_include_directories(aegis-core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/../..)

target_sources(
    aegis-core
    PUBLIC
        FILE_SET CXX_MODULES
            FILES
                core.cppm
                align.cppm
                file.cppm
                flags.cppm
                frame_clock.cppm
                job_system.cppm
                log.cppm
                match.cppm
                profiler.cppm
                text.cppm
                thread_check.cppm
    PRIVATE file.cpp job_system.cpp log.cpp
)

# enkiTS stays in job_system.cpp: no module interface names it.
target_link_libraries(aegis-core PRIVATE enkits)
