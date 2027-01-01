# **The one way to a file**, over what the system gives of them (`docs/architecture.md`, "Files").
openmw_add_library(
    openmw-disk
    DEPENDS
        openmw-common-bytes
        openmw-common-language
        openmw-platform
    SOURCES
        file.cpp
        filesystem.cpp
    HEADERS
        entry.hpp
        file.hpp
        filesystem.hpp
)
