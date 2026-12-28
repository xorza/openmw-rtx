# **How many programs link at once**: as many as the machine's memory holds of what one link of this build takes,
# never fewer than one, as LLVM bounds its own (`LLVM_PARALLEL_LINK_JOBS`). Compiles keep every core; it is at a
# build's end that its programs' links run together, and a 28 GB box with 16 threads linking every release program
# at once swapped until it answered nothing. Each figure is the most one program's link was measured to take — the
# game, the harness, the tests or the CS — with a margin over it:
#
# - MSVC's `link.exe`: 9.9 GB resident in release, where 7.2 GB private was measured before (three release links of
#   `./omw gate` held 9.9, 9.5 and 6.5 GB together on 28 GB, 2026-11-13, and the run was stopped for memory), and
#   5.5 GB in debug, held at 12 GB, as the configuration is no question a configure asks (`docs/build.md`); under
#   link-time code generation, 14.9 GB private, at 16 GB.
# - lld: 3.7 GB resident under ThinLTO, 2.9 GB of it anonymous, held at 5 GB; 1.4 GB otherwise, sanitized or not,
#   0.36 GB of it anonymous, at 2 GB, where mold took 4.5 GB anonymous a sanitized link.
cmake_host_system_information(RESULT openmw_memory_mib QUERY TOTAL_PHYSICAL_MEMORY)
if(MSVC)
    if(CMAKE_INTERPROCEDURAL_OPTIMIZATION)
        set(openmw_link_mib 16384)
    else()
        set(openmw_link_mib 12288)
    endif()
elseif(CMAKE_INTERPROCEDURAL_OPTIMIZATION)
    set(openmw_link_mib 5120)
else()
    set(openmw_link_mib 2048)
endif()
math(EXPR openmw_links "${openmw_memory_mib} / ${openmw_link_mib}")
if(openmw_links LESS 1)
    set(openmw_links 1)
endif()
message(STATUS "Links at once: ${openmw_links}, of ${openmw_memory_mib} MiB at ${openmw_link_mib} MiB a link")
set(CMAKE_JOB_POOLS "link=${openmw_links}")
set(CMAKE_JOB_POOL_LINK link)

# **No library links itself through others**: CMake lets static libraries link in a circle, and then nothing says which
# of them a file may reach.
set_property(
    GLOBAL
    PROPERTY
        GLOBAL_DEPENDS_NO_CYCLES
            ON
)

# **A Qt target's moc and uic wait on nothing its target links** (`AUTOGEN_ORIGIN_DEPENDS`), where by default they
# wait on every library of the game: what they read is the target's own headers and forms, and no library writes a
# header one of them includes (Ninja's graph names none but SDL's own Wayland protocols). Its objects still wait on
# what their libraries generate, as every target's do. A lint, which builds the headers the sources read and none
# of their objects (`omw tidy`), built 1,184 objects for them.
set(CMAKE_AUTOGEN_ORIGIN_DEPENDS OFF)
