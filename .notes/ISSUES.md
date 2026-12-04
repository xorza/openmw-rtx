# Open issues

- `./omw tidy` on the desk passes a call to POSIX's variadic `open` that CI's `tidy-linux-clang` refuses under `cppcoreguidelines-pro-type-vararg` (`apps/components_tests/contentstore/storelinux.cpp` at `e9cdd50a23`), so a gate clean on the desk fails CI.
