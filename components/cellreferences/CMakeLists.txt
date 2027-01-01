# Every reference of the content files, resolved once between the files that write it.
openmw_add_library(
    openmw-cellreferences
    DEPENDS
        openmw-components
    PRIVATE_DEPENDS
        openmw-common-hash
    SOURCES
        cellreferences.cpp
        cellreferencesbuilder.cpp
        placedreference.cpp
    HEADERS
        cellreferences.hpp
        cellreferencesbuilder.hpp
        placedreference.hpp
)
