# What threads share and are run by, over what the system gives of them.
openmw_add_library(
    openmw-threads
    DEPENDS
        openmw-platform
    HEADERS
        guarded.hpp
        job.hpp
        jobprogress.hpp
        monitor.hpp
        ownedby.hpp
        parallel.hpp
)
