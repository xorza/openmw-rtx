# **The DLSS feature library NVIDIA publishes, for the systems it publishes it for**: Windows and Linux. Over the file
# system alone, so the launcher and the backend read it with nothing of the game's.
openmw_add_library(
    openmw-dlss
    PRIVATE_DEPENDS
        openmw-disk
        openmw-common-language
    SOURCES
        dlss.cpp
    HEADERS
        dlss.hpp
)
if(WIN32)
    target_sources(openmw-dlss PRIVATE dlsswin32.cpp)
elseif(LINUX)
    target_sources(openmw-dlss PRIVATE dlsslinux.cpp)
else()
    message(
        FATAL_ERROR
        "The DLSS library's download is stated for Windows and Linux alone: "
        "${CMAKE_SYSTEM_NAME} needs a file of its own in components/dlss"
    )
endif()
