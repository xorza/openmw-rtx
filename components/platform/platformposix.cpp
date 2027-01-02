#include "platform.hpp"

#include <sys/resource.h>

#include "heap.hpp"

namespace Platform {
void init() {
    // The soft limit, 1024 where the system was not told otherwise, is for programs that wait in `select()`, which
    // takes no descriptor past it. Any other is to raise it to the hard one itself:
    // https://0pointer.net/blog/file-descriptor-limits.html
    rlimit files{};
    if (getrlimit(RLIMIT_NOFILE, &files) == 0) {
        files.rlim_cur = files.rlim_max;
        static_cast<void>(setrlimit(RLIMIT_NOFILE, &files));
    }
    tuneHeap();
}
} // namespace Platform
