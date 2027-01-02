#pragma once

#include <cstdint>

namespace Vitals {
/// **What the calling thread logs while one of these stands is the board's own telling**, which whoever counts the log
/// leaves out: counted, a flag told was raised again as a warning about itself.
class TellingScope {
public:
    TellingScope() { ++sStanding; }

    ~TellingScope() { --sStanding; }

    TellingScope(const TellingScope&) = delete;
    TellingScope& operator=(const TellingScope&) = delete;

    static bool isStanding() { return sStanding > 0; }

private:
    // The log's lines pass through `std::cout`, which carries nothing of who wrote them.
    static thread_local inline std::int32_t sStanding = 0;
};
} // namespace Vitals
