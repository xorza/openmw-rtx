# The launcher's and the wizard's look, palantir's dark palette over Fusion: Qt's alone, beside the
# components that read the game's files.
add_library(openmw-graphite STATIC)
target_sources(
    openmw-graphite
    PRIVATE
        colour.cpp
        glyphs.cpp
        look.cpp
        palette.cpp
        style.cpp
    PUBLIC
        FILE_SET HEADERS
            BASE_DIRS
                "${PROJECT_SOURCE_DIR}"
            FILES
                colour.hpp
                glyphs.hpp
                look.hpp
                palette.hpp
                style.hpp
)
target_link_libraries(openmw-graphite PUBLIC Qt::Widgets PRIVATE Qt::Svg)
