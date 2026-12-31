include_guard(GLOBAL)

# A bench of the fork's: a Google Benchmark binary, with the smoke run CTest gives each (`cmake/Tests.cmake`).
# `omw release micro <name>` measures `openmw_<name>_benchmark`.
function(openmw_add_benchmark target)
    cmake_parse_arguments(PARSE_ARGV 1 BENCH "" "" "SOURCES;LINKS")
    add_executable(${target} ${BENCH_SOURCES})
    target_link_libraries(
        ${target}
        PRIVATE
            benchmark::benchmark
            ${BENCH_LINKS}
    )
    set_property(
        GLOBAL
        APPEND
        PROPERTY
            OPENMW_BENCHMARKS
                ${target}
    )
endfunction()
