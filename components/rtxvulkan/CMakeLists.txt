# The Vulkan backend: the device, its memory, its acceleration structures and its passes. What is
# true of the content lives in `components/rtx`, which links no graphics API.

# How everything that calls Vulkan reaches it: the headers' types and volk's function pointers, and
# no prototypes, so a call that bypasses volk fails to compile rather than importing the loader. In
# `namespace volk`, because a pointer named `vkCreateDevice` in C is a symbol a layer the loader opens
# can bind its own import of that name to, where the game exports its symbols.
add_library(openmw-rtx-vulkan-api INTERFACE)
target_link_libraries(
    openmw-rtx-vulkan-api
    INTERFACE
        Vulkan::Headers
        volk::volk_headers
)
target_compile_definitions(
    openmw-rtx-vulkan-api
    INTERFACE
        VK_NO_PROTOTYPES
        VOLK_NAMESPACE
        # Object names cost one call per object, never per frame, and make a capture readable. 0 or 1, so
        # `RtxVulkan::sDebugNames` needs no `#ifdef`.
        OPENMW_RTX_DEBUG_NAMES=$<IF:$<CONFIG:Release>,0,1>
)

add_subdirectory(spirv)
add_subdirectory(shaders)
add_subdirectory(device)
add_subdirectory(pipeline)
add_subdirectory(frame)
add_subdirectory(texture)
add_subdirectory(scene)
add_subdirectory(denoise)
add_subdirectory(trace)
add_subdirectory(upscale)
add_subdirectory(present)
add_subdirectory(display)
add_subdirectory(gui)

# The backend whole. Its parts are private, and Vulkan with them: a host reaches the backend through
# `createrenderer.hpp`, which names no Vulkan type. The tests link Vulkan themselves. Windows is where a breach fails;
# Linux's headers hide it.
openmw_add_library(
    openmw-rtx-vulkan
    DEPENDS
        openmw-common-containers
        openmw-common-language
        openmw-rtx-renderer
        openmw-rtx-vulkan-device-bringup
        openmw-rtx-vulkan-device-lifetime
        openmw-rtx-vulkan-device-memory
        openmw-rtx-vulkan-device-queue
        openmw-rtx-vulkan-device-diagnostics
        openmw-rtx-vulkan-device
        openmw-rtx-base
        openmw-rtx-frame
        openmw-rtx-image
        openmw-upscaling
        openmw-rtx-scene
        openmw-rtx-shaders
        openmw-rtx-vulkan-display
        openmw-rtx-vulkan-frame
        openmw-rtx-vulkan-gui
        openmw-rtx-vulkan-present
        openmw-rtx-vulkan-scene
        openmw-rtx-vulkan-texture
        openmw-rtx-vulkan-trace
        openmw-rtx-vulkan-upscale
        openmw-rtx-world
        openmw-threads
        openmw-platform
        openmw-rtx-gui
    PRIVATE_DEPENDS
        openmw-common-time
        openmw-rtx-vulkan-shared
        openmw-rtx-vulkan-pipeline
        openmw-crash-notes
        openmw-measures
        openmw-crashcatcher
        openmw-debug
        openmw-pixels
    LINKS
        SDL3::SDL3
    PRIVATE_LINKS
        SDL3::SDL3
    SOURCES
        "${RTX_SHIPPED_SOURCE}"
        createrenderer.cpp
        framering.cpp
        frametracer.cpp
        memorypricing.cpp
        picturetracer.cpp
        vulkanrenderer.cpp
    HEADERS
        createrenderer.hpp
        framering.hpp
        frametracer.hpp
        memorypricing.hpp
        picturetracer.hpp
        vulkanrenderer.hpp
)
add_dependencies(openmw-rtx-vulkan openmw-rtx-vulkan-shaders)
