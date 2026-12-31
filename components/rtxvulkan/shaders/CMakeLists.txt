# The backend's GLSL, compiled, pinned and validated by the build.

# The headers the backend's C++ and its GLSL both read.
openmw_add_library(
    openmw-rtx-vulkan-shared
    DEPENDS
        openmw-rtx-shaders
    HEADERS
        shared/accumulate.h
        shared/atrous.h
        shared/bc7.h
        shared/bindings.h
        shared/blockencode.h
        shared/bloom.h
        shared/channeldigest.h
        shared/composite.h
        shared/counts.h
        shared/dlss.h
        shared/exposure.h
        shared/fields.h
        shared/fogvolume.h
        shared/fsr.h
        shared/glare.h
        shared/ground.h
        shared/gui.h
        shared/halfmean.h
        shared/halfstore.h
        shared/hdr.h
        shared/historyclamp.h
        shared/hosttypes.h
        shared/line.h
        shared/medium.h
        shared/mipchain.h
        shared/normalspread.h
        shared/notfinitekeep.h
        shared/pinning.h
        shared/probe.h
        shared/ripple.h
        shared/sets.h
        shared/shadow.h
        shared/shadowmoments.h
        shared/share.h
        shared/sharedexponent.h
        shared/skin.h
        shared/splitblend.h
        shared/spritebin.h
        shared/spritelight.h
        shared/spriteshade.h
        shared/stress.h
        shared/tables.h
        shared/temporallayer.h
        shared/tone.h
        shared/toplevelpack.h
        shared/traceconstants.h
        shared/unormmean.h
        shared/unormround.h
        shared/upscaleinputs.h
        shared/wavetransform.h
)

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

set(RTX_SHADERS
    digest.comp
    notfinitefind.comp
    notfinitegate.comp
    notfinitekeep.comp
    display/bloomdown.comp
    display/bloomup.comp
    display/exposure.comp
    display/hdrencode.comp
    display/histogram.comp
    display/line.frag
    display/line.vert
    display/wideline.vert
    display/sdrread.comp
    display/sunglare.comp
    display/tone.comp
    gui/gui.frag
    gui/gui.vert
    scene/morph.comp
    scene/skin.comp
    scene/spriterects.comp
    scene/spriteruns.comp
    scene/spriteshade.comp
    scene/spritestarts.comp
    scene/toplevelpack.comp
    texture/bc7encode.comp
    texture/groundcomposite.comp
    texture/mipchain.comp
    texture/normalspread.comp
    texture/spritelight.comp
    trace/denoise/accumulate.comp
    trace/denoise/accumulateclamp.comp
    trace/denoise/atrous.comp
    trace/denoise/atrouscompose.comp
    trace/denoise/composite.comp
    trace/denoise/historyclamp.comp
    trace/denoise/pane.comp
    trace/denoise/shadowfilter.comp
    trace/denoise/shadowmask.comp
    trace/denoise/shadowtiles.comp
    trace/denoise/specular.comp
    trace/denoise/splitblend.comp
    upscale/rrguides.comp
    upscale/fsraccumulate.comp
    upscale/fsrchange.comp
    upscale/fsrchangepyramid.comp
    upscale/fsrinputs.comp
    upscale/fsrinstability.comp
    upscale/fsrlumapyramid.comp
    upscale/fsrreactivity.comp
    trace/bounce.comp
    trace/direct.comp
    trace/fogdepth.comp
    trace/fogintegrate.comp
    trace/fogscatter.comp
    trace/lamplists.comp
    trace/landing.comp
    trace/media.comp
    trace/paint.comp
    trace/panes.comp
    trace/ripplecompose.comp
    trace/ripplestep.comp
    trace/spritecomposite.rgen
    trace/spriteemitters.rgen
    trace/spriteshelter.rgen
    trace/stress.comp
    trace/unbounced.comp
    trace/visibility.comp
    trace/wavecolumns.comp
    trace/waverows.comp
)

# The device-behaviour probes, only where tests run them: an assumption about the hardware fails as
# a test rather than as a rendering mystery.
set(RTX_SHADER_PROBES
    probes/halfmean.comp
    probes/halfstore.comp
    probes/pinning.comp
    probes/probe.comp
    probes/shadowmoments.comp
    probes/share.comp
    probes/sharedexponent.comp
    probes/traceprobe.rgen
    probes/unormmean.comp
    probes/unormround.comp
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
set(RTX_SHADER_ROOT "${CMAKE_CURRENT_SOURCE_DIR}")
set(RTX_SHADER_INCLUDE "${PROJECT_SOURCE_DIR}/components/rtx/shaders")

# AMD's FSR headers, which the upscaler's passes include unchanged: `extern/fidelityfx/README.md`.
set(RTX_SHADER_VENDORED "${PROJECT_SOURCE_DIR}/extern/fidelityfx/gpu")

# `-g` always, into the source set, for Nsight's source view. The renderers' set strips it rather than
# compiling twice, so the two differ in nothing else; both are pinned before validation, so the
# validator reads what the driver gets.
#
# **Unoptimized by glslc, guarded, then optimized**, the same level for every flavour, so the debug
# build that runs every test computes the arithmetic of the release build a figure is quoted from. The
# optimizer is handed the module guarded (`RtxVulkan::guardFloatArithmetic`), because what `glslc -O`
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

# A module no listed shader makes is removed: a folder's set is every module in it (`RtxVulkan::ShaderFolder`).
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
    lib/basis.glsl
    lib/bindings.glsl
    lib/blocklevel.glsl
    lib/bloom.glsl
    lib/bluenoise.glsl
    lib/bounced.glsl
    lib/census.glsl
    lib/counts.glsl
    lib/dither.glsl
    lib/finite.glsl
    lib/fog.glsl
    lib/fogblock.glsl
    lib/fogfield.glsl
    lib/frame.glsl
    lib/froxel.glsl
    lib/gather.glsl
    lib/geometry.glsl
    lib/gloss.glsl
    lib/ground.glsl
    lib/halfround.glsl
    lib/hash.glsl
    lib/historyclamp.glsl
    lib/landing.glsl
    lib/lights.glsl
    lib/material.glsl
    lib/medium.glsl
    lib/normaldecode.glsl
    lib/pathend.glsl
    lib/peel.glsl
    lib/pixels.glsl
    lib/puff.glsl
    lib/random.glsl
    lib/records.glsl
    lib/reproject.glsl
    lib/resolve.glsl
    lib/response.glsl
    lib/runningmean.glsl
    lib/runs.glsl
    lib/sea.glsl
    lib/shadowed.glsl
    lib/shadowword.glsl
    lib/share.glsl
    lib/sharedexponent.glsl
    lib/sky.glsl
    lib/solid.glsl
    lib/spritelist.glsl
    lib/sprites.glsl
    lib/stage.glsl
    lib/splitblend.glsl
    lib/stagelist.glsl
    lib/stagerecord.glsl
    lib/stagetiles.glsl
    lib/starfield.glsl
    lib/surface.glsl
    lib/surfacematch.glsl
    lib/texturearray.glsl
    lib/texturing.glsl
    lib/traversal.glsl
    lib/turns.glsl
    lib/underwater.glsl
    lib/upscaledepth.glsl
    lib/upscalemasks.glsl
    lib/variants.glsl
    lib/water.glsl
    lib/wavelines.glsl
    lib/wavetile.glsl
    trace/denoise/atrouslevel.glsl
    upscale/fsrcallbacks.glsl
)

# **The game's shaders compiled into it** (`RtxVulkan::shippedVulkanShaders`), without their source or the census:
# no file to install, find or read at a start. The harness's other sets and the tests' stay folders
# (`RtxVulkan::ShaderFolder`), which only the tree that built them runs.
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

# The shipped source among them, because `openmw-rtx-vulkan` compiles it from another folder, where CMake attaches no
# rule that makes it: the backend depends on this target instead.
add_custom_target(
    openmw-rtx-vulkan-shaders
    ALL
    DEPENDS
        ${RTX_SHADER_OUTPUTS}
        "${RTX_SHIPPED_SOURCE}"
    SOURCES
        ${RTX_SHADERS}
        ${RTX_SHADER_LIB}
)
set(RTX_SHIPPED_SOURCE "${RTX_SHIPPED_SOURCE}" PARENT_SCOPE)
