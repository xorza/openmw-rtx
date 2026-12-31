# Who hears how far a load has come.
openmw_add_library(
    openmw-loadinglistener
    UPSTREAM
    DEPENDS
        openmw-threads
    SOURCES
        asynclistener.cpp
        reporter.cpp
        screenwait.cpp
    HEADERS
        asynclistener.hpp
        loadinglistener.hpp
        reporter.hpp
        screenwait.hpp
)
