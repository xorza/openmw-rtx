# The tiles a walker's polygons stand in, joined and searched: Detour's, as OpenMW's fork has it
# (github.com/OpenMW/recastnavigation, branch `openmw-fixes`, at 03259f3287ff8330f0d66fcd98d022edddffaa97), written again
# with the same answers, over tiles that are never read from a file.
openmw_add_library(
    openmw-nav-graph
    DEPENDS
        openmw-nav-types
    PRIVATE_DEPENDS
        openmw-common-math
    LINKS
        glm::glm
        OpenSceneGraph::osg
    SOURCES
        graphsearch.cpp
        graphtile.cpp
        planegeometry.cpp
        searchnodes.cpp
        tilegraph.cpp
    HEADERS
        graphsearch.hpp
        graphtile.hpp
        planegeometry.hpp
        polygonref.hpp
        searchfilter.hpp
        searchnodes.hpp
        side.hpp
        tilegraph.hpp
)
