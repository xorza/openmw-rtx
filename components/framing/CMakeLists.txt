# Where a frame stands in a window, and how its size is chosen and spelled.
openmw_add_library(
    openmw-framing
    LINKS
        OpenSceneGraph::osg
    SOURCES
        display.cpp
        presentation.cpp
    HEADERS
        display.hpp
        presentation.hpp
)
