# Recast, Detour and their debug drawing, as OpenMW's fork has them (github.com/OpenMW/recastnavigation, branch
# `openmw-fixes`, at 03259f3287ff8330f0d66fcd98d022edddffaa97): each library's folder but for its CMakeLists.txt, and of
# DetourTileCache the one header the debug drawing includes.
#
# Changed here, so that no tile makes it do what is undefined (`NavTileMeshTest`, `NavTileBytesTest`, `NavRecastTest`):
# - a coordinate of the bounding volume tree is clamped before its cast (`dtQuantize`), and not after;
# - a polygon without detail triangles is measured by its outline, where it read a null pointer;
# - a face at a field's last voxel is left out (`rasterizeTri`), where its upper end wrapped to nought.
#
# Changed for speed, with the same output:
# - a triangle is cut to the columns without the coordinate each cut is done with, and not at all where it lies in one
#   (`rasterizeTri`), as in OursCodeur's change to OpenMW's fork (github.com/OpenMW/recastnavigation/pull/5). Its other
#   two parts, spans put in by the batch and an index of them for the ledges, are left out: they pay on tall columns, and
#   on the content's they cost 1 to 3%;
# - a compact field keeps which span lies on each side of each (`rcCompactHeightfield::neighbors`), and a polygon's
#   triangles what a distance to them is taken from, as in OursCodeur's github.com/OpenMW/recastnavigation/pull/6;
# - a height sample keeps its error while the triangle nearest to it stands, and is measured against the new triangles
#   alone (`DetailTriangles`), after Garland and Heckbert's "Fast Polygonal Approximation of Terrains and Height Fields".
#
# In the tree and not fetched, because the navigator's tiles are its output: `Nav::TileStore::sVersion` goes up with a
# change here that moves one (`DetourNavigatorTileVersionTest`). Zlib, License.txt, which an install carries.
add_library(Recast STATIC)
target_sources(
    Recast
    PRIVATE
        Recast/Source/Recast.cpp
        Recast/Source/RecastAlloc.cpp
        Recast/Source/RecastArea.cpp
        Recast/Source/RecastAssert.cpp
        Recast/Source/RecastContour.cpp
        Recast/Source/RecastFilter.cpp
        Recast/Source/RecastLayers.cpp
        Recast/Source/RecastMesh.cpp
        Recast/Source/RecastMeshDetail.cpp
        Recast/Source/RecastRasterization.cpp
        Recast/Source/RecastRegion.cpp
        Recast/Include/Recast.h
        Recast/Include/RecastAlloc.h
        Recast/Include/RecastAssert.h
)
add_library(Detour STATIC)
target_sources(
    Detour
    PRIVATE
        Detour/Source/DetourAlloc.cpp
        Detour/Source/DetourAssert.cpp
        Detour/Source/DetourCommon.cpp
        Detour/Source/DetourNavMesh.cpp
        Detour/Source/DetourNavMeshBuilder.cpp
        Detour/Source/DetourNavMeshQuery.cpp
        Detour/Source/DetourNode.cpp
        Detour/Include/DetourAlloc.h
        Detour/Include/DetourAssert.h
        Detour/Include/DetourCommon.h
        Detour/Include/DetourMath.h
        Detour/Include/DetourNavMesh.h
        Detour/Include/DetourNavMeshBuilder.h
        Detour/Include/DetourNavMeshQuery.h
        Detour/Include/DetourNode.h
        Detour/Include/DetourStatus.h
)
add_library(DebugUtils STATIC)
target_sources(
    DebugUtils
    PRIVATE
        DebugUtils/Source/DebugDraw.cpp
        DebugUtils/Source/DetourDebugDraw.cpp
        DebugUtils/Source/RecastDebugDraw.cpp
        DebugUtils/Source/RecastDump.cpp
        DebugUtils/Include/DebugDraw.h
        DebugUtils/Include/DetourDebugDraw.h
        DebugUtils/Include/RecastDebugDraw.h
        DebugUtils/Include/RecastDump.h
)
target_include_directories(DebugUtils SYSTEM PUBLIC DetourTileCache/Include)
target_link_libraries(DebugUtils PUBLIC Recast Detour)

foreach(library Recast Detour DebugUtils)
    add_library(RecastNavigation::${library} ALIAS ${library})
    target_include_directories(${library} SYSTEM PUBLIC ${library}/Include)
    target_compile_definitions(${library} PUBLIC RC_DISABLE_ASSERTS)
endforeach()
