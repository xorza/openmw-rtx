#pragma once

#include <cstdint>
#include <filesystem>
#include <system_error>

namespace FailingDisk {
enum class FailsAfter : std::uint8_t {
    /// The one call alone.
    Nothing,

    /// It and each after it: a disk that went.
    Everything,
};

/// **A disk whose `at`th call on anything under `folder` fails with `error`**, for as long as this stands, one at a
/// time. This binary puts its own `open`, `read`, `pread`, `write`, `fsync`, `close` and `rename` before the C
/// library's, so the code under test is whole and the system under it is what errs. A write that fails has written half
/// of its bytes, as a full disk does.
///
/// Not failed: what removes a file, as a temporary left behind is swept later and is no loss.
class Fault {
public:
    Fault(const std::filesystem::path& folder, std::uint64_t at, std::errc error, FailsAfter after);
    ~Fault();
    Fault(const Fault&) = delete;
    Fault& operator=(const Fault&) = delete;

    /// Whether the work reached that call. Where it did not, every call it makes was failed once.
    bool hasFailed() const;
};
} // namespace FailingDisk
