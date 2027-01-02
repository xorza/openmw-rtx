# The harness: a library a folder (`cmake/Libraries.cmake`), which knows no engine, so `components-tests` links them
# without one, and one executable that links the game.

add_subdirectory(instruments)
add_subdirectory(model)
add_subdirectory(pictures)
add_subdirectory(line)
add_subdirectory(window)

# The harness links the game, so a picture taken here is the picture played. Only the executable
# links it, so the hosted files are built here.
add_executable(openmw-rtxtool main.cpp)
target_sources(
    openmw-rtxtool
    PRIVATE
        hosted/cameradriver.cpp
        hosted/checks.cpp
        hosted/gameclock.cpp
        hosted/gameflags.cpp
        hosted/gamereading.cpp
        hosted/hosted.cpp
        hosted/hostedgame.cpp
        hosted/measurer.cpp
        hosted/memorykey.cpp
        hosted/navcorpus.cpp
        hosted/navplaces.cpp
        hosted/navrun.cpp
        hosted/session.cpp
        hosted/stager.cpp
        hosted/standingnote.cpp
        hosted/stopwriter.cpp
        hosted/walker.cpp
        hosted/walkerchoice.cpp
        hosted/walkers.cpp
        hosted/worldbuild.cpp
        hosted/worldmap.cpp
        hosted/worldwatch.cpp
    PRIVATE
        FILE_SET HEADERS
            BASE_DIRS
                "${PROJECT_SOURCE_DIR}"
            FILES
                hosted/cameradriver.hpp
                hosted/checks.hpp
                hosted/gameclock.hpp
                hosted/gameflags.hpp
                hosted/gamereading.hpp
                hosted/hosted.hpp
                hosted/hostedgame.hpp
                hosted/measurer.hpp
                hosted/memorykey.hpp
                hosted/navcorpus.hpp
                hosted/navplaces.hpp
                hosted/navrun.hpp
                hosted/session.hpp
                hosted/stager.hpp
                hosted/standingnote.hpp
                hosted/stopwriter.hpp
                hosted/walker.hpp
                hosted/walkerchoice.hpp
                hosted/walkers.hpp
                hosted/worldbuild.hpp
                hosted/worldmap.hpp
                hosted/worldwatch.hpp
)

set(hosted_depends
    openmw-common-language
    openmw-common-locking
    openmw-disk
    openmw-common-bytes
    openmw-common-hash
    openmw-common-math
    openmw-common-text
    openmw-common-time
    openmw-common-vitals
    openmw-common-random
    openmw-common-containers
    openmw-platform
    openmw-contentstore
    openmw-crashcatcher
    openmw-debug
    openmw-fallback
    openmw-files
    openmw-startup
    openmw-version
    openmw-threads
    openmw-vitals
    openmw-vitals-watch
    openmw-measures
    openmw-lib
    openmw-components
    openmw-cellreferences
    openmw-nav-types
    openmw-nav-tile
    openmw-nav-corpus
    openmw-nav-store
    openmw-nav
    openmw-sky
    openmw-upscaling
    openmw-rtx-base
    openmw-rtx-scene
    openmw-rtx-frame
    openmw-rtx-world
    openmw-rtx-preprocess-passkit
    openmw-rtx-residency
    openmw-rtx-renderer
    openmw-rtx-mirror-reading
    openmw-rtx-mirror-cells-read
    openmw-rtx-mirror-cells
    openmw-rtx-run
    openmw-rtx-game-world
    openmw-rtx-game-view
    openmw-rtx-game-frame
    openmw-rtx-game
    openmw-rtxtool-instruments
    openmw-rtxtool-model
    openmw-rtxtool-pictures
    openmw-rtxtool-line
    openmw-rtxtool-window
)
target_link_libraries(openmw-rtxtool PRIVATE ${hosted_depends})
openmw_record_library(openmw-rtxtool apps/rtxtool fork ${hosted_depends})

if(WIN32)
    target_sources(openmw-rtxtool PRIVATE openmw-rtxtool.manifest)
endif()
