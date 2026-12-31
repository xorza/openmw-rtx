# The ray tracer's API-neutral core: one library a folder, each naming the libraries it includes from
# in its own `CMakeLists.txt` (`cmake/Libraries.cmake`). No graphics API is on these libraries' include path; the Vulkan backend is its own,
# `components/rtxvulkan`. `shaders/` holds what C++ and GLSL share, headers alone, over OpenSceneGraph's headers for the
# vector types `shaders/hosttypes.h` names. `openmw-components` links `options` and `shaders`, whose choices the settings
# store, so neither they nor `common` link it.

# What the ray tracer would otherwise compute at every start from no content, made by the build and compiled in: a verb
# of `openmw-rtx-build` writes the table as a source, by its maker in `tables/`, and the source goes into the layer
# whose header names it, called from that layer's own file, where CMake attaches the rule that makes it.
function(openmw_rtx_table verb table layer)
    set(made "${CMAKE_CURRENT_BINARY_DIR}/${table}")
    add_custom_command(
        OUTPUT
            "${made}"
        COMMAND
            openmw-rtx-build ${verb} "${made}"
        DEPENDS
            openmw-rtx-build
        # The maker is all it reads: without this, Ninja holds it, and every object of the layer that compiles the
        # table, until every library the layer links is built.
        DEPENDS_EXPLICIT_ONLY
        COMMENT "Making ${table}"
        VERBATIM
    )
    target_sources(${layer} PRIVATE "${made}")
endfunction()

add_subdirectory(shaders)
add_subdirectory(common)
add_subdirectory(options)
add_subdirectory(containers)
add_subdirectory(threads)
add_subdirectory(blockcodec)
add_subdirectory(image)
add_subdirectory(scene)
add_subdirectory(frame)
add_subdirectory(world)
add_subdirectory(residency)
add_subdirectory(preprocess)
add_subdirectory(renderer)
add_subdirectory(mirror/reading)
add_subdirectory(mirror/templates)
add_subdirectory(mirror/walk)
add_subdirectory(mirror/cells)
add_subdirectory(prepare)
add_subdirectory(environment)
add_subdirectory(view)
add_subdirectory(tables)

# The whole core, for what mirrors a world into it: the libraries nothing else of the core includes from, and through
# them the rest.
add_library(openmw-rtx INTERFACE)
target_link_libraries(
    openmw-rtx
    INTERFACE
        openmw-rtx-renderer
        openmw-rtx-mirror-cells
        openmw-rtx-prepare
        openmw-rtx-environment
        openmw-rtx-view
)
