# From solid voxels to the polygons a walker of one size has on them, a stage a file: Recast's, as OpenMW's fork has it
# (github.com/OpenMW/recastnavigation, branch `openmw-fixes`, at 03259f3287ff8330f0d66fcd98d022edddffaa97), written again
# with the same output but where `docs/navigator.md` says otherwise. Two of its ways are from OursCodeur's changes to
# that fork: a triangle is cut to its columns with little copying (pull/5), and what lies past each side of a floor is
# kept (pull/6). `heightdetail` holds a sample's error while the triangle nearest to it stands, after Garland and
# Heckbert's "Fast Polygonal Approximation of Terrains and Height Fields".
#
# The navigator's tiles are its output: `Nav::TileStore::sVersion` goes up with a change that moves one
# (`DetourNavigatorTileVersionTest`).
openmw_add_library(
    openmw-nav-polygons
    DEPENDS
        openmw-common-bytes
        openmw-nav-types
    PRIVATE_DEPENDS
        openmw-debug
    LINKS
        glm::glm
    SOURCES
        contours.cpp
        cornergeometry.cpp
        delaunay.cpp
        heightdetail.cpp
        openfield.cpp
        polygonmesh.cpp
        rasterize.cpp
        regions.cpp
        solidbuilder.cpp
    HEADERS
        contours.hpp
        cornergeometry.hpp
        delaunay.hpp
        directions.hpp
        fulllayers.hpp
        heightdetail.hpp
        openfield.hpp
        polygonmesh.hpp
        rasterize.hpp
        regions.hpp
        solidbuilder.hpp
        solidfield.hpp
        solidoverlay.hpp
)
