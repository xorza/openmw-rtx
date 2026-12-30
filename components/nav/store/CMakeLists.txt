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
        navmeshtilestore.cpp
        tilekey.cpp
    HEADERS
        navmeshtilescache.hpp
        navmeshtilescachestats.hpp
        navmeshtilestore.hpp
        tilekey.hpp
)
