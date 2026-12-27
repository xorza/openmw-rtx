openmw_rtx_library(
    openmw-rtx-vulkan-upscale
    DEPENDS
        openmw-components
        openmw-dlss
        openmw-rtx-shaders
        openmw-rtx-common
        openmw-rtx-options
        openmw-rtx-image
        openmw-rtx-renderer
        openmw-rtx-vulkan-shared
        openmw-rtx-vulkan-pipeline
        openmw-rtx-vulkan-frame
        openmw-rtx-vulkan-device-bringup
        openmw-rtx-vulkan-device-lifetime
        openmw-rtx-vulkan-device-memory
    PRIVATE_DEPENDS
        openmw-rtx-vulkan-device-queue
        openmw-rtx-vulkan-device-diagnostics
        openmw-rtx-vulkan-device
    SOURCES
        dlssapplication.cpp
        dlssupscaler.cpp
        fsrframe.cpp
        fsrupscaler.cpp
        ngx.cpp
        upscaler.cpp
        upscalerhost.cpp
    HEADERS
        dlssapplication.hpp
        dlssupscaler.hpp
        featurebytes.hpp
        fsrframe.hpp
        fsrupscaler.hpp
        ngx.hpp
        ngxlibrary.hpp
        noupscaler.hpp
        upscaleinputs.hpp
        upscaler.hpp
        upscalerhost.hpp
)
if(WIN32)
    target_sources(openmw-rtx-vulkan-upscale PRIVATE ngxlibrarywin32.cpp)
    # `RegGetValueW`, which names the DriverStore folder NGX's core lives in.
    target_link_libraries(openmw-rtx-vulkan-upscale PRIVATE advapi32)
else()
    target_sources(openmw-rtx-vulkan-upscale PRIVATE ngxlibraryposix.cpp)
endif()
