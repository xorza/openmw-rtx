#include "owedgrowth.hpp"

namespace RtxVulkan {
void OwedGrowth::set(const VkDeviceSize bytes) noexcept {
    // Owed to nothing, an owner outside the video heap owes nothing, whatever it grows to.
    if (mMemory == nullptr || bytes == mBytes) {
        return;
    }
    mMemory->owe(mBytes, bytes);
    mBytes = bytes;
}
} // namespace RtxVulkan
