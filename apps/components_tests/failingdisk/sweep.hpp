#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>

#include "failingdisk.hpp"

namespace FailingDisk {
/// What a sweep's step does, in a folder of its own that starts empty.
struct Work {
    /// On a disk that works: what stands before.
    std::function<void(const std::filesystem::path&)> mBefore;

    /// On the disk that fails.
    std::function<void(const std::filesystem::path&)> mDo;

    /// On a disk that works again. `reported` is what the work logged.
    std::function<void(const std::filesystem::path&, bool failed, const std::string& reported)> mAfter;
};

/// **Runs `work` with its first call to the system failing, then its second, and so on until a run reaches the end
/// with no fault** ([SQLite's tests](https://www.sqlite.org/testing.html)): with that call alone failing and with each
/// after it too, by a full disk and by one that errs. Answers how many calls the work makes.
std::uint64_t sweep(const Work& work);
} // namespace FailingDisk
