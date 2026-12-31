# **The fork's libraries, one a folder, and the one statement of what each may reach**: a library names the libraries
# it includes from, and no others. Three checks hold it, each to what the others cannot see: CMake refuses a cycle of
# targets (`cmake/Links.cmake`), `SourceTreeTest` an include from a library not named and a library named that
# nothing includes from, and `omw build` a symbol only such a library defines (`driver/libraries.py`), which lld links
# without a word. The two read the graph from `libraries.txt` in the build tree, a line a library: its target, its
# folder, `fork` or `upstream` by whose code it holds, its archive or nothing where it has none, and what it depends on,
# apart by `;`.

# A line of the graph. `folder` is empty for `openmw-components`, which holds every folder of `components/` that is no
# library's. `owner` is `fork` or `upstream`.
function(openmw_record_library target folder owner)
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
        "${owner}"
        "${archive}"
        ${ARGN}
    )
    set_property(
        GLOBAL
        APPEND_STRING
        PROPERTY
            OPENMW_LIBRARIES
                "${line}\n"
    )
endfunction()

# Written once the whole tree has been read, whichever folder a library is added from.
function(openmw_write_libraries)
    get_property(lines GLOBAL PROPERTY OPENMW_LIBRARIES)
    file(GENERATE OUTPUT "${PROJECT_BINARY_DIR}/libraries.txt" CONTENT "${lines}")
endfunction()
cmake_language(DEFER DIRECTORY "${PROJECT_SOURCE_DIR}" CALL openmw_write_libraries)

# The library of the folder whose `CMakeLists.txt` calls this, the one it may hold: its sources and its headers as a
# file set, or its headers alone. An archive, or with `OBJECTS` objects, for a library over the game's own, which is one
# of objects too. `UPSTREAM` says the folder is upstream's, so the rules the fork holds its own sources to pass it by.
# `DEPENDS` are the libraries its headers include from too and `PRIVATE_DEPENDS` those its sources alone do, both held
# by the checks; `LINKS` and `PRIVATE_LINKS` are the libraries outside the graph.
# **A library under `components/common` stands on nothing but its neighbours there and glm**, so that what is general
# stays so.
function(openmw_add_library target)
    cmake_parse_arguments(
        PARSE_ARGV 1
        library
        "OBJECTS;UPSTREAM"
        ""
        "DEPENDS;PRIVATE_DEPENDS;LINKS;PRIVATE_LINKS;SOURCES;HEADERS"
    )
    if(library_UNPARSED_ARGUMENTS)
        message(FATAL_ERROR "${target}: a library names nothing past the keywords")
    endif()
    cmake_path(RELATIVE_PATH CMAKE_CURRENT_SOURCE_DIR BASE_DIRECTORY "${PROJECT_SOURCE_DIR}" OUTPUT_VARIABLE folder)
    if(folder MATCHES "^components/common/")
        set(above
            ${library_DEPENDS}
            ${library_PRIVATE_DEPENDS}
            ${library_LINKS}
            ${library_PRIVATE_LINKS}
        )
        list(FILTER above EXCLUDE REGEX "^(openmw-common-[a-z]+|glm::glm)$")
        if(above)
            message(
                FATAL_ERROR
                "${target}: a library of `components/common` stands on no other than those and glm: ${above}"
            )
        endif()
    endif()
    get_property(taken DIRECTORY PROPERTY OPENMW_LIBRARY)
    if(taken)
        message(FATAL_ERROR "${target}: ${folder} is the folder of ${taken}, and a library has one of its own")
    endif()
    set_property(
        DIRECTORY
        PROPERTY
            OPENMW_LIBRARY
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
    if(library_UPSTREAM)
        set(owner upstream)
    else()
        set(owner fork)
    endif()
    openmw_record_library(
        ${target}
        "${folder}"
        ${owner}
        ${library_DEPENDS}
        ${library_PRIVATE_DEPENDS}
    )
endfunction()
