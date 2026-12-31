# The game world's units, its cells' sizes and a place in it.
openmw_add_library(
    openmw-measures
    LINKS
        glm::glm
    HEADERS
        constants.hpp
        worldposition.hpp
)
