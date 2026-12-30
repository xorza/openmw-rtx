# The tiles that were made, in memory and on disk.
openmw_rtx_library(
    openmw-nav-store
    DEPENDS
        openmw-components
        openmw-nav-tile
    PRIVATE_DEPENDS
        openmw-nav-types
    SOURCES
        navmeshtilescache.cpp
        tilekey.cpp
        tilestore.cpp
    HEADERS
        navmeshtilescache.hpp
        navmeshtilescachestats.hpp
        tilekey.hpp
        tilestore.hpp
)
