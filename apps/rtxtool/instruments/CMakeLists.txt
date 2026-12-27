openmw_rtx_library(
    openmw-rtxtool-instruments
    DEPENDS
        openmw-components
        openmw-rtx-shaders
        openmw-rtx-common
        openmw-rtx-options
        openmw-rtx-containers
        openmw-rtx-renderer
    PRIVATE_DEPENDS
        openmw-rtx-image
        openmw-rtx-scene
    SOURCES
        amdgpu.cpp
        cardwatch.cpp
        digest.cpp
        drivercache.cpp
        filewriter.cpp
        framehashes.cpp
        frametimes.cpp
        gpuclock.cpp
        jsontext.cpp
        nvml.cpp
        perfcontrol.cpp
        png.cpp
        reportfile.cpp
        resourcecaches.cpp
        scenedigest.cpp
        threadcounters.cpp
    HEADERS
        amdgpu.hpp
        cardsample.hpp
        cardwatch.hpp
        digest.hpp
        drivercache.hpp
        filewriter.hpp
        framehashes.hpp
        frametimes.hpp
        gpuclock.hpp
        jsontext.hpp
        numberof.hpp
        nvml.hpp
        perfcontrol.hpp
        png.hpp
        reportfile.hpp
        resourcecaches.hpp
        scenedigest.hpp
        threadcounters.hpp
)

# The processor's counters of a thread are Linux's `perf_event_open`; no other system gives a
# process its own, and reads none.
if(LINUX)
    target_sources(openmw-rtxtool-instruments PRIVATE threadcounterslinux.cpp)
else()
    target_sources(openmw-rtxtool-instruments PRIVATE threadcountersnone.cpp)
endif()
