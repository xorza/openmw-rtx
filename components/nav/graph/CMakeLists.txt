# Detour, moved here as it was from OpenMW's fork of it (extern/recastnavigation says what was changed). Its warnings are
# off until it is written in the tree's style.
add_library(Detour STATIC)
target_sources(
    Detour
    PRIVATE
        DetourAlloc.cpp
        DetourCommon.cpp
        DetourNode.cpp
        graphsearch.cpp
        graphtile.cpp
        tilegraph.cpp
        DetourAlloc.h
        DetourCommon.h
        DetourMath.h
        DetourNavMesh.h
        DetourNavMeshBuilder.h
        DetourNavMeshQuery.h
        DetourNode.h
        DetourStatus.h
)
target_compile_options(Detour PRIVATE $<IF:$<CXX_COMPILER_FRONTEND_VARIANT:MSVC>,/w,-w>)
target_include_directories(Detour SYSTEM PUBLIC .)
add_library(RecastNavigation::Detour ALIAS Detour)
