# **The crash notes on their own**, a leaf the build's own tools link too: an error the renderer throws carries the
# thread's note (`Crash::withNote`), and a tool that throws one links nothing else of the crash catcher.
openmw_add_library(
    openmw-crash-notes
    DEPENDS
        openmw-common-language
    PRIVATE_DEPENDS
        openmw-common-text
        openmw-platform
    SOURCES
        crashnote.cpp
    HEADERS
        crashnote.hpp
        inputerror.hpp
)
