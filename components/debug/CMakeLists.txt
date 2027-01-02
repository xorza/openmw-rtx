# The log, and the time a frame took.
openmw_add_library(
    openmw-debug
    DEPENDS
        openmw-common-locking
    UPSTREAM
    PRIVATE_DEPENDS
        openmw-common-text
    SOURCES
        debuglog.cpp
        logbuffer.cpp
    HEADERS
        debuglog.hpp
        framestats.hpp
        logbuffer.hpp
        longeststage.hpp
)
