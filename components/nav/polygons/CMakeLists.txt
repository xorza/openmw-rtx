# Recast's stages, a file each, moved here as they were from OpenMW's fork of it (extern/recastnavigation says what was
# changed). Their warnings are off until they are written in the tree's style.
add_library(Recast STATIC)
target_sources(
    Recast
    PRIVATE
        RecastAlloc.cpp
        RecastArea.cpp
        contours.cpp
        filters.cpp
        heightdetail.cpp
        openfield.cpp
        polygonmesh.cpp
        rasterize.cpp
        regions.cpp
        Recast.h
        RecastAlloc.h
)
target_compile_options(Recast PRIVATE $<IF:$<CXX_COMPILER_FRONTEND_VARIANT:MSVC>,/w,-w>)
target_include_directories(Recast SYSTEM PUBLIC .)
add_library(RecastNavigation::Recast ALIAS Recast)
