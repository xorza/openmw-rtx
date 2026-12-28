# The ray tracer's game side, a library a folder, as the core's are (`cmake/RtxLibraries.cmake`). `run` reads nothing of
# the game's, so the harness's own libraries and their tests link it with no engine. Every other folder reads the
# game's headers and is linked only where the game is: objects, as the game's own library is, which a program links as
# one, `openmw-rtx-game`, beside `openmw-lib`.

add_subdirectory(run)
add_subdirectory(world)
add_subdirectory(content)
add_subdirectory(view)
add_subdirectory(frame)

openmw_rtx_library(
    openmw-rtx-game
    OBJECTS
    DEPENDS
        openmw-lib
        openmw-components
        openmw-rtx-common
        openmw-rtx-options
        openmw-rtx-threads
        openmw-rtx-scene
        openmw-rtx-frame
        openmw-rtx-world
        openmw-rtx-renderer
        openmw-rtx-mirror-reading
        openmw-rtx-mirror-walk
        openmw-rtx-run
        openmw-rtx-game-world
        openmw-rtx-game-content
        openmw-rtx-game-view
        openmw-rtx-game-frame
    PRIVATE_DEPENDS
        openmw-rtx-shaders
        openmw-rtx-preprocess
        openmw-myguirtx
    SOURCES
        playedhost.cpp
        rtxrenderer.cpp
        rtxstart.cpp
        rtxsupport.cpp
        rtxwindow.cpp
    HEADERS
        playedhost.hpp
        rtxrenderer.hpp
        rtxrun.hpp
        rtxstart.hpp
        rtxsupport.hpp
        rtxwindow.hpp
)
# A program links no object of a library its own library links, only that library's (CMake, "Linking Object Libraries"),
# so the folders' are handed on here.
target_sources(
    openmw-rtx-game
    INTERFACE
        $<TARGET_OBJECTS:openmw-rtx-game-world>
        $<TARGET_OBJECTS:openmw-rtx-game-content>
        $<TARGET_OBJECTS:openmw-rtx-game-view>
        $<TARGET_OBJECTS:openmw-rtx-game-frame>
)
