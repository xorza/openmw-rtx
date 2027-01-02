# **Who reads the board while the game runs** (`docs/vitals.md`): the machine's own figures, a sample a second, the log.
openmw_add_library(
    openmw-vitals-watch
    DEPENDS
        openmw-threads
        openmw-vitals
    PRIVATE_DEPENDS
        openmw-debug
        openmw-platform
    SOURCES
        machine.cpp
        teller.cpp
        watch.cpp
    HEADERS
        machine.hpp
        teller.hpp
        watch.hpp
)
