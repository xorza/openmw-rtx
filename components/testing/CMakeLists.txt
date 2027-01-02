# What the test binaries share. Objects, since an archive would drop `fallbackseed.cpp`, which no test names, so a binary
# names this library itself: objects do not come by way of another.
if(WIN32)
    set(platform_source testplatformwin32.cpp)
else()
    set(platform_source testplatformposix.cpp)
endif()

openmw_add_library(
    openmw-testing
    OBJECTS
    DEPENDS
        openmw-common-language
        openmw-common-text
        openmw-components
        openmw-measures
        openmw-platform
        openmw-crashcatcher
        openmw-vfs
    PRIVATE_DEPENDS
        openmw-common-bytes
        openmw-fallback
        openmw-vitals
    LINKS
        GTest::gmock
        GTest::gtest
    PRIVATE_LINKS
        openmw-test-options
    SOURCES
        allocations.cpp
        contentfile.cpp
        fallbackseed.cpp
        figureof.cpp
        ${platform_source}
    HEADERS
        allocations.hpp
        base64.hpp
        bound.hpp
        contentfile.hpp
        ddsfile.hpp
        death.hpp
        expecterror.hpp
        fakeland.hpp
        figureof.hpp
        image.hpp
        testplatform.hpp
        util.hpp
)
