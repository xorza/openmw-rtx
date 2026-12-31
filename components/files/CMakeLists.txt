# The configuration's folders and files, and the paths and streams they are read by.

# Where the system keeps a user's files and the game's install, which `files/fixedpath.hpp` asks of one system's file.
if(WIN32)
    set(system_sources targetpathwin32.cpp)
    set(system_libraries shlwapi)
elseif(LINUX)
    set(system_sources targetpathlinux.cpp)
    set(system_libraries "")
else()
    message(FATAL_ERROR "${CMAKE_SYSTEM_NAME} needs a file of its own in components/files, as fixedpath.hpp asks")
endif()
openmw_add_library(
    openmw-files
    UPSTREAM
    DEPENDS
        openmw-common-bytes
        openmw-common-text
        openmw-platform
    PRIVATE_DEPENDS
        openmw-common-hash
        openmw-common-language
        openmw-debug
        openmw-fallback
    LINKS
        Boost::program_options
    PRIVATE_LINKS
        ${system_libraries}
    SOURCES
        binarystream.cpp
        collections.cpp
        configfileparser.cpp
        configurationmanager.cpp
        constrainedfilestreambuf.cpp
        conversion.cpp
        hash.cpp
        multidircollection.cpp
        openfile.cpp
        pathinside.cpp
        windowedstream.cpp
        ${system_sources}
    HEADERS
        binarystream.hpp
        collections.hpp
        configfileparser.hpp
        configurationmanager.hpp
        constrainedfilestream.hpp
        constrainedfilestreambuf.hpp
        conversion.hpp
        fixedpath.hpp
        hash.hpp
        istreamptr.hpp
        memorystream.hpp
        multidircollection.hpp
        openfile.hpp
        pathhelpers.hpp
        pathinside.hpp
        streamwithbuffer.hpp
        targetpath.hpp
        utils.hpp
        windowedstream.hpp
        wineutils.hpp
)

set_property(
    SOURCE
        configfileparser.cpp
    APPEND
    PROPERTY
        COMPILE_OPTIONS
            $<$<CXX_COMPILER_ID:Clang>:-Wno-shadow>
)
# The system-wide data and configuration folders `Files::TargetPath` reads on Linux, none in the portable layout every
# install has: the configuration beside the programs is the global one.
set_property(
    SOURCE
        targetpathlinux.cpp
    APPEND
    PROPERTY
        COMPILE_DEFINITIONS
            "GLOBAL_DATA_PATH=\"\""
            "GLOBAL_CONFIG_PATH=\"\""
)
