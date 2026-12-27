# MyGUI's backend on the ray tracer's renderer: above the core, which it draws through, where
# `openmw-components` is below it.
openmw_rtx_library(
    openmw-myguirtx
    DEPENDS
        openmw-components
        openmw-rtx-common
        openmw-rtx-options
        openmw-rtx-image
        openmw-rtx-scene
        openmw-rtx-renderer
    SOURCES
        additivelayer.cpp
        mirrortexture.cpp
        paintedmirror.cpp
        rendermanager.cpp
        sharedtexture.cpp
        slottexture.cpp
        texture.cpp
    HEADERS
        additivelayer.hpp
        mirrortexture.hpp
        paintedmirror.hpp
        rendermanager.hpp
        sharedtexture.hpp
        slottexture.hpp
        texture.hpp
)
