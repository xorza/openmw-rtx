#include "buffermarkers.hpp"

#include <array>
#include <cstring>

namespace RtxVulkan {
namespace {
using Words = std::array<std::uint32_t, 2>;
}

BufferMarkers::BufferMarkers(const DeviceMakers makers, const PFN_vkCmdWriteBufferMarkerAMD write, const bool uncached)
    : mWrite(write)
    , mWords(
          Buffer::make(
              MemoryUse::Essential,
              makers,
              uncached ? BufferKind::Markers : BufferKind::ReadBack,
              sizeof(Words),
              VK_BUFFER_USAGE_TRANSFER_DST_BIT,
              "markers"
          )
      ) {
    // Nought before the first marker, which is what `MarkerRing::find` reads as none written.
    std::memset(mWords.map(), 0, sizeof(Words));
}

void BufferMarkers::mark(const VkCommandBuffer commands, const std::uint32_t marker) {
    mWords.nameForNext();
    mWrite(commands, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, mWords.getHandle(), 0, marker);
    mWrite(commands, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, mWords.getHandle(), sizeof(std::uint32_t), marker);
}

BufferMarkers::Passed BufferMarkers::read() const {
    Words words;
    std::memcpy(words.data(), mWords.map(), sizeof(words));
    return Passed{ .mTop = words[0], .mBottom = words[1] };
}
} // namespace RtxVulkan
