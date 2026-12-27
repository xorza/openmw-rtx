# The harness: a library a folder (`cmake/RtxLibraries.cmake`), which knows no engine, so `components-tests` links them
# without one, and one executable that links the game.

openmw_rtx_library(
    openmw-rtxtool-instruments
    FOLDER apps/rtxtool/instruments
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
        instruments/amdgpu.cpp
        instruments/cardwatch.cpp
        instruments/digest.cpp
        instruments/drivercache.cpp
        instruments/filewriter.cpp
        instruments/framehashes.cpp
        instruments/frametimes.cpp
        instruments/gpuclock.cpp
        instruments/jsontext.cpp
        instruments/nvml.cpp
        instruments/perfcontrol.cpp
        instruments/png.cpp
        instruments/reportfile.cpp
        instruments/resourcecaches.cpp
        instruments/scenedigest.cpp
        instruments/threadcounters.cpp
    HEADERS
        instruments/amdgpu.hpp
        instruments/cardsample.hpp
        instruments/cardwatch.hpp
        instruments/digest.hpp
        instruments/drivercache.hpp
        instruments/filewriter.hpp
        instruments/framehashes.hpp
        instruments/frametimes.hpp
        instruments/gpuclock.hpp
        instruments/jsontext.hpp
        instruments/numberof.hpp
        instruments/nvml.hpp
        instruments/perfcontrol.hpp
        instruments/png.hpp
        instruments/reportfile.hpp
        instruments/resourcecaches.hpp
        instruments/scenedigest.hpp
        instruments/threadcounters.hpp
)

# The processor's counters of a thread are Linux's `perf_event_open`; no other system gives a
# process its own, and reads none.
if(LINUX)
    target_sources(openmw-rtxtool-instruments PRIVATE instruments/threadcounterslinux.cpp)
else()
    target_sources(openmw-rtxtool-instruments PRIVATE instruments/threadcountersnone.cpp)
endif()

openmw_rtx_library(
    openmw-rtxtool-model
    FOLDER apps/rtxtool/model
    DEPENDS
        openmw-components
        openmw-rtx-shaders
        openmw-rtx-options
        openmw-rtx-scene
        openmw-rtx-frame
        openmw-rtx-world
        openmw-rtx-preprocess-passkit
        openmw-rtx-residency
        openmw-rtx-renderer
        openmw-rtx-mirror-cells
        openmw-rtx-run
        openmw-rtxtool-instruments
    PRIVATE_DEPENDS
        openmw-rtx-common
        openmw-rtx-image
        openmw-rtx-mirror-reading
        openmw-rtx-mirror-cells-read
    SOURCES
        model/benchrun.cpp
        model/benchspec.cpp
        model/blockfile.cpp
        model/camerapath.cpp
        model/cameratrack.cpp
        model/counters.cpp
        model/cruise.cpp
        model/expectations.cpp
        model/film.cpp
        model/finding.cpp
        model/findingkind.cpp
        model/heapdescription.cpp
        model/hourdescription.cpp
        model/legselection.cpp
        model/logtally.cpp
        model/longestframes.cpp
        model/measurewindow.cpp
        model/pictureshelf.cpp
        model/place.cpp
        model/placefigures.cpp
        model/placereport.cpp
        model/premises.cpp
        model/recordline.cpp
        model/runphase.cpp
        model/runrecord.cpp
        model/scenereport.cpp
        model/skycrossing.cpp
        model/stopdescription.cpp
        model/tour.cpp
        model/tourwatch.cpp
        model/viewfile.cpp
    HEADERS
        model/benchrun.hpp
        model/benchspec.hpp
        model/blockfile.hpp
        model/camerapath.hpp
        model/cameratrack.hpp
        model/counters.hpp
        model/cruise.hpp
        model/exitstatus.hpp
        model/expectations.hpp
        model/film.hpp
        model/finding.hpp
        model/findingkind.hpp
        model/frameuse.hpp
        model/heapdescription.hpp
        model/hourdescription.hpp
        model/legselection.hpp
        model/linerefused.hpp
        model/logtally.hpp
        model/longestframes.hpp
        model/longestkept.hpp
        model/measurewindow.hpp
        model/pictureshelf.hpp
        model/place.hpp
        model/placefigures.hpp
        model/placereport.hpp
        model/premises.hpp
        model/recordline.hpp
        model/residencymost.hpp
        model/runidentity.hpp
        model/runphase.hpp
        model/runpurpose.hpp
        model/runrecord.hpp
        model/scenereport.hpp
        model/skycrossing.hpp
        model/stopdescription.hpp
        model/tour.hpp
        model/tourwatch.hpp
        model/viewfile.hpp
)

openmw_rtx_library(
    openmw-rtxtool-pictures
    FOLDER apps/rtxtool/pictures
    DEPENDS
        openmw-components
        openmw-rtx-shaders
        openmw-rtx-frame
        openmw-rtxtool-instruments
        openmw-rtxtool-model
    PRIVATE_DEPENDS
        openmw-rtx-image
    SOURCES
        pictures/compare.cpp
        pictures/noise.cpp
        pictures/picturemean.cpp
    HEADERS
        pictures/compare.hpp
        pictures/noise.hpp
        pictures/picturemean.hpp
)

openmw_rtx_library(
    openmw-rtxtool-line
    FOLDER apps/rtxtool/line
    DEPENDS
        openmw-components
        openmw-rtx-common
        openmw-rtx-options
        openmw-rtx-frame
        openmw-rtx-world
        openmw-rtx-renderer
        openmw-rtx-spirv
        openmw-rtx-run
        openmw-rtxtool-instruments
        openmw-rtxtool-model
        openmw-rtxtool-pictures
    PRIVATE_DEPENDS
        openmw-rtx-shaders
        openmw-rtx-mirror-cells-read
        openmw-rtx-vulkan
    LINKS
        Boost::program_options
    SOURCES
        line/framed.cpp
        line/harnessfolder.cpp
        line/options.cpp
        line/plans.cpp
        line/runfolder.cpp
        line/verbs.cpp
    HEADERS
        line/framed.hpp
        line/harnessfolder.hpp
        line/numbervalue.hpp
        line/options.hpp
        line/plans.hpp
        line/runfolder.hpp
        line/toolline.hpp
        line/verbs.hpp
)

openmw_rtx_library(
    openmw-rtxtool-window
    FOLDER apps/rtxtool/window
    DEPENDS
        openmw-components
    PRIVATE_DEPENDS
        openmw-rtx-renderer
        openmw-rtx-run
        openmw-rtxtool-instruments
        openmw-rtxtool-model
    PRIVATE_LINKS
        SDL3::SDL3
    SOURCES
        window/homekey.cpp
        window/skykeys.cpp
    HEADERS
        window/homekey.hpp
        window/keyedge.hpp
        window/skykeys.hpp
)

# Named viewpoints and the suites that visit them, in the harness's folder (`RTX_HARNESS_DIR`).
set(RTX_VIEWS_FILE views.cfg)
set(RTX_SUITES_FILE benches.cfg)
foreach(file IN ITEMS ${RTX_VIEWS_FILE} ${RTX_SUITES_FILE})
    configure_file("${PROJECT_SOURCE_DIR}/files/rtx/${file}" "${RTX_HARNESS_DIR}/${file}" COPYONLY)
endforeach()

# What each content is known to meet on a tour, by its name (`--expected`).
set(RTX_EXPECTED_FOLDER expected)
foreach(content IN ITEMS mfr pbr)
    configure_file(
        "${PROJECT_SOURCE_DIR}/files/rtx/expected/${content}.cfg"
        "${RTX_HARNESS_DIR}/${RTX_EXPECTED_FOLDER}/${content}.cfg"
        COPYONLY
    )
endforeach()

# The keys a watched run answers to, as the harness's own data directory: `hosted.cpp` adds it
# wherever there is a window, and the played game never does.
set(RTX_KEYS_FOLDER vfs)
foreach(file IN ITEMS rtxtool.omwscripts scripts/rtx/hour.lua scripts/rtx/keys.lua scripts/rtx/sky.lua)
    configure_file(
        "${PROJECT_SOURCE_DIR}/files/rtx/vfs/${file}"
        "${RTX_HARNESS_DIR}/${RTX_KEYS_FOLDER}/${file}"
        COPYONLY
    )
endforeach()

target_compile_definitions(
    openmw-rtxtool-line
    PRIVATE
        OPENMW_RTX_HARNESS_DIR="${RTX_HARNESS_DIR}"
        OPENMW_RTX_VIEWS_FILE="${RTX_HARNESS_DIR}/${RTX_VIEWS_FILE}"
        OPENMW_RTX_SUITES_FILE="${RTX_HARNESS_DIR}/${RTX_SUITES_FILE}"
        OPENMW_RTX_KEYS_DIR="${RTX_HARNESS_DIR}/${RTX_KEYS_FOLDER}"
        OPENMW_RTX_EXPECTED_DIR="${RTX_HARNESS_DIR}/${RTX_EXPECTED_FOLDER}"
        OPENMW_RTX_SPIRV_DIR="${RTX_SPIRV_DIR}"
        OPENMW_RTX_SPIRV_SOURCE_DIR="${RTX_SPIRV_SOURCE_DIR}"
        OPENMW_RTX_SPIRV_CENSUS_DIR="${RTX_SPIRV_CENSUS_DIR}"
        OPENMW_RTX_SPIRV_CENSUS_SOURCE_DIR="${RTX_SPIRV_CENSUS_SOURCE_DIR}"
)

# The harness links the game, so a picture taken here is the picture played. Only the executable
# links it, so the hosted files are built here.
add_executable(openmw-rtxtool main.cpp)
target_sources(
    openmw-rtxtool
    PRIVATE
        hosted/cameradriver.cpp
        hosted/checks.cpp
        hosted/hosted.cpp
        hosted/measurer.cpp
        hosted/memorykey.cpp
        hosted/session.cpp
        hosted/stager.cpp
        hosted/standingnote.cpp
        hosted/stopwriter.cpp
        hosted/worldmap.cpp
        hosted/worldwatch.cpp
    PRIVATE
        FILE_SET HEADERS
            BASE_DIRS
                "${PROJECT_SOURCE_DIR}"
            FILES
                hosted/cameradriver.hpp
                hosted/checks.hpp
                hosted/hosted.hpp
                hosted/measurer.hpp
                hosted/memorykey.hpp
                hosted/session.hpp
                hosted/stager.hpp
                hosted/standingnote.hpp
                hosted/stopwriter.hpp
                hosted/worldmap.hpp
                hosted/worldwatch.hpp
)

set(hosted_depends
    openmw-lib
    openmw-components
    openmw-rtx-common
    openmw-rtx-options
    openmw-rtx-containers
    openmw-rtx-scene
    openmw-rtx-frame
    openmw-rtx-world
    openmw-rtx-preprocess-passkit
    openmw-rtx-residency
    openmw-rtx-renderer
    openmw-rtx-mirror-reading
    openmw-rtx-mirror-cells-read
    openmw-rtx-mirror-cells
    openmw-rtx-vulkan
    openmw-rtx-run
    openmw-rtx-game-world
    openmw-rtx-game-view
    openmw-rtx-game
    openmw-rtxtool-instruments
    openmw-rtxtool-model
    openmw-rtxtool-pictures
    openmw-rtxtool-line
    openmw-rtxtool-window
)
target_link_libraries(openmw-rtxtool PRIVATE ${hosted_depends})
openmw_rtx_record_library(openmw-rtxtool apps/rtxtool ${hosted_depends})

if(WIN32)
    target_sources(openmw-rtxtool PRIVATE openmw-rtxtool.manifest)
endif()
