#include <gtest/gtest.h>

#include <sys/resource.h>

#include <components/platform/platform.hpp>

namespace Platform {
namespace {
/// **A process starts with as many files open at once as the system lets it have**: a soft limit of 64 is raised to the
/// hard one. In a child, as the limit is the process's own.
TEST(PlatformTest, theLimitOnOpenFilesIsRaisedToTheSystems) {
    EXPECT_EXIT(
        {
            rlimit files{};
            getrlimit(RLIMIT_NOFILE, &files);
            files.rlim_cur = 64;
            setrlimit(RLIMIT_NOFILE, &files);
            init();
            rlimit after{};
            getrlimit(RLIMIT_NOFILE, &after);
            _exit(after.rlim_cur == files.rlim_max && files.rlim_max > 64 ? 0 : 1);
        },
        testing::ExitedWithCode(0), ""
    );
}
} // namespace
} // namespace Platform
