# The sky's rules that the game, both its renderers and the ray tracer's core read: its clocks, its discs and its fades.
openmw_rtx_library(
    openmw-sky
    DEPENDS
        openmw-components
    SOURCES
        sundisc.cpp
        sunglarefader.cpp
        timeofday.cpp
    HEADERS
        moonstate.hpp
        skyclock.hpp
        sundisc.hpp
        sunglarefader.hpp
        timeofday.hpp
        vertexrules.hpp
)
