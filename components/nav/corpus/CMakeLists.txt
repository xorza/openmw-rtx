# A content's own tiles for a bench to build, which the game does not link.
openmw_add_library(
    openmw-nav-corpus
    DEPENDS
        openmw-components
        openmw-nav-tile
    PRIVATE_DEPENDS
        openmw-nav-types
    LINKS
        OpenSceneGraph::osg
    SOURCES
        tilecorpus.cpp
    HEADERS
        tilecorpus.hpp
)
