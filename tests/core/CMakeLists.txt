aegis_add_test(
    core
    SOURCES
        align.test.cpp
        file.test.cpp
        flags.test.cpp
        frame_clock.test.cpp
        job_system.test.cpp
        log.test.cpp
        match.test.cpp
        profiler.test.cpp
        text.test.cpp
        thread_check.test.cpp
    LIBS aegis-core aegis-test-support
)
