# The makers of the tables `openmw_rtx_table` compiles in: a library of their own, which the build tool and the test
# holding each table to its maker link, so the game carries no maker, and links no OpenSceneGraph library, which need
# not be found where the makers run.
openmw_add_library(
    openmw-rtx-tablemakers
    PRIVATE_DEPENDS
        openmw-disk
        openmw-rtx-base
        openmw-rtx-shaders
        openmw-platform
    PRIVATE_LINKS
        glm::glm
    SOURCES
        bluenoisemaker.cpp
        fognoisemaker.cpp
        specularalbedomaker.cpp
        tablesource.cpp
    HEADERS
        bluenoisemaker.hpp
        fognoisemaker.hpp
        specularalbedomaker.hpp
        tablesource.hpp
)
