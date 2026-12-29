#include "gpu.hpp"

#include <algorithm>

namespace Platform::Gpu {
bool has(const Vendor vendor) {
    const std::vector<Vendor> all = vendors();
    return std::ranges::find(all, vendor) != all.end();
}
} // namespace Platform::Gpu
