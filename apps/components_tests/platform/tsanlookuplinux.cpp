#include <gtest/gtest.h>

#include <dlfcn.h>

namespace
{
    /// **A thread function asked of the C library by handle is the global scope's, where the version asked is the
    /// library's default, and nothing else is moved**: `pthread_create` at the version NVIDIA's driver names, which
    /// the library keeps at its default's address, comes back as what interposes it, the sanitizer's, and so a
    /// thread started through it is one the sanitizer knows. An older version of another function stays the
    /// library's own, as does a function that is no thread's, interposed though it is, and a version the library
    /// lacks is still not found.
    TEST(PlatformTsanLookupTest, aThreadFunctionAskedOfTheCLibraryByHandleIsTheGlobalScopes)
    {
        void* const library = dlopen("libc.so.6", RTLD_LAZY);
        ASSERT_NE(library, nullptr);

        void* const interposed = dlsym(RTLD_DEFAULT, "pthread_create");
        ASSERT_NE(interposed, dlsym(library, "pthread_create")) << "nothing interposes it, so nothing is shown";
        EXPECT_EQ(dlvsym(library, "pthread_create", "GLIBC_2.2.5"), interposed);
        EXPECT_EQ(dlvsym(library, "pthread_cond_wait", "GLIBC_2.3.2"), dlsym(RTLD_DEFAULT, "pthread_cond_wait"));

        void* const older = dlvsym(library, "pthread_cond_wait", "GLIBC_2.2.5");
        ASSERT_NE(older, nullptr);
        ASSERT_NE(older, dlsym(library, "pthread_cond_wait")) << "the library keeps one version, so nothing is shown";
        EXPECT_NE(older, dlsym(RTLD_DEFAULT, "pthread_cond_wait"));

        ASSERT_NE(dlsym(RTLD_DEFAULT, "malloc"), dlsym(library, "malloc"));
        EXPECT_EQ(dlvsym(library, "malloc", "GLIBC_2.2.5"), dlsym(library, "malloc"));

        EXPECT_EQ(dlvsym(library, "pthread_create", "GLIBC_0.0"), nullptr);
        EXPECT_EQ(dlvsym(library, "pthread_no_such_function", "GLIBC_2.2.5"), nullptr);

        EXPECT_EQ(dlclose(library), 0);
    }
}
