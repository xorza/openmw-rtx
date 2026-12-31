# What an install carries: the programs, their licences, the configuration and the settings' defaults, the
# resources the programs read at run time, and the menu entry. Nothing else: no document for developers, no
# resource only the rasterizer reads. `omw archive` and CI install through it; no installer is built from it.
#
# **All of it one component, `game`**, which `omw archive` asks for by name: a dependency's own install rules, in no
# component of ours, stay out of the package.

# The game's programs: the game, the launcher and the wizard, and the importer the two start.
set(installed_programs
    openmw
    openmw-launcher
    openmw-wizard
    openmw-iniimporter
)
# **What an install carries, built alone**: `omw archive` builds this and not `all`, so a release links none of the
# tests, the benchmarks or the harness, each another link under link-time optimisation. The programs
# bring the rest of the install, the shaders and the translations among it, as their own dependencies.
add_custom_target(openmw-installed)
add_dependencies(openmw-installed ${installed_programs})

# The licences of what the fork compiles into the binaries, beside the GPL's own text: each asks for
# its notice in every copy, binaries included, but SDL's zlib, which goes in so that no licence of
# what is compiled in is missing. `files/licenses` holds each text as its source ships it, and
# FidelityFX's stays with its sources.
set(licenses "${CMAKE_INSTALL_DOCDIR}/licenses")

# The vcpkg set's, each port's own `copyright` as vcpkg installs it, under the port's name: every library the
# programs link statically (`vcpkg.json`), whose licences ask for their notices in every copy, and the LGPL
# ones (Qt, FFmpeg, OpenAL Soft) for the source too, which the tree's pins and overlays name. Every port's,
# the host tools' among them, rather than a list that drifts from the set.
file(GLOB vcpkg_copyrights "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/*/copyright")
if(NOT vcpkg_copyrights)
    message(FATAL_ERROR "The vcpkg set at ${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET} holds no licence")
endif()

# The programs, their licences, and the configuration and the settings' defaults. No symbols: a release publishes them
# apart (`omw archive`).
install(TARGETS ${installed_programs} COMPONENT game)

install(
    FILES
        "${PROJECT_SOURCE_DIR}/extern/fidelityfx/LICENSE.txt"
    DESTINATION "${licenses}"
    RENAME "FidelityFX-SDK.txt"
    COMPONENT game
)
install(
    FILES
        "${PROJECT_SOURCE_DIR}/files/licenses/VulkanMemoryAllocator.txt"
        "${PROJECT_SOURCE_DIR}/files/licenses/volk.txt"
        "${PROJECT_SOURCE_DIR}/files/licenses/SDL3.txt"
        "${PROJECT_SOURCE_DIR}/files/licenses/recastnavigation.txt"
        "${PROJECT_SOURCE_DIR}/files/licenses/rgbcx.txt"
        "${PROJECT_SOURCE_DIR}/files/licenses/bc7enc.txt"
        "${PROJECT_SOURCE_DIR}/files/licenses/Lucide.txt"
        "${PROJECT_SOURCE_DIR}/files/licenses/MyGUI.txt"
        "${PROJECT_SOURCE_DIR}/files/licenses/pugixml.txt"
        "${PROJECT_SOURCE_DIR}/files/licenses/utfcpp.txt"
    DESTINATION "${licenses}"
    COMPONENT game
)
install(DIRECTORY "${PROJECT_SOURCE_DIR}/files/licenses/crashpad/" DESTINATION "${licenses}/crashpad" COMPONENT game)
foreach(copyright IN LISTS vcpkg_copyrights)
    cmake_path(GET copyright PARENT_PATH port)
    cmake_path(GET port FILENAME port)
    install(FILES "${copyright}" DESTINATION "${licenses}/vcpkg" RENAME "${port}.txt" COMPONENT game)
endforeach()

install(FILES "${PROJECT_SOURCE_DIR}/LICENSE" TYPE DOC RENAME "LICENSE.txt" COMPONENT game)

install(FILES "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/defaults.bin" TYPE SYSCONF COMPONENT game)
install(FILES "${PROJECT_SOURCE_DIR}/files/openmw.cfg.local" TYPE SYSCONF RENAME "openmw.cfg" COMPONENT game)

# **The resources by name, each one a program reads at run time** (`files/` stages more, for the rasterizer
# and the tests). The virtual file system without what only the rasterizer reads: its post-processing
# shaders, which no frame of the ray tracer's runs, and its water's normal map. The ray tracer's shaders are
# compiled into the game (`RtxVulkan::shippedVulkanShaders`). Refused: the folder whole minus what is known unused, which
# would ship whatever folder upstream adds next.
set(resources "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/resources")
install(FILES "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/gamecontrollerdb.txt" TYPE SYSCONF COMPONENT game)
install(
    DIRECTORY
        "${resources}/vfs"
        "${resources}/vfs-mw"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/resources"
    COMPONENT game
    REGEX "/vfs/shaders$"
        EXCLUDE
    REGEX "/vfs/textures/omw$"
        EXCLUDE
)
install(
    DIRECTORY
        "${resources}/lua_libs"
        "${resources}/translations"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/resources"
    COMPONENT game
)
install(
    FILES
        "${resources}/openmw.png"
        "${resources}/version"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/resources"
    COMPONENT game
)

if(NOT WIN32)
    install(
        FILES
            "${PROJECT_BINARY_DIR}/org.openmw.launcher.desktop"
        DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/applications"
        COMPONENT game
    )
    install(
        FILES
            "${PROJECT_SOURCE_DIR}/files/launcher/images/openmw.png"
        DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/pixmaps"
        COMPONENT game
    )
endif()
