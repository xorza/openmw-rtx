# The Vulkan backend: the device, its memory, its acceleration structures and its passes. What is
# true of the content lives in `components/rtx`, which links no graphics API.

find_program(
    OPENMW_GLSLC
    NAMES
        glslc
    HINTS
        "${Vulkan_GLSLC_EXECUTABLE}"
    REQUIRED
    DOC "glslc, from shaderc — compiles the renderer's GLSL to SPIR-V"
)
find_program(
    OPENMW_SPIRV_VAL
    NAMES
        spirv-val
    REQUIRED
    DOC "spirv-val, from SPIRV-Tools — validates every module the build produces"
)
find_program(
    OPENMW_SPIRV_OPT
    NAMES
        spirv-opt
    REQUIRED
    DOC "spirv-opt, from SPIRV-Tools — takes the source out of the modules the driver is handed"
)
find_path(
    OPENMW_SPIRV_HEADERS
    NAMES
        spirv/unified1/spirv.hpp
    HINTS
        ${Vulkan_INCLUDE_DIRS}
    REQUIRED
    DOC "SPIRV-Headers, from Khronos — the opcodes every shader's float arithmetic is pinned by"
)
# Headers without the fused multiply-add the pinning refuses by name fail here, not in
# `spirv/spirvpin.cpp`; they carry no version to ask.
file(STRINGS "${OPENMW_SPIRV_HEADERS}/spirv/unified1/spirv.hpp" _openmw_spirv_fma REGEX "CapabilityFMAKHR = ")
if(NOT _openmw_spirv_fma)
    message(
        FATAL_ERROR
        "${OPENMW_SPIRV_HEADERS}/spirv/unified1/spirv.hpp names no CapabilityFMAKHR, which "
        "the shaders' pinning refuses by name: SPIRV-Headers from the Vulkan SDK 1.4.329 on"
    )
endif()
unset(_openmw_spirv_fma)

# The guard and the pinning every shader takes around the optimizer (`spirv/spirvpin.hpp`), the digest
# `omw kernels` names kernels by, and a set of shaders read from a folder (`spirv/shaderfolder.hpp`): a
# library the tests, the harness and `openmw-rtx-build` reach into. It links nothing of the renderer's,
# which waits for the shaders, and stays out of every install.
openmw_rtx_library(
    openmw-rtx-spirv
    FOLDER components/rtxvulkan/spirv
    DEPENDS
        openmw-rtx-common
    PRIVATE_LINKS
        smhasher
        openmw-platform-io
        openmw-crash-notes
    SOURCES
        spirv/shaderfolder.cpp
        spirv/spirvdigest.cpp
        spirv/spirvfile.cpp
        spirv/spirvinterface.cpp
        spirv/spirvpin.cpp
    HEADERS
        spirv/shaderfolder.hpp
        spirv/spirvdigest.hpp
        spirv/spirvfile.hpp
        spirv/spirvinterface.hpp
        spirv/spirvpin.hpp
)
# Public, because `spirvfile.hpp`'s one walk of a module's words names the opcodes in its interface.
target_include_directories(openmw-rtx-spirv SYSTEM PUBLIC "${OPENMW_SPIRV_HEADERS}")
set(RTX_SHADERS
    shaders/digest.comp
    shaders/notfinitefind.comp
    shaders/notfinitegate.comp
    shaders/notfinitekeep.comp
    shaders/display/bloomdown.comp
    shaders/display/bloomup.comp
    shaders/display/exposure.comp
    shaders/display/histogram.comp
    shaders/display/line.frag
    shaders/display/line.vert
    shaders/display/sunglare.comp
    shaders/display/tone.comp
    shaders/gui/gui.frag
    shaders/gui/gui.vert
    shaders/scene/morph.comp
    shaders/scene/skin.comp
    shaders/scene/spriterects.comp
    shaders/scene/spriteruns.comp
    shaders/scene/spriteshade.comp
    shaders/scene/spritestarts.comp
    shaders/scene/toplevelpack.comp
    shaders/texture/bc7encode.comp
    shaders/texture/groundcomposite.comp
    shaders/texture/mipchain.comp
    shaders/texture/normalspread.comp
    shaders/texture/spritelight.comp
    shaders/trace/denoise/accumulate.comp
    shaders/trace/denoise/accumulateclamp.comp
    shaders/trace/denoise/atrous.comp
    shaders/trace/denoise/atrouscompose.comp
    shaders/trace/denoise/composite.comp
    shaders/trace/denoise/historyclamp.comp
    shaders/trace/denoise/pane.comp
    shaders/trace/denoise/shadowfilter.comp
    shaders/trace/denoise/shadowmask.comp
    shaders/trace/denoise/shadowtiles.comp
    shaders/trace/denoise/specular.comp
    shaders/trace/denoise/splitblend.comp
    shaders/upscale/rrguides.comp
    shaders/upscale/fsraccumulate.comp
    shaders/upscale/fsrchange.comp
    shaders/upscale/fsrchangepyramid.comp
    shaders/upscale/fsrinputs.comp
    shaders/upscale/fsrinstability.comp
    shaders/upscale/fsrlumapyramid.comp
    shaders/upscale/fsrreactivity.comp
    shaders/trace/bounce.comp
    shaders/trace/direct.comp
    shaders/trace/fogdepth.rgen
    shaders/trace/fogintegrate.comp
    shaders/trace/fogscatter.rgen
    shaders/trace/lamplists.comp
    shaders/trace/landing.comp
    shaders/trace/media.comp
    shaders/trace/paint.comp
    shaders/trace/panes.comp
    shaders/trace/ripplecompose.comp
    shaders/trace/ripplestep.comp
    shaders/trace/spritecomposite.rgen
    shaders/trace/spriteemitters.rgen
    shaders/trace/spriteshelter.rgen
    shaders/trace/stress.comp
    shaders/trace/unbounced.comp
    shaders/trace/visibility.comp
    shaders/trace/wavecolumns.comp
    shaders/trace/waverows.comp
)

# The device-behaviour probes, only where tests run them: an assumption about the hardware fails as
# a test rather than as a rendering mystery.
set(RTX_SHADER_PROBES
    shaders/probes/halfmean.comp
    shaders/probes/halfstore.comp
    shaders/probes/pinning.comp
    shaders/probes/probe.comp
    shaders/probes/shadowmoments.comp
    shaders/probes/share.comp
    shaders/probes/sharedexponent.comp
    shaders/probes/traceprobe.rgen
    shaders/probes/unormmean.comp
    shaders/probes/unormround.comp
)
# What the game ships, before the probes join the list.
set(RTX_SHIPPED_SHADERS ${RTX_SHADERS})
if(BUILD_TESTING)
    list(APPEND RTX_SHADERS ${RTX_SHADER_PROBES})
endif()

# Compiled, pinned and validated in one command, so a bad module fails the build and never the frame.
# `-MD` gives Ninja the include graph, so editing a shared header rebuilds the shaders that read it.
set(RTX_SHADER_OUTPUTS)

# The shaders' root as well as the core's shared structures', so `lib/` and `shared/` are spelled
# alike in every folder; and the source root, from which a header in `shared/` spells the core's
# headers, because C++ reads it too and finds nothing beside it of the core's.
set(RTX_SHADER_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/shaders")
set(RTX_SHADER_INCLUDE "${PROJECT_SOURCE_DIR}/components/rtx/shaders")

# AMD's FSR headers, which the upscaler's passes include unchanged: `extern/fidelityfx/README.md`.
set(RTX_SHADER_VENDORED "${PROJECT_SOURCE_DIR}/extern/fidelityfx/gpu")

# `-g` always, into the source set, for Nsight's source view. The renderers' set strips it rather than
# compiling twice, so the two differ in nothing else; both are pinned before validation, so the
# validator reads what the driver gets.
#
# **Unoptimized by glslc, guarded, then optimized**, the same level for every flavour, so the debug
# build that runs every test computes the arithmetic of the release build a figure is quoted from. The
# optimizer is handed the module guarded (`Rtx::guardFloatArithmetic`), because what `glslc -O`
# optimized it folded first: arithmetic the source does not state, before anything pinned it.
set(RTX_GLSLC_FLAGS
    -g
    -O0
)

# Every shader twice: the renderers' set, which carries no census, and the harness's, which counts
# into it (`lib/census.glsl`, `RTX_CENSUS`). A specialization constant cannot take the census out,
# because Vulkan holds a pipeline to every binding a module's code names, reached or not.
function(openmw_rtx_shader shader census sourcedDir strippedDir)
    cmake_path(GET shader FILENAME name)
    set(compiled "${CMAKE_CURRENT_BINARY_DIR}/compiled/census${census}/${name}.spv")
    set(sourced "${sourcedDir}/${name}.spv")
    set(spv "${strippedDir}/${name}.spv")
    set(depfile "${CMAKE_CURRENT_BINARY_DIR}/${name}.census${census}.d")

    # The invocation a census names where a module first stored a value not finite (`lib/census.glsl`): the
    # stage's own, which only its stage declares. A vertex has no place on the frame, and an index into the
    # frame's vertices outgrows the sixteen bits a place keeps, so its stage names none.
    cmake_path(GET shader EXTENSION LAST_ONLY stage)
    if(stage STREQUAL ".comp")
        set(invocation "-DRTX_INVOCATION=gl_GlobalInvocationID.xy")
    elseif(stage STREQUAL ".rgen")
        set(invocation "-DRTX_INVOCATION=gl_LaunchIDEXT.xy")
    elseif(stage STREQUAL ".frag")
        set(invocation "-DRTX_INVOCATION=uvec2(gl_FragCoord.xy)")
    elseif(stage STREQUAL ".vert")
        set(invocation "")
    else()
        message(FATAL_ERROR "${shader}: a stage the census names no invocation of")
    endif()

    add_custom_command(
        # The module glslc writes first, because it is the one its depfile names.
        OUTPUT
            "${compiled}"
            "${sourced}"
            "${spv}"
        COMMAND
            "${CMAKE_COMMAND}" -E make_directory "${strippedDir}" "${sourcedDir}"
            "${CMAKE_CURRENT_BINARY_DIR}/compiled/census${census}"
        COMMAND
            "${OPENMW_GLSLC}" ${RTX_GLSLC_FLAGS} --target-env=vulkan1.4 -DRTX_CENSUS=${census} ${invocation} -I
            "${RTX_SHADER_INCLUDE}" -I "${RTX_SHADER_ROOT}" -I "${RTX_SHADER_VENDORED}" -I "${PROJECT_SOURCE_DIR}" -MD
            -MF "${depfile}" -o "${compiled}" "${CMAKE_CURRENT_SOURCE_DIR}/${shader}"
        COMMAND
            openmw-rtx-build guard "${compiled}"
        COMMAND
            "${OPENMW_SPIRV_OPT}" -O --target-env=vulkan1.4 --scalar-block-layout -o "${sourced}" "${compiled}"
        COMMAND
            openmw-rtx-build pin "${sourced}"
        # --scalar-block-layout because the shared C++/GLSL headers rely on the feature the
        # device enables; without the flag the validator applies std430 straddling rules.
        COMMAND
            "${OPENMW_SPIRV_VAL}" --target-env vulkan1.4 --scalar-block-layout "${sourced}"
        # The validator has just read this module, so the optimizer need not read it again.
        COMMAND
            "${OPENMW_SPIRV_OPT}" --skip-validation --strip-debug --strip-nonsemantic -o "${spv}" "${sourced}"
        # The tool as well as the shader, so a change to what pinning does compiles every shader again.
        DEPENDS
            "${CMAKE_CURRENT_SOURCE_DIR}/${shader}"
            openmw-rtx-build
        # The shader, the tool and the includes glslc's depfile names are all it reads.
        DEPENDS_EXPLICIT_ONLY
        DEPFILE "${depfile}"
        COMMENT "Compiling, guarding, optimizing, pinning and validating ${name}, census ${census}"
        VERBATIM
    )

    set(RTX_SHADER_OUTPUTS
        ${RTX_SHADER_OUTPUTS}
        "${spv}"
        "${sourced}"
        PARENT_SCOPE
    )
endfunction()

foreach(shader ${RTX_SHADERS})
    openmw_rtx_shader("${shader}" 0 "${RTX_SPIRV_SOURCE_DIR}" "${RTX_SPIRV_DIR}")
    openmw_rtx_shader("${shader}" 1 "${RTX_SPIRV_CENSUS_SOURCE_DIR}" "${RTX_SPIRV_CENSUS_DIR}")
endforeach()

# A module no listed shader makes is removed: a folder's set is every module in it (`Rtx::ShaderFolder`).
foreach(
    directory
    "${RTX_SPIRV_DIR}"
    "${RTX_SPIRV_SOURCE_DIR}"
    "${RTX_SPIRV_CENSUS_DIR}"
    "${RTX_SPIRV_CENSUS_SOURCE_DIR}"
)
    file(GLOB built "${directory}/*.spv")
    foreach(module ${built})
        if(NOT module IN_LIST RTX_SHADER_OUTPUTS)
            file(REMOVE "${module}")
        endif()
    endforeach()
endforeach()

# The shaders' includes, named so an IDE lists them; glslc's depfile is what rebuilds on an edit.
set(RTX_SHADER_LIB
    shaders/lib/basis.glsl
    shaders/lib/bindings.glsl
    shaders/lib/blocklevel.glsl
    shaders/lib/bloom.glsl
    shaders/lib/bluenoise.glsl
    shaders/lib/bounced.glsl
    shaders/lib/census.glsl
    shaders/lib/counts.glsl
    shaders/lib/finite.glsl
    shaders/lib/fog.glsl
    shaders/lib/fogfield.glsl
    shaders/lib/frame.glsl
    shaders/lib/froxel.glsl
    shaders/lib/gather.glsl
    shaders/lib/geometry.glsl
    shaders/lib/gloss.glsl
    shaders/lib/ground.glsl
    shaders/lib/halfround.glsl
    shaders/lib/hash.glsl
    shaders/lib/historyclamp.glsl
    shaders/lib/landing.glsl
    shaders/lib/lights.glsl
    shaders/lib/material.glsl
    shaders/lib/medium.glsl
    shaders/lib/normaldecode.glsl
    shaders/lib/pathend.glsl
    shaders/lib/peel.glsl
    shaders/lib/pixels.glsl
    shaders/lib/puff.glsl
    shaders/lib/random.glsl
    shaders/lib/records.glsl
    shaders/lib/reproject.glsl
    shaders/lib/resolve.glsl
    shaders/lib/response.glsl
    shaders/lib/runningmean.glsl
    shaders/lib/runs.glsl
    shaders/lib/sea.glsl
    shaders/lib/shadowed.glsl
    shaders/lib/shadowword.glsl
    shaders/lib/share.glsl
    shaders/lib/sharedexponent.glsl
    shaders/lib/sky.glsl
    shaders/lib/solid.glsl
    shaders/lib/spritelist.glsl
    shaders/lib/sprites.glsl
    shaders/lib/stage.glsl
    shaders/lib/splitblend.glsl
    shaders/lib/stagelist.glsl
    shaders/lib/stagerecord.glsl
    shaders/lib/stagetiles.glsl
    shaders/lib/starfield.glsl
    shaders/lib/surface.glsl
    shaders/lib/surfacematch.glsl
    shaders/lib/texturearray.glsl
    shaders/lib/texturing.glsl
    shaders/lib/traversal.glsl
    shaders/lib/turns.glsl
    shaders/lib/underwater.glsl
    shaders/lib/upscaledepth.glsl
    shaders/lib/upscalemasks.glsl
    shaders/lib/variants.glsl
    shaders/lib/water.glsl
    shaders/lib/wavelines.glsl
    shaders/lib/wavetile.glsl
    shaders/trace/denoise/atrouslevel.glsl
    shaders/upscale/fsrcallbacks.glsl
)

# **The game's shaders compiled into it** (`Rtx::shippedVulkanShaders`), without their source or the census:
# no file to install, find or read at a start. The harness's other sets and the tests' stay folders
# (`Rtx::ShaderFolder`), which only the tree that built them runs.
set(RTX_SHIPPED_MODULES)
foreach(shader ${RTX_SHIPPED_SHADERS})
    cmake_path(GET shader FILENAME name)
    list(APPEND RTX_SHIPPED_MODULES "${RTX_SPIRV_DIR}/${name}.spv")
endforeach()
set(RTX_SHIPPED_SOURCE "${CMAKE_CURRENT_BINARY_DIR}/rtxshippedshaders.cpp")
add_custom_command(
    OUTPUT
        "${RTX_SHIPPED_SOURCE}"
    COMMAND
        openmw-rtx-build embed "${RTX_SHIPPED_SOURCE}" ${RTX_SHIPPED_MODULES}
    DEPENDS
        ${RTX_SHIPPED_MODULES}
        openmw-rtx-build
    # What it names is all it reads: without this, Ninja holds it until every library `openmw-rtx-vulkan` links is
    # built, and every object of the layer behind it, for a tool of 21 objects.
    DEPENDS_EXPLICIT_ONLY
    COMMENT "Compiling the shipped shaders into the program"
    VERBATIM
)

add_custom_target(
    openmw-rtx-vulkan-shaders
    ALL
    DEPENDS
        ${RTX_SHADER_OUTPUTS}
    SOURCES
        ${RTX_SHADERS}
        ${RTX_SHADER_LIB}
)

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
        # `Rtx::sDebugNames` needs no `#ifdef`.
        OPENMW_RTX_DEBUG_NAMES=$<IF:$<CONFIG:Release>,0,1>
)

# The headers the backend's C++ and its GLSL both read.
openmw_rtx_library(
    openmw-rtx-vulkan-shared
    FOLDER components/rtxvulkan/shaders
    DEPENDS
        openmw-rtx-shaders
    HEADERS
        shaders/shared/accumulate.h
        shaders/shared/atrous.h
        shaders/shared/bc7.h
        shaders/shared/bindings.h
        shaders/shared/blockencode.h
        shaders/shared/bloom.h
        shaders/shared/channeldigest.h
        shaders/shared/composite.h
        shaders/shared/counts.h
        shaders/shared/dlss.h
        shaders/shared/exposure.h
        shaders/shared/fields.h
        shaders/shared/fogvolume.h
        shaders/shared/fsr.h
        shaders/shared/glare.h
        shaders/shared/ground.h
        shaders/shared/gui.h
        shaders/shared/halfmean.h
        shaders/shared/halfstore.h
        shaders/shared/historyclamp.h
        shaders/shared/line.h
        shaders/shared/medium.h
        shaders/shared/mipchain.h
        shaders/shared/normalspread.h
        shaders/shared/notfinitekeep.h
        shaders/shared/pinning.h
        shaders/shared/probe.h
        shaders/shared/ripple.h
        shaders/shared/sets.h
        shaders/shared/shadow.h
        shaders/shared/shadowmoments.h
        shaders/shared/share.h
        shaders/shared/sharedexponent.h
        shaders/shared/skin.h
        shaders/shared/splitblend.h
        shaders/shared/spritebin.h
        shaders/shared/spritelight.h
        shaders/shared/spriteshade.h
        shaders/shared/stress.h
        shaders/shared/tables.h
        shaders/shared/temporallayer.h
        shaders/shared/tone.h
        shaders/shared/toplevelpack.h
        shaders/shared/traceconstants.h
        shaders/shared/unormmean.h
        shaders/shared/unormround.h
        shaders/shared/upscaleinputs.h
        shaders/shared/wavetransform.h
)

openmw_rtx_library(
    openmw-rtx-vulkan-device-bringup
    FOLDER components/rtxvulkan/device/bringup
    DEPENDS
        openmw-components
        openmw-rtx-shaders
        openmw-rtx-common
        openmw-rtx-options
        openmw-rtx-image
        openmw-rtx-renderer
    PRIVATE_DEPENDS
        openmw-rtx-vulkan-shared
    LINKS
        openmw-rtx-vulkan-api
    SOURCES
        device/bringup/driverprofile.cpp
        device/bringup/extensionfilter.cpp
        device/bringup/formats.cpp
        device/bringup/instance.cpp
        device/bringup/loaderlayers.cpp
        device/bringup/logicaldevice.cpp
        device/bringup/physicaldevice.cpp
        device/bringup/requirements.cpp
        device/bringup/result.cpp
        device/bringup/validation.cpp
    HEADERS
        device/bringup/bindingtable.hpp
        device/bringup/driverprofile.hpp
        device/bringup/extensionfilter.hpp
        device/bringup/formats.hpp
        device/bringup/handled.hpp
        device/bringup/instance.hpp
        device/bringup/loaderlayers.hpp
        device/bringup/logicaldevice.hpp
        device/bringup/lossreporter.hpp
        device/bringup/physicaldevice.hpp
        device/bringup/requirements.hpp
        device/bringup/result.hpp
        device/bringup/validation.hpp
)

openmw_rtx_library(
    openmw-rtx-vulkan-device-lifetime
    FOLDER components/rtxvulkan/device/lifetime
    DEPENDS
        openmw-rtx-containers
        openmw-rtx-threads
        openmw-rtx-image
        openmw-rtx-vulkan-device-bringup
    LINKS
        openmw-rtx-vulkan-api
    SOURCES
        device/lifetime/graveyard.cpp
        device/lifetime/handles.cpp
        device/lifetime/timeline.cpp
    HEADERS
        device/lifetime/graveyard.hpp
        device/lifetime/handles.hpp
        device/lifetime/owned.hpp
        device/lifetime/readstamp.hpp
        device/lifetime/timeline.hpp
)

openmw_rtx_library(
    openmw-rtx-vulkan-device-memory
    FOLDER components/rtxvulkan/device/memory
    DEPENDS
        openmw-components
        openmw-rtx-shaders
        openmw-rtx-containers
        openmw-rtx-threads
        openmw-rtx-renderer
        openmw-rtx-vulkan-shared
        openmw-rtx-vulkan-device-lifetime
    PRIVATE_DEPENDS
        openmw-rtx-common
        openmw-rtx-image
        openmw-rtx-vulkan-device-bringup
    LINKS
        openmw-rtx-vulkan-api
    PRIVATE_LINKS
        GPUOpen::VulkanMemoryAllocator
    SOURCES
        device/memory/accelerationstructure.cpp
        device/memory/barriers.cpp
        device/memory/buffer.cpp
        device/memory/chunksupply.cpp
        device/memory/contentarena.cpp
        device/memory/descriptorsets.cpp
        device/memory/image.cpp
        device/memory/imagearena.cpp
        device/memory/largestowed.cpp
        device/memory/memory.cpp
        device/memory/memorybudget.cpp
        device/memory/owedgrowth.cpp
    HEADERS
        device/memory/accelerationstructure.hpp
        device/memory/barriers.hpp
        device/memory/buffer.hpp
        device/memory/bufferusage.hpp
        device/memory/chunksupply.hpp
        device/memory/contentarena.hpp
        device/memory/contentcap.hpp
        device/memory/descriptorsets.hpp
        device/memory/devicemakers.hpp
        device/memory/image.hpp
        device/memory/imagearena.hpp
        device/memory/imageuse.hpp
        device/memory/largestowed.hpp
        device/memory/memory.hpp
        device/memory/memorybudget.hpp
        device/memory/owedgrowth.hpp
        device/memory/referencealignment.hpp
)

openmw_rtx_library(
    openmw-rtx-vulkan-device-queue
    FOLDER components/rtxvulkan/device/queue
    DEPENDS
        openmw-rtx-common
        openmw-rtx-containers
        openmw-rtx-threads
        openmw-rtx-renderer
        openmw-rtx-vulkan-device-lifetime
        openmw-rtx-vulkan-device-memory
    PRIVATE_DEPENDS
        openmw-components
        openmw-rtx-vulkan-device-bringup
    LINKS
        openmw-rtx-vulkan-api
    SOURCES
        device/queue/batch.cpp
        device/queue/blockedbuffer.cpp
        device/queue/blockrun.cpp
        device/queue/blocktable.cpp
        device/queue/commands.cpp
        device/queue/growablebuffer.cpp
        device/queue/imageread.cpp
        device/queue/joinedblocks.cpp
        device/queue/stagingring.cpp
        device/queue/uploads.cpp
    HEADERS
        device/queue/batch.hpp
        device/queue/blockedbuffer.hpp
        device/queue/blockrun.hpp
        device/queue/blocktable.hpp
        device/queue/commands.hpp
        device/queue/frameslots.hpp
        device/queue/growablebuffer.hpp
        device/queue/imageread.hpp
        device/queue/joinedblocks.hpp
        device/queue/slottable.hpp
        device/queue/stagingring.hpp
        device/queue/uploads.hpp
)

openmw_rtx_library(
    openmw-rtx-vulkan-device-diagnostics
    FOLDER components/rtxvulkan/device/diagnostics
    DEPENDS
        openmw-components
        openmw-rtx-common
        openmw-rtx-renderer
        openmw-rtx-vulkan-shared
        openmw-rtx-vulkan-device-bringup
        openmw-rtx-vulkan-device-lifetime
        openmw-rtx-vulkan-device-memory
    LINKS
        openmw-rtx-vulkan-api
    SOURCES
        device/diagnostics/buffermarkers.cpp
        device/diagnostics/faultreport.cpp
        device/diagnostics/gputimer.cpp
        device/diagnostics/notfinitecensus.cpp
        device/diagnostics/pipelinecache.cpp
        device/diagnostics/pipelinecode.cpp
        device/diagnostics/pipelinereport.cpp
        device/diagnostics/pipelinetally.cpp
        device/diagnostics/zonecounters.cpp
    HEADERS
        device/diagnostics/buffermarkers.hpp
        device/diagnostics/faultreport.hpp
        device/diagnostics/gputimer.hpp
        device/diagnostics/markerring.hpp
        device/diagnostics/notfinitecensus.hpp
        device/diagnostics/pipelinecache.hpp
        device/diagnostics/pipelinecode.hpp
        device/diagnostics/pipelinereport.hpp
        device/diagnostics/pipelinetally.hpp
        device/diagnostics/zonecounters.hpp
)

openmw_rtx_library(
    openmw-rtx-vulkan-device
    FOLDER components/rtxvulkan/device
    DEPENDS
        openmw-rtx-common
        openmw-rtx-vulkan-device-bringup
        openmw-rtx-vulkan-device-lifetime
        openmw-rtx-vulkan-device-memory
        openmw-rtx-vulkan-device-queue
        openmw-rtx-vulkan-device-diagnostics
    PRIVATE_DEPENDS
        openmw-components
    LINKS
        openmw-rtx-vulkan-api
    SOURCES
        device/device.cpp
    HEADERS
        device/device.hpp
)

openmw_rtx_library(
    openmw-rtx-vulkan-pipeline
    FOLDER components/rtxvulkan/pipeline
    DEPENDS
        openmw-rtx-common
        openmw-rtx-spirv
        openmw-rtx-vulkan-shared
        openmw-rtx-vulkan-device-bringup
        openmw-rtx-vulkan-device-lifetime
        openmw-rtx-vulkan-device-memory
    PRIVATE_DEPENDS
        openmw-rtx-vulkan-device-queue
        openmw-rtx-vulkan-device-diagnostics
        openmw-rtx-vulkan-device
    SOURCES
        pipeline/computepipeline.cpp
        pipeline/dispatch.cpp
        pipeline/graphicspipeline.cpp
        pipeline/pipeline.cpp
        pipeline/pipelinelayout.cpp
        pipeline/shadercode.cpp
        pipeline/tracepipeline.cpp
    HEADERS
        pipeline/computepipeline.hpp
        pipeline/dispatch.hpp
        pipeline/graphicspipeline.hpp
        pipeline/pipeline.hpp
        pipeline/pipelinelayout.hpp
        pipeline/shadercode.hpp
        pipeline/tracepipeline.hpp
)

openmw_rtx_library(
    openmw-rtx-vulkan-frame
    FOLDER components/rtxvulkan/frame
    DEPENDS
        openmw-rtx-shaders
        openmw-rtx-options
        openmw-rtx-frame
        openmw-rtx-renderer
        openmw-rtx-vulkan-shared
        openmw-rtx-vulkan-pipeline
        openmw-rtx-vulkan-device-bringup
        openmw-rtx-vulkan-device-lifetime
        openmw-rtx-vulkan-device-memory
    PRIVATE_DEPENDS
        openmw-rtx-vulkan-device-queue
        openmw-rtx-vulkan-device-diagnostics
        openmw-rtx-vulkan-device
    SOURCES
        frame/digestimages.cpp
        frame/digestpass.cpp
        frame/gbuffer.cpp
        frame/notfinitekeep.cpp
    HEADERS
        frame/digestimages.hpp
        frame/digestpass.hpp
        frame/framestep.hpp
        frame/gbuffer.hpp
        frame/notfinitekeep.hpp
        frame/rendererfilter.hpp
        frame/tracepast.hpp
)

openmw_rtx_library(
    openmw-rtx-vulkan-texture
    FOLDER components/rtxvulkan/texture
    DEPENDS
        openmw-components
        openmw-rtx-shaders
        openmw-rtx-common
        openmw-rtx-containers
        openmw-rtx-image
        openmw-rtx-scene
        openmw-rtx-residency
        openmw-rtx-renderer
        openmw-rtx-vulkan-shared
        openmw-rtx-vulkan-pipeline
        openmw-rtx-vulkan-device-lifetime
        openmw-rtx-vulkan-device-memory
        openmw-rtx-vulkan-device-queue
    PRIVATE_DEPENDS
        openmw-rtx-vulkan-device-bringup
        openmw-rtx-vulkan-device-diagnostics
        openmw-rtx-vulkan-device
    SOURCES
        texture/bc7encodepass.cpp
        texture/blockencode.cpp
        texture/groundcompositepass.cpp
        texture/mipchainpass.cpp
        texture/normalspreadpass.cpp
        texture/spritelightpass.cpp
        texture/texture.cpp
        texture/texturearrival.cpp
        texture/texturecost.cpp
    HEADERS
        texture/bc7encodepass.hpp
        texture/blockchain.hpp
        texture/blockencode.hpp
        texture/groundcompositepass.hpp
        texture/mipchainpass.hpp
        texture/normalspreadpass.hpp
        texture/spritelightpass.hpp
        texture/texture.hpp
        texture/texturearrival.hpp
        texture/texturecost.hpp
        texture/texturepasses.hpp
)

openmw_rtx_library(
    openmw-rtx-vulkan-scene
    FOLDER components/rtxvulkan/scene
    DEPENDS
        openmw-rtx-shaders
        openmw-rtx-common
        openmw-rtx-containers
        openmw-rtx-image
        openmw-rtx-scene
        openmw-rtx-residency
        openmw-rtx-renderer
        openmw-rtx-vulkan-shared
        openmw-rtx-vulkan-pipeline
        openmw-rtx-vulkan-texture
        openmw-rtx-vulkan-device-lifetime
        openmw-rtx-vulkan-device-memory
        openmw-rtx-vulkan-device-queue
    PRIVATE_DEPENDS
        openmw-rtx-vulkan-device-diagnostics
        openmw-rtx-vulkan-device
    SOURCES
        scene/bottomlevelstore.cpp
        scene/devicescene.cpp
        scene/sceneacceleration.cpp
        scene/scenebuffers.cpp
        scene/sceneslots.cpp
        scene/skinpass.cpp
        scene/skintables.cpp
        scene/structurebuild.cpp
        scene/toplevelpackpass.cpp
    HEADERS
        scene/bottomlevelstore.hpp
        scene/devicescene.hpp
        scene/placing.hpp
        scene/sceneacceleration.hpp
        scene/scenebuffers.hpp
        scene/scenepasses.hpp
        scene/sceneslots.hpp
        scene/skinpass.hpp
        scene/skintables.hpp
        scene/spritesource.hpp
        scene/structurebuild.hpp
        scene/toplevelpackpass.hpp
        scene/toplevelplan.hpp
)

openmw_rtx_library(
    openmw-rtx-vulkan-denoise
    FOLDER components/rtxvulkan/denoise
    DEPENDS
        openmw-rtx-shaders
        openmw-rtx-options
        openmw-rtx-frame
        openmw-rtx-renderer
        openmw-rtx-vulkan-shared
        openmw-rtx-vulkan-pipeline
        openmw-rtx-vulkan-frame
        openmw-rtx-vulkan-device-memory
    PRIVATE_DEPENDS
        openmw-rtx-vulkan-device-bringup
        openmw-rtx-vulkan-device-queue
        openmw-rtx-vulkan-device-diagnostics
        openmw-rtx-vulkan-device
    SOURCES
        denoise/accumulatepass.cpp
        denoise/atrouspass.cpp
        denoise/compositepass.cpp
        denoise/denoisehistory.cpp
        denoise/denoisepasses.cpp
        denoise/historyclamppass.cpp
        denoise/shadowpass.cpp
        denoise/splitblendpass.cpp
        denoise/temporallayerpass.cpp
    HEADERS
        denoise/accumulatepass.hpp
        denoise/atrouspass.hpp
        denoise/compositepass.hpp
        denoise/denoised.hpp
        denoise/denoiseframe.hpp
        denoise/denoisehistory.hpp
        denoise/denoisepasses.hpp
        denoise/historyclamppass.hpp
        denoise/shadowpass.hpp
        denoise/splitblendpass.hpp
        denoise/temporallayerpass.hpp
        denoise/temporalturns.hpp
)

openmw_rtx_library(
    openmw-rtx-vulkan-trace
    FOLDER components/rtxvulkan/trace
    DEPENDS
        openmw-components
        openmw-rtx-shaders
        openmw-rtx-common
        openmw-rtx-options
        openmw-rtx-threads
        openmw-rtx-scene
        openmw-rtx-frame
        openmw-rtx-world
        openmw-rtx-renderer
        openmw-rtx-spirv
        openmw-rtx-vulkan-shared
        openmw-rtx-vulkan-pipeline
        openmw-rtx-vulkan-frame
        openmw-rtx-vulkan-texture
        openmw-rtx-vulkan-scene
        openmw-rtx-vulkan-denoise
        openmw-rtx-vulkan-device-lifetime
        openmw-rtx-vulkan-device-memory
        openmw-rtx-vulkan-device-queue
    PRIVATE_DEPENDS
        openmw-rtx-vulkan-device-bringup
        openmw-rtx-vulkan-device-diagnostics
        openmw-rtx-vulkan-device
    SOURCES
        trace/fogvolume.cpp
        trace/ripplepass.cpp
        trace/spritebin.cpp
        trace/spritepasses.cpp
        trace/spritetraces.cpp
        trace/stages.cpp
        trace/stresspass.cpp
        trace/tracechain.cpp
        trace/traceinputs.cpp
        trace/tracekernels.cpp
        trace/tracemedia.cpp
        trace/tracepasses.cpp
        trace/tracesubject.cpp
        trace/tracetuple.cpp
        trace/wavepass.cpp
    HEADERS
        trace/chainshape.hpp
        trace/fogvolume.hpp
        trace/ripplepass.hpp
        trace/spritebin.hpp
        trace/spritepasses.hpp
        trace/spritetraces.hpp
        trace/stage.hpp
        trace/stages.hpp
        trace/stagesteps.hpp
        trace/stresspass.hpp
        trace/tracechain.hpp
        trace/traceinputs.hpp
        trace/tracekernels.hpp
        trace/tracelayouts.hpp
        trace/tracemedia.hpp
        trace/tracepasses.hpp
        trace/tracerecording.hpp
        trace/tracesubject.hpp
        trace/tracetuple.hpp
        trace/wavepass.hpp
)

openmw_rtx_library(
    openmw-rtx-vulkan-upscale
    FOLDER components/rtxvulkan/upscale
    DEPENDS
        openmw-components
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
        upscale/dlssapplication.cpp
        upscale/dlssupscaler.cpp
        upscale/fsrframe.cpp
        upscale/fsrupscaler.cpp
        upscale/ngx.cpp
        upscale/upscaler.cpp
        upscale/upscalerhost.cpp
    HEADERS
        upscale/dlssapplication.hpp
        upscale/dlssupscaler.hpp
        upscale/featurebytes.hpp
        upscale/fsrframe.hpp
        upscale/fsrupscaler.hpp
        upscale/ngx.hpp
        upscale/ngxlibrary.hpp
        upscale/noupscaler.hpp
        upscale/upscaleinputs.hpp
        upscale/upscaler.hpp
        upscale/upscalerhost.hpp
)
if(WIN32)
    target_sources(openmw-rtx-vulkan-upscale PRIVATE upscale/ngxlibrarywin32.cpp)
    # `RegGetValueW`, which names the DriverStore folder NGX's core lives in.
    target_link_libraries(openmw-rtx-vulkan-upscale PRIVATE advapi32)
else()
    target_sources(openmw-rtx-vulkan-upscale PRIVATE upscale/ngxlibraryposix.cpp)
endif()

openmw_rtx_library(
    openmw-rtx-vulkan-present
    FOLDER components/rtxvulkan/present
    DEPENDS
        openmw-components
        openmw-rtx-common
        openmw-rtx-renderer
        openmw-rtx-vulkan-shared
        openmw-rtx-vulkan-device-bringup
        openmw-rtx-vulkan-device-lifetime
        openmw-rtx-vulkan-device-memory
        openmw-rtx-vulkan-device-queue
    PRIVATE_DEPENDS
        openmw-rtx-vulkan-device
    LINKS
        SDL3::SDL3
    SOURCES
        present/presenter.cpp
        present/presentfence.cpp
        present/presenttarget.cpp
        present/surface.cpp
        present/swapchain.cpp
    HEADERS
        present/presenter.hpp
        present/presentfence.hpp
        present/presentids.hpp
        present/presenttarget.hpp
        present/surface.hpp
        present/swapchain.hpp
)

openmw_rtx_library(
    openmw-rtx-vulkan-display
    FOLDER components/rtxvulkan/display
    DEPENDS
        openmw-rtx-shaders
        openmw-rtx-frame
        openmw-rtx-world
        openmw-rtx-renderer
        openmw-rtx-vulkan-shared
        openmw-rtx-vulkan-pipeline
        openmw-rtx-vulkan-frame
        openmw-rtx-vulkan-scene
        openmw-rtx-vulkan-trace
        openmw-rtx-vulkan-present
        openmw-rtx-vulkan-device-bringup
        openmw-rtx-vulkan-device-lifetime
        openmw-rtx-vulkan-device-memory
        openmw-rtx-vulkan-device-queue
    PRIVATE_DEPENDS
        openmw-rtx-vulkan-device-diagnostics
        openmw-rtx-vulkan-device
    SOURCES
        display/bloompass.cpp
        display/displaychain.cpp
        display/exposurepass.cpp
        display/linepass.cpp
        display/sunglarepass.cpp
        display/tonepass.cpp
    HEADERS
        display/bloompass.hpp
        display/displaychain.hpp
        display/exposurepass.hpp
        display/linepass.hpp
        display/sunglarepass.hpp
        display/tonepass.hpp
)

openmw_rtx_library(
    openmw-rtx-vulkan-gui
    FOLDER components/rtxvulkan/gui
    DEPENDS
        openmw-components
        openmw-rtx-common
        openmw-rtx-containers
        openmw-rtx-scene
        openmw-rtx-renderer
        openmw-rtx-vulkan-shared
        openmw-rtx-vulkan-pipeline
        openmw-rtx-vulkan-present
        openmw-rtx-vulkan-device-lifetime
        openmw-rtx-vulkan-device-memory
        openmw-rtx-vulkan-device-queue
    PRIVATE_DEPENDS
        openmw-rtx-vulkan-device-bringup
        openmw-rtx-vulkan-device
    SOURCES
        gui/guidrawer.cpp
        gui/guipass.cpp
        gui/guitextures.cpp
    HEADERS
        gui/guidrawer.hpp
        gui/guipass.hpp
        gui/guitextures.hpp
)

# The backend whole. Its parts are private, and Vulkan with them: a host reaches the backend through
# `createrenderer.hpp`, which names no Vulkan type. The tests link Vulkan themselves. Windows is where a breach fails;
# Linux's headers hide it.
openmw_rtx_library(
    openmw-rtx-vulkan
    FOLDER components/rtxvulkan
    DEPENDS
        openmw-rtx-renderer
        openmw-rtx-vulkan-device-bringup
        openmw-rtx-vulkan-device-lifetime
        openmw-rtx-vulkan-device-memory
        openmw-rtx-vulkan-device-queue
        openmw-rtx-vulkan-device-diagnostics
        openmw-rtx-vulkan-device
    PRIVATE_DEPENDS
        openmw-components
        openmw-rtx-shaders
        openmw-rtx-common
        openmw-rtx-options
        openmw-rtx-threads
        openmw-rtx-image
        openmw-rtx-scene
        openmw-rtx-frame
        openmw-rtx-world
        openmw-rtx-vulkan-shared
        openmw-rtx-vulkan-pipeline
        openmw-rtx-vulkan-frame
        openmw-rtx-vulkan-texture
        openmw-rtx-vulkan-scene
        openmw-rtx-vulkan-trace
        openmw-rtx-vulkan-upscale
        openmw-rtx-vulkan-present
        openmw-rtx-vulkan-display
        openmw-rtx-vulkan-gui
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
