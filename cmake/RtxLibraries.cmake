# **The ray tracer's libraries and the navigator's, one a folder, and the one statement of what each may reach**: a library names the
# libraries it includes from, and no others. Three checks hold it, each to what the others cannot see: CMake refuses a
# cycle of targets (`cmake/Links.cmake`), `RtxSourceTreeTest` an include from a library not named and a library named
# that nothing includes from, and `omw build` a symbol only such a library defines (`driver/libraries.py`), which
# lld links without a word. The two read the graph from `rtxlibraries.txt` in the build tree, a line a library:
# its target, its folder, its archive or nothing where it has none, and what it depends on, apart by `;`.

# A line of the graph. `folder` is empty for a library whose includes the test does not hold, as upstream's.
function(openmw_rtx_record_library target folder)
    get_target_property(type ${target} TYPE)
    if(type STREQUAL "STATIC_LIBRARY")
        set(archive "$<TARGET_FILE:${target}>")
    else()
        set(archive "")
    endif()
    string(
        JOIN ";"
        line
        "${target}"
        "${folder}"
        "${archive}"
        ${ARGN}
    )
    set_property(
        GLOBAL
        APPEND_STRING
        PROPERTY
            OPENMW_RTX_LIBRARIES
                "${line}\n"
    )
endfunction()

# Written once the whole tree has been read, whichever folder a library is added from.
function(openmw_rtx_write_libraries)
    get_property(lines GLOBAL PROPERTY OPENMW_RTX_LIBRARIES)
    file(GENERATE OUTPUT "${PROJECT_BINARY_DIR}/rtxlibraries.txt" CONTENT "${lines}")
endfunction()
cmake_language(DEFER DIRECTORY "${PROJECT_SOURCE_DIR}" CALL openmw_rtx_write_libraries)

# The library of the folder whose `CMakeLists.txt` calls this, the one it may hold: its sources and its headers as a
# file set, or its headers alone. An archive, or with `OBJECTS` objects, for a library over the game's own, which is one
# of objects too.
# `DEPENDS` are the libraries its headers include from too and `PRIVATE_DEPENDS` those its sources alone do, both held
# by the checks; `LINKS` and `PRIVATE_LINKS` are the libraries outside the graph.
function(openmw_rtx_library target)
    cmake_parse_arguments(
        PARSE_ARGV 1
        library
        "OBJECTS"
        ""
        "DEPENDS;PRIVATE_DEPENDS;LINKS;PRIVATE_LINKS;SOURCES;HEADERS"
    )
    if(library_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "${target}: a library names nothing past the keywords")
    endif()
    cmake_path(RELATIVE_PATH CMAKE_CURRENT_SOURCE_DIR BASE_DIRECTORY "${PROJECT_SOURCE_DIR}" OUTPUT_VARIABLE folder)
    get_property(taken DIRECTORY PROPERTY OPENMW_RTX_LIBRARY)
    if(taken)
        message(FATAL_ERROR "${target}: ${folder} is the folder of ${taken}, and a library has one of its own")
    endif()
    set_property(
        DIRECTORY
        PROPERTY
            OPENMW_RTX_LIBRARY
                ${target}
    )
    if(library_SOURCES)
        set(scope PUBLIC)
        if(library_OBJECTS)
            add_library(${target} OBJECT)
        else()
            add_library(${target} STATIC)
        endif()
        target_sources(${target} PRIVATE ${library_SOURCES})
    else()
        set(scope INTERFACE)
        add_library(${target} INTERFACE)
    endif()
    target_sources(
        ${target}
        ${scope}
        FILE_SET HEADERS
        BASE_DIRS
        "${PROJECT_SOURCE_DIR}"
        FILES
        ${library_HEADERS}
    )
    target_link_libraries(
        ${target}
        ${scope}
        ${library_DEPENDS}
        ${library_LINKS}
    )
    if(library_PRIVATE_DEPENDS OR library_PRIVATE_LINKS)
        target_link_libraries(
            ${target}
            PRIVATE
                ${library_PRIVATE_DEPENDS}
                ${library_PRIVATE_LINKS}
        )
    endif()
    openmw_rtx_record_library(
        ${target}
        "${folder}"
        ${library_DEPENDS}
        ${library_PRIVATE_DEPENDS}
    )
endfunction()
