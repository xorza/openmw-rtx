# The harness: a library the tests reach into, and one executable that links the game.

add_library(openmw-rtxtool-lib STATIC)
target_sources(
    openmw-rtxtool-lib
    PRIVATE
        pictures/compare.cpp
        line/framed.cpp
        line/harnessfolder.cpp
        window/homekey.cpp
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
        model/benchrun.cpp
        model/benchspec.cpp
        model/blockfile.cpp
        model/camerapath.cpp
        model/cameratrack.cpp
        model/counters.cpp
        model/cruise.cpp
        model/film.cpp
        model/expectations.cpp
        model/finding.cpp
        model/findingkind.cpp
        model/heapdescription.cpp
        model/hourdescription.cpp
        model/logtally.cpp
        model/legselection.cpp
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
        pictures/noise.cpp
        line/options.cpp
        pictures/picturemean.cpp
        line/plans.cpp
        line/runfolder.cpp
        window/skykeys.cpp
        line/verbs.cpp
    PUBLIC
        FILE_SET HEADERS
            BASE_DIRS
                "${PROJECT_SOURCE_DIR}"
            FILES
                pictures/compare.hpp
                line/framed.hpp
                line/harnessfolder.hpp
                window/homekey.hpp
                window/keyedge.hpp
                model/linerefused.hpp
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
                instruments/nvml.hpp
                instruments/perfcontrol.hpp
                instruments/png.hpp
                instruments/reportfile.hpp
                instruments/scenedigest.hpp
                instruments/threadcounters.hpp
                instruments/numberof.hpp
                model/residencymost.hpp
                model/runidentity.hpp
                model/benchrun.hpp
                model/benchspec.hpp
                model/blockfile.hpp
                model/camerapath.hpp
                model/cameratrack.hpp
                model/counters.hpp
                model/cruise.hpp
                model/exitstatus.hpp
                model/film.hpp
                model/expectations.hpp
                model/finding.hpp
                model/heapdescription.hpp
                model/hourdescription.hpp
                model/findingkind.hpp
                model/frameuse.hpp
                model/logtally.hpp
                model/legselection.hpp
                model/longestframes.hpp
                model/longestkept.hpp
                model/measurewindow.hpp
                model/pictureshelf.hpp
                model/place.hpp
                model/placefigures.hpp
                model/placereport.hpp
                model/premises.hpp
                model/recordline.hpp
                model/runphase.hpp
                model/runrecord.hpp
                model/scenereport.hpp
                model/skycrossing.hpp
                model/stopdescription.hpp
                model/tour.hpp
                model/tourwatch.hpp
                model/viewfile.hpp
                pictures/noise.hpp
                line/numbervalue.hpp
                line/options.hpp
                pictures/picturemean.hpp
                line/plans.hpp
                line/runfolder.hpp
                window/skykeys.hpp
                line/verbs.hpp
)

# The processor's counters of a thread are Linux's `perf_event_open`; no other system gives a
# process its own, and reads none.
if(LINUX)
    target_sources(openmw-rtxtool-lib PRIVATE instruments/threadcounterslinux.cpp)
else()
    target_sources(openmw-rtxtool-lib PRIVATE instruments/threadcountersnone.cpp)
endif()

# `PUBLIC`: the interface names Boost's option maps, an `SDLUtil` mode and the ray tracer's types.
target_link_libraries(
    openmw-rtxtool-lib
    PUBLIC
        Boost::program_options
        SDL3::SDL3
        openmw-rtx
        openmw-rtx-vulkan
        openmw-rtx-spirv
        openmw-components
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
    openmw-rtxtool-lib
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
# links it: `openmw-rtxtool-lib` stays engine-free for `components-tests`, so the hosted files are
# built here.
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

target_link_libraries(
    openmw-rtxtool
    PRIVATE
        openmw-rtxtool-lib
        openmw-lib
)

if(WIN32)
    target_sources(openmw-rtxtool PRIVATE openmw-rtxtool.manifest)
endif()
