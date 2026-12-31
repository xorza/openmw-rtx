# What a GUI library draws through.
openmw_add_library(
    openmw-rtx-gui
    DEPENDS
        openmw-common-containers
        openmw-rtx-base
    HEADERS
        guirenderer.hpp
        guislot.hpp
)
