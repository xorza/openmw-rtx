# The settings `Morrowind.ini` holds, as the configuration carries them.
openmw_add_library(
    openmw-fallback
    UPSTREAM
    PRIVATE_DEPENDS
        openmw-common-text
        openmw-debug
    LINKS
        Boost::program_options
        glm::glm
    SOURCES
        fallback.cpp
        validate.cpp
    HEADERS
        fallback.hpp
        validate.hpp
)
