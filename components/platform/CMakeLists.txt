# **What systems answer differently**, one header each and a file a system, over nothing but `components/common`: the
# build's own tools stand on it as the game does.
if(WIN32)
    set(system_sources
        appendfilewin32.cpp
        fifowin32.cpp
        filestatwin32.cpp
        filewin32.cpp
        gpuwin32.cpp
        heapwin32.cpp
        librarywin32.cpp
        localtimewin32.cpp
        memorywin32.cpp
        platformwin32.cpp
        powerwin32.cpp
        processholdwin32.cpp
        processwin32.cpp
        sharedmemorywin32.cpp
        threadwin32.cpp
        userhomewin32.cpp
        wholefilewin32.cpp
    )
    set(system_headers "")
    # The session a run stands in (`Platform::Process::desktopSession`), and `DXGI`, which names the display adapters the
    # launcher asks about before Vulkan exists.
    set(system_libraries
        wtsapi32
        dxgi
    )
elseif(LINUX)
    set(system_sources
        appendfileposix.cpp
        fifoposix.cpp
        fileposix.cpp
        filestatposix.cpp
        gpulinux.cpp
        heapposix.cpp
        kernelfilelinux.cpp
        libraryposix.cpp
        localtimeposix.cpp
        memorylinux.cpp
        platformposix.cpp
        powerlinux.cpp
        processholdlinux.cpp
        processlinux.cpp
        sharedmemoryposix.cpp
        threadlinux.cpp
        userhomeposix.cpp
        wholefileposix.cpp
    )
    set(system_headers
        kernelfilelinux.hpp
        processholdlinux.hpp
    )
    set(system_libraries
        # `dlopen` for `libraryposix.cpp` and `dlsym` for `heapposix.cpp`, on the C libraries that keep them out of libc.
        ${CMAKE_DL_LIBS}
        # `shm_open` for `sharedmemoryposix.cpp`, in librt before glibc 2.34: the release base's is 2.28.
        rt
    )
else()
    message(
        FATAL_ERROR
        "The platform is written for Linux and Windows alone: "
        "${CMAKE_SYSTEM_NAME} needs files of its own in components/platform"
    )
endif()
openmw_add_library(
    openmw-platform
    DEPENDS
        openmw-common-bytes
        openmw-common-language
        openmw-common-vitals
    PRIVATE_DEPENDS
        openmw-common-text
    LINKS
        Threads::Threads
    PRIVATE_LINKS
        ${system_libraries}
    SOURCES
        folder.cpp
        glibctext.cpp
        gpu.cpp
        integerwidths.cpp
        linuxtext.cpp
        thread.cpp
        wholefile.cpp
        ${system_sources}
    HEADERS
        appendfile.hpp
        cardaddress.hpp
        fifo.hpp
        file.hpp
        filestat.hpp
        folder.hpp
        glibctext.hpp
        gpu.hpp
        heap.hpp
        library.hpp
        linuxtext.hpp
        localtime.hpp
        memory.hpp
        platform.hpp
        power.hpp
        process.hpp
        processhold.hpp
        sharedmemory.hpp
        thread.hpp
        timeconvert.hpp
        uniquehold.hpp
        userhome.hpp
        wholefile.hpp
        wholefilesystem.hpp
        windows.hpp
        ${system_headers}
)

# **What every program of ThreadSanitizer's flavour links, and no other flavour compiles** (`tsanlookuplinux.cpp`):
# its objects and no archive, as nothing calls the one function it defines, which a library's lookup finds in the
# program's dynamic symbols. `openmw_link_tree` links it into each program.
if(LINUX AND OPENMW_SANITIZER STREQUAL "thread")
    add_library(openmw-tsan-lookup OBJECT tsanlookuplinux.cpp)
    target_link_options(openmw-tsan-lookup INTERFACE "LINKER:--export-dynamic-symbol=dlvsym")
endif()
