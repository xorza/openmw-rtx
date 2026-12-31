# The launcher's and the wizard's look, palantir's dark palette over Fusion: Qt's alone, beside the
# components that read the game's files.
openmw_add_library(
    openmw-graphite
    LINKS
        Qt::Widgets
    PRIVATE_LINKS
        Qt::Svg
    SOURCES
        colour.cpp
        glyphs.cpp
        look.cpp
        palette.cpp
        style.cpp
    HEADERS
        colour.hpp
        glyphs.hpp
        look.hpp
        palette.hpp
        style.hpp
)
