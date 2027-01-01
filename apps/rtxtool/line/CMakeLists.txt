openmw_add_library(
    openmw-rtxtool-line
    DEPENDS
        openmw-components
        openmw-rtx-base
        openmw-upscaling
        openmw-rtx-frame
        openmw-rtx-world
        openmw-rtx-renderer
        openmw-rtx-spirv
        openmw-rtx-run
        openmw-rtxtool-instruments
        openmw-rtxtool-model
        openmw-rtxtool-pictures
        openmw-measures
        openmw-fallback
        openmw-files
        openmw-sky
    PRIVATE_DEPENDS
        openmw-disk
        openmw-common-language
        openmw-common-text
        openmw-rtx-shaders
        openmw-rtx-mirror-cells-read
        openmw-rtx-vulkan
        openmw-crash-notes
        openmw-platform
        openmw-crashcatcher
        openmw-startup
        openmw-version
        openmw-threads
    LINKS
        Boost::program_options
    SOURCES
        framed.cpp
        harnessfolder.cpp
        options.cpp
        plans.cpp
        runfolder.cpp
        verbs.cpp
    HEADERS
        framed.hpp
        harnessfolder.hpp
        numbervalue.hpp
        options.hpp
        plans.hpp
        runfolder.hpp
        toolline.hpp
        verbs.hpp
)

# Named viewpoints, the suites that visit them and the legs walkers are sent over, in the harness's folder (`RTX_HARNESS_DIR`).
set(RTX_VIEWS_FILE views.cfg)
set(RTX_SUITES_FILE benches.cfg)
set(RTX_WALKS_FILE walks.cfg)
foreach(file IN ITEMS ${RTX_VIEWS_FILE} ${RTX_SUITES_FILE} ${RTX_WALKS_FILE})
    configure_file("${PROJECT_SOURCE_DIR}/files/rtx/${file}" "${RTX_HARNESS_DIR}/${file}" COPYONLY)
endforeach()

# What each content is known to meet on a tour, by its name (`--expected`).
set(RTX_EXPECTED_FOLDER expected)
foreach(content IN ITEMS mfr pbr)
    configure_file(
        "${PROJECT_SOURCE_DIR}/files/rtx/expected/${content}.cfg"
        "${RTX_HARNESS_DIR}/${RTX_EXPECTED_FOLDER}/${content}.cfg"
        COPYONLY
    )
endforeach()

target_compile_definitions(
    openmw-rtxtool-line
    PRIVATE
        OPENMW_RTX_HARNESS_DIR="${RTX_HARNESS_DIR}"
        OPENMW_RTX_VIEWS_FILE="${RTX_HARNESS_DIR}/${RTX_VIEWS_FILE}"
        OPENMW_RTX_SUITES_FILE="${RTX_HARNESS_DIR}/${RTX_SUITES_FILE}"
        OPENMW_RTX_WALKS_FILE="${RTX_HARNESS_DIR}/${RTX_WALKS_FILE}"
        OPENMW_RTX_EXPECTED_DIR="${RTX_HARNESS_DIR}/${RTX_EXPECTED_FOLDER}"
        OPENMW_RTX_SPIRV_DIR="${RTX_SPIRV_DIR}"
        OPENMW_RTX_SPIRV_SOURCE_DIR="${RTX_SPIRV_SOURCE_DIR}"
        OPENMW_RTX_SPIRV_CENSUS_DIR="${RTX_SPIRV_CENSUS_DIR}"
        OPENMW_RTX_SPIRV_CENSUS_SOURCE_DIR="${RTX_SPIRV_CENSUS_SOURCE_DIR}"
)
