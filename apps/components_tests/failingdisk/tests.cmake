# What the game keeps on a disk that fails, call by call (`failingdisk.hpp`). A binary of its own, as it stands between
# its code and the C library. Linux's, and no sanitizer's, which puts its own calls in the same place.
if(NOT LINUX OR OPENMW_SANITIZER)
    return()
endif()
add_executable(disk-tests)
target_sources(
    disk-tests
    PRIVATE
        failingdisk/failingdisk.cpp
        failingdisk/keptfiles.cpp
        failingdisk/main.cpp
        failingdisk/stores.cpp
        failingdisk/sweep.cpp
        failingdisk/wholefile.cpp
    PRIVATE
        FILE_SET HEADERS
            BASE_DIRS
                "${PROJECT_SOURCE_DIR}"
            FILES
                failingdisk/failingdisk.hpp
                failingdisk/sweep.hpp
)
# It defines the calls that the C library's checks define inline, in an older one's headers.
set_source_files_properties(
    failingdisk/failingdisk.cpp
    PROPERTIES
        COMPILE_OPTIONS
            "-U_FORTIFY_SOURCE"
)
target_link_libraries(
    disk-tests
    PRIVATE
        GTest::gtest
        openmw-components
        openmw-contentstore
        openmw-nav
        openmw-rtx-prepare
        openmw-testing
        openmw-test-options
        openmw-vitals
)
