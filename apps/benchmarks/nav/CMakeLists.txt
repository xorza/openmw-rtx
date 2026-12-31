include("${PROJECT_SOURCE_DIR}/cmake/Benchmarks.cmake")

openmw_add_benchmark(
    openmw_nav_benchmark
    SOURCES
        main.cpp
        queries.cpp
        scene.cpp
        store.cpp
        tilebuild.cpp
        workload.cpp
    LINKS
        openmw-components
        openmw-nav
        openmw-nav-corpus
)
