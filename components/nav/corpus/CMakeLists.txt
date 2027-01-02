# A content's own tiles for a bench to build, which the game does not link.
openmw_add_library(
    openmw-nav-corpus
    DEPENDS
        openmw-common-language
        openmw-nav-tile
        openmw-platform
        openmw-contentstore
    PRIVATE_DEPENDS
        openmw-disk
        openmw-common-bytes
        openmw-common-hash
        openmw-nav-types
    SOURCES
        tilecorpus.cpp
    HEADERS
        tilecorpus.hpp
)
