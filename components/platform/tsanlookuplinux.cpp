// ThreadSanitizer knows a thread by the `pthread_create` that started it, which it interposes. A library that opens
// the C library and asks it for the function by handle and version (`dlvsym`) is answered past every interposer, so
// its threads start unknown, and the first interceptor one enters reads a thread state nothing made: NVIDIA's driver
// asks for `pthread_create` and 32 more `pthread_` functions that way, and its first thread died in `malloc` under
// `vkCreateDevice` (LLVM's issue 165104). So every program of ThreadSanitizer's flavour answers such a lookup with
// what a call through the library's own import would bind: the global scope's definition, the sanitizer's where it
// has one.
//
// The one file of the flavour, which CMake chooses (`CMakeLists.txt` beside it). What was refused: `docs/build.md`,
// "Under ThreadSanitizer a program answers a `pthread_` function asked of the C library by handle".

#include <cstddef>

#include <dlfcn.h>

extern "C"
{
    // No instrumentation and no call the sanitizer intercepts: its runtime asks for its own next definitions through
    // here (`RTLD_NEXT`) before it is ready to be entered.
    [[clang::disable_sanitizer_instrumentation]] void* dlvsym(
        void* const handle,
        const char* const name,
        const char* const version
    ) noexcept {
        using Lookup = void* (*)(void*, const char*, const char*) noexcept;
        // Asked every time and kept nowhere: a process asks some forty times, and a pointer kept would be state two
        // threads write.
        // `dlsym` answers a function as an object's address, which only this cast takes back.
        const auto next = reinterpret_cast<Lookup>(dlsym(RTLD_NEXT, "dlvsym"));

        constexpr const char* prefix = "pthread_";
        bool threads = true;
        for (std::size_t at = 0; prefix[at] != '\0' && threads; ++at) {
            threads = name[at] == prefix[at];
        }

        // **Jumped to and not called**, so the C library reads the asker's address and not this function's: `next`
        // is the definition after the asker.
        if (handle == RTLD_NEXT || handle == RTLD_DEFAULT || !threads) {
            [[clang::musttail]] return next(handle, name, version);
        }

        // Only where the version asked is the library's default, which the global scope's definition then stands
        // for: an older version's is another function, and stays the library's own.
        void* const asked = next(handle, name, version);
        if (asked == nullptr || asked != dlsym(handle, name)) {
            return asked;
        }

        void* const bound = dlsym(RTLD_DEFAULT, name);
        return bound != nullptr ? bound : asked;
    }
}
