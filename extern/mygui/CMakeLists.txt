# SPDX-License-Identifier: GPL-3.0-or-later

# MyGUI's engine out of its own list of sources, and none of its project, which sets options for whole folders and
# builds what the tree has its own of: the platforms, the tools. A folder of its own, as the flags
# `cmake/Dependencies.cmake` gives fetched code reach a subfolder's targets and not those made beside them.

# Here as well as in the file that adds this folder, which finds it later and in a scope this one does not see.
find_package(Freetype REQUIRED)

# HEADER_FILES and SOURCE_FILES, from the engine's folder.
set(engine "${mygui_SOURCE_DIR}/MyGUIEngine")
include("${engine}/MyGUIEngine.list")
list(TRANSFORM SOURCE_FILES PREPEND "${engine}/")

# What its headers are read by, in the header MyGUI makes of its own options: no MSDF fonts, which nothing here draws.
set(MYGUI_STATIC ON)
set(MYGUI_DONT_USE_OBSOLETE ON)
set(MYGUI_USE_FREETYPE ON)
set(MYGUI_MSDF_FONTS OFF)
configure_file("${engine}/include/MyGUI_Config.h.in" "${CMAKE_CURRENT_BINARY_DIR}/include/MyGUI_Config.h" @ONLY)

add_library(mygui STATIC)
target_sources(
    mygui
    PRIVATE
        ${SOURCE_FILES}
        "${pugixml_SOURCE_DIR}/src/pugixml.cpp"
)
target_include_directories(
    mygui
    PUBLIC
        "${engine}/include"
        "${CMAKE_CURRENT_BINARY_DIR}/include"
    PRIVATE
        "${pugixml_SOURCE_DIR}/src"
        "${utfcpp_SOURCE_DIR}/source"
)
target_compile_definitions(mygui PRIVATE MYGUI_BUILD)
target_compile_options(mygui PRIVATE $<$<CXX_COMPILER_ID:MSVC>:/w>)
target_link_libraries(mygui PRIVATE Freetype::Freetype)
# Its Windows sources call Win32's ANSI functions through the generic names, and `timeGetTime`, which
# `WIN32_LEAN_AND_MEAN` leaves out: none of the tree's definitions, which no header of MyGUI's reads.
set_target_properties(
    mygui
    PROPERTIES
        OPENMW_SYSTEM
            OFF
)
add_library(MyGUI::MyGUI ALIAS mygui)
