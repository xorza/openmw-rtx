include("${PROJECT_SOURCE_DIR}/cmake/Benchmarks.cmake")

openmw_add_benchmark(
    openmw_content_benchmark
    SOURCES
        main.cpp
        owncontent.cpp
    LINKS
        openmw-common-hash
        openmw-common-text
        openmw-components
        openmw-lib
        openmw-platform
        openmw-rtx-game
)
