# What the tree's targets compile with, as two `INTERFACE` targets `openmw_link_tree` links: `openmw-system`, how
# every target the tree defines compiles on its system, the vendored ones under `extern/` included; and
# `openmw-checks`, the warnings each compiler takes, for the tree's own under `components/` and `apps/` and no third
# party's. Linked by target, since a directory's `add_compile_options` reached a target or not by the order its
# folder was added in.

# The compilers the tree is built and checked with, and none older: Clang 23, the pinned one every Linux build
# compiles with (`vcpkg/linux.cmake`) and the editor's, and MSVC 19.44, which Visual Studio 2026's passes. An
# older one stops here, and not inside a bug a workaround below was dropped for.
set(openmw_compiler_floors
    Clang
    23
    MSVC
    19.44
)
list(FIND openmw_compiler_floors "${CMAKE_CXX_COMPILER_ID}" at)
if(at EQUAL -1)
    message(FATAL_ERROR "${CMAKE_CXX_COMPILER_ID} is no compiler the tree is built with: Clang or MSVC")
endif()
math(EXPR at "${at} + 1")
list(GET openmw_compiler_floors ${at} floor)
if(CMAKE_CXX_COMPILER_VERSION VERSION_LESS floor)
    message(
        FATAL_ERROR
        "${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION} is older than ${floor}, the oldest the tree is built with"
    )
endif()

add_library(openmw-system INTERFACE)
if(MSVC)
    target_compile_options(
        openmw-system
        INTERFACE
            # sol3's bindings pass the default count of sections an object holds.
            /bigobj
            /utf-8
            /Zc:__cplusplus
    )
endif()
if(WIN32)
    target_compile_definitions(
        openmw-system
        INTERFACE
            NOMINMAX # name conflict with std::min, std::max
            WIN32_LEAN_AND_MEAN
            NOMB # name conflict with MWGui::MessageBox
            NOGDI # name conflict with osgAnimation::MorphGeometry::RELATIVE
            # Win32's UTF-16 API, which Qt 6's targets ask for: one setting for every target, so that a header
            # both read names one function.
            _UNICODE
            UNICODE
    )
    # One manifest for every program: per-monitor DPI awareness, long paths, no elevation.
    target_sources(
        openmw-system
        INTERFACE
            $<$<STREQUAL:$<TARGET_PROPERTY:TYPE>,EXECUTABLE>:${PROJECT_SOURCE_DIR}/files/windows/openmw.manifest>
    )
endif()

add_library(openmw-checks INTERFACE)

if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    target_compile_options(
        openmw-checks
        INTERFACE
            /W4
            /wd4100 # Unreferenced formal parameter (-Wunused-parameter)
            /wd4127 # Conditional expression is constant
            /wd4324 # A structure padded to its alignment, as each that holds a vector register is
            /wd4996 # Function was declared deprecated
            /wd5054 # Deprecated operations between enumerations of different types caused by Qt headers
            /w14855 # implicit capture of 'this' via '[=]' is deprecated in 'version'
            # Unreachable code, which under link-time code generation is found at the link, for the one program
            # linked: a library's function that program never reaches the end of is live in another. The debug
            # flavour finds it source by source.
            $<$<BOOL:${CMAKE_INTERPROCEDURAL_OPTIMIZATION}>:/wd4702>
    )
else()
    target_compile_options(
        openmw-checks
        INTERFACE
            -Wall
            -Wextra
            -Wundef
            -Wextra-semi
            -Wno-unused-parameter
            -pedantic
            -Wnon-virtual-dtor
            -Wshadow
            # Beyond upstream's. Rejected: `-Wfloat-equal`, for deliberate sentinels; `-Wold-style-cast`, which
            # fires inside OpenSceneGraph's and MyGUI's headers; `-Wdouble-promotion`, which on Clang takes every
            # implicit promotion, not arithmetic's only, and fired 614 times in a tree GCC's passed; and
            # `-Wformat=2`, whose one addition on Clang, `-Wformat-nonliteral`, fires only inside
            # `Misc::StringUtils::format`, which hands its caller's format on, while a `format` attribute that would
            # check the callers instead refuses the `std::string` they pass for `%s`.
            -Wnull-dereference
            -Wcast-qual
            -Wconversion
            -Wimplicit-fallthrough
            # A view, a reference or a field that outlives the local it names, followed through the variables between,
            # which `-Wall`'s `-Wdangling` does not. Rejected: the rest of `-Wlifetime-safety`, which takes every
            # `push_back` into a parameter for an invalidated reference (243 findings) and warns of a pointer kept to
            # what a `unique_ptr` then moves (47).
            $<$<COMPILE_LANGUAGE:CXX>:-Wlifetime-safety-permissive>
            $<$<COMPILE_LANGUAGE:CXX>:-Wsuggest-override>
            $<$<COMPILE_LANGUAGE:CXX>:-Wzero-as-null-pointer-constant>
            -Wno-potentially-evaluated-expression
            # libstdc++ 15's `std::find_if` asks `#pragma GCC unroll 4`, which Clang 23 cannot always honour and
            # reports from inside the system header, where no other warning of its comes from.
            -Wno-pass-failed
    )
endif()

# Warnings are errors where a preset sets CMake's own `CMAKE_COMPILE_WARNING_AS_ERROR`: for the tree's
# targets, as `extern/` and the fetched projects turn it off for theirs, whose warnings are their own.

# Links `openmw-system` into every target a folder under `components/`, `apps/` or `extern/` defines, and
# `openmw-checks` into those under the first two, from `directory` down, but the interface and custom ones,
# which compile nothing; a target that compiles a third party's source says so with `OPENMW_CHECKS OFF`, and one
# whose sources are fetched, written against their own project's definitions, with `OPENMW_SYSTEM OFF`.
# A program takes ThreadSanitizer's lookup as well, in the flavour that has it (`components/platform`).
# Every folder is walked, as `components/rtxvulkan` is added from the root; one outside those three, a
# fetched project's, takes neither. Through the target's `LINK_LIBRARIES`, the property
# `target_link_libraries` fills, so a target linked with either of its signatures takes them alike.
function(openmw_link_tree directory)
    file(
        RELATIVE_PATH
        folder
        "${PROJECT_SOURCE_DIR}"
        "${directory}"
    )
    if(folder MATCHES "^(components|apps|extern)(/|$)")
        get_property(targets DIRECTORY "${directory}" PROPERTY BUILDSYSTEM_TARGETS)
        foreach(target IN LISTS targets)
            get_target_property(type ${target} TYPE)
            if(type MATCHES "^(INTERFACE_LIBRARY|UTILITY)$")
                continue()
            endif()
            get_target_property(system ${target} OPENMW_SYSTEM)
            if(NOT system STREQUAL "OFF")
                set_property(
                    TARGET
                        ${target}
                    APPEND
                    PROPERTY
                        LINK_LIBRARIES
                            openmw-system
                )
            endif()
            if(type STREQUAL "EXECUTABLE" AND TARGET openmw-tsan-lookup)
                set_property(
                    TARGET
                        ${target}
                    APPEND
                    PROPERTY
                        LINK_LIBRARIES
                            openmw-tsan-lookup
                )
            endif()
            get_target_property(checks ${target} OPENMW_CHECKS)
            if(folder MATCHES "^(components|apps)(/|$)" AND NOT checks STREQUAL "OFF")
                set_property(
                    TARGET
                        ${target}
                    APPEND
                    PROPERTY
                        LINK_LIBRARIES
                            openmw-checks
                )
            endif()
        endforeach()
    endif()
    get_property(subdirectories DIRECTORY "${directory}" PROPERTY SUBDIRECTORIES)
    foreach(subdirectory IN LISTS subdirectories)
        openmw_link_tree("${subdirectory}")
    endforeach()
endfunction()
