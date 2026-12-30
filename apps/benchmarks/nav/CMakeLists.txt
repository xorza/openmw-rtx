add_executable(openmw_nav_navmeshtilescache_benchmark navmeshtilescache.cpp)
target_link_libraries(
    openmw_nav_navmeshtilescache_benchmark
    PRIVATE
        benchmark::benchmark
        openmw-components
        openmw-nav-store
)

add_executable(openmw_nav_queries_benchmark queries.cpp)
target_link_libraries(
    openmw_nav_queries_benchmark
    PRIVATE
        benchmark::benchmark
        openmw-components
        openmw-nav-mesh
)

add_executable(openmw_nav_tilebuild_benchmark tilebuild.cpp)
target_link_libraries(
    openmw_nav_tilebuild_benchmark
    PRIVATE
        benchmark::benchmark
        openmw-components
        openmw-nav-store
)
