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
# `spirvpin.cpp`; they carry no version to ask.
file(STRINGS "${OPENMW_SPIRV_HEADERS}/spirv/unified1/spirv.hpp" _openmw_spirv_fma REGEX "CapabilityFMAKHR = ")
if(NOT _openmw_spirv_fma)
    message(
        FATAL_ERROR
        "${OPENMW_SPIRV_HEADERS}/spirv/unified1/spirv.hpp names no CapabilityFMAKHR, which "
        "the shaders' pinning refuses by name: SPIRV-Headers from the Vulkan SDK 1.4.329 on"
    )
endif()
unset(_openmw_spirv_fma)

# The guard and the pinning every shader takes around the optimizer (`spirvpin.hpp`), the digest
# `omw kernels` names kernels by, and a set of shaders read from a folder (`shaderfolder.hpp`): a
# library the tests, the harness and `openmw-rtx-build` reach into. It links nothing of the renderer's,
# which waits for the shaders, and stays out of every install.
openmw_add_library(
    openmw-rtx-spirv
    DEPENDS
        openmw-common-hash
        openmw-rtx-base
        openmw-crash-notes
    PRIVATE_DEPENDS
        openmw-disk
        openmw-common-language
        openmw-common-bytes
        openmw-platform
    SOURCES
        shaderfolder.cpp
        spirvdigest.cpp
        spirvfile.cpp
        spirvinterface.cpp
        spirvpin.cpp
    HEADERS
        shaderfolder.hpp
        spirvdigest.hpp
        spirvfile.hpp
        spirvinterface.hpp
        spirvpin.hpp
)
# Public, because `spirvfile.hpp`'s one walk of a module's words names the opcodes in its interface.
target_include_directories(openmw-rtx-spirv SYSTEM PUBLIC "${OPENMW_SPIRV_HEADERS}")
